#include "CsvEditor.h"

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/dcclient.h>
#include <wx/grid.h>
#include <wx/intl.h>
#include <wx/menu.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/stockitem.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>

#include <algorithm>
#include <limits>
#include <numeric>
#include <set>
#include <utility>

namespace {
constexpr int kRowsToMeasure = 200;
constexpr int kMinColumnWidthDip = 96;
constexpr int kMaxContentWidthDip = 320;
constexpr int kCellPaddingDip = 24;
constexpr int kMaxLabelHeightDip = 96;
constexpr std::size_t kDefaultNewDocumentRows = 2;
constexpr std::size_t kDefaultNewDocumentCols = 3;

std::string ToUtf8(const wxString& value) {
    const wxScopedCharBuffer utf8 = value.utf8_str();
    if (!utf8 || utf8.length() == 0) {
        return {};
    }
    return std::string(utf8.data(), utf8.length());
}

bool ReadDocumentUtf8(const wxFileName& filePath, wxString& contents) {
    return ReadTextFileUtf8(filePath, contents, std::numeric_limits<std::size_t>::max()) == TextFileReadResult::Ok;
}

wxString FormatClipboardTsv(const std::vector<std::vector<std::string>>& rows) {
    const std::string tsv = SerializeCsv(rows, {.delimiter = '\t', .lineEnding = CsvLineEnding::Lf});
    wxString result = wxString::FromUTF8(tsv.data(), tsv.size());
    if (result.EndsWith("\n")) {
        result.RemoveLast(1);
    }
    return result;
}

std::vector<std::vector<std::string>> ParseClipboardTsv(const wxString& text) {
    std::string utf8 = ToUtf8(text);
    if (utf8.ends_with("\r\n")) {
        utf8.resize(utf8.size() - 2);
    } else if (utf8.ends_with('\n')) {
        utf8.pop_back();
    }
    if (utf8.empty()) {
        return {{""}};
    }

    std::vector<std::vector<std::string>> parsedRows;
    bool ok = false;
    const CsvParser parser(
        {.delimiter = '\t'},
        [&](const CsvResult& csv) {
            parsedRows = csv.rows;
            ok = true;
        },
        [&](const CsvError&) { ok = false; });
    parser.Parse(utf8);
    if (ok && !parsedRows.empty()) {
        return parsedRows;
    }

    // Fallback for plain text containing stray quotes.
    std::vector<std::vector<std::string>> fallbackRows;
    std::vector<std::string> currentRow;
    std::string currentCell;
    for (std::size_t i = 0; i < utf8.size(); ++i) {
        const char c = utf8[i];
        if (c == '\t') {
            currentRow.push_back(std::move(currentCell));
            currentCell.clear();
        } else if (c == '\r' && i + 1 < utf8.size() && utf8[i + 1] == '\n') {
            currentRow.push_back(std::move(currentCell));
            currentCell.clear();
            fallbackRows.push_back(std::move(currentRow));
            currentRow.clear();
            ++i;
        } else if (c == '\n') {
            currentRow.push_back(std::move(currentCell));
            currentCell.clear();
            fallbackRows.push_back(std::move(currentRow));
            currentRow.clear();
        } else {
            currentCell.push_back(c);
        }
    }
    currentRow.push_back(std::move(currentCell));
    fallbackRows.push_back(std::move(currentRow));
    return fallbackRows;
}
}  // namespace

class CsvEditor::CsvGridTable final : public wxGridTableBase {
   public:
    explicit CsvGridTable(CsvEditor& editor) : m_editor(editor) {}

    int GetNumberRows() override {
        return m_editor.GetViewRowCount();
    }

    int GetNumberCols() override {
        return static_cast<int>(m_editor.m_columnCount);
    }

    wxString GetValue(int row, int col) override {
        if (row < 0 || col < 0 || row >= GetNumberRows() || col >= GetNumberCols()) {
            return {};
        }
        const std::size_t dataRow = m_editor.ViewRowToDataRow(row);
        return m_editor.GetCellWxString(dataRow, static_cast<std::size_t>(col));
    }

    void SetValue(int row, int col, const wxString& value) override {
        m_editor.RecordInteractiveCellEdit(row, col, value);
    }

    wxString GetColLabelValue(int col) override {
        if (col >= 0 && m_editor.HasHeaderRow()) {
            const auto colIndex = static_cast<std::size_t>(col);
            if (colIndex < m_editor.m_rows[0].size() && !m_editor.m_rows[0][colIndex].empty()) {
                const std::string& header = m_editor.m_rows[0][colIndex];
                return wxString::FromUTF8(header.data(), header.size());
            }
        }
        return wxString::Format("%d", col + 1);
    }

    wxString GetRowLabelValue(int row) override {
        return wxString::Format("%d", row + 1);
    }

    bool CanMeasureColUsingSameAttr(int col) const override {
        (void)col;
        return true;
    }

   private:
    CsvEditor& m_editor;
};

class CsvEditor::EditCommand {
   public:
    virtual ~EditCommand() = default;
    virtual void Apply(CsvEditor& editor) = 0;
    virtual void Revert(CsvEditor& editor) = 0;
    [[nodiscard]] virtual bool TouchesHeaderRow() const noexcept {
        return false;
    }
    [[nodiscard]] virtual std::pair<int, int> PreferredFocusCell(const CsvEditor& editor) const {
        (void)editor;
        return {0, 0};
    }
};

class CsvEditor::SetCellCommand final : public EditCommand {
   public:
    SetCellCommand(std::size_t dataRow, std::size_t col, std::string oldValue, std::string newValue,
                   std::size_t oldRowSize)
        : m_dataRow(dataRow),
          m_col(col),
          m_oldValue(std::move(oldValue)),
          m_newValue(std::move(newValue)),
          m_oldRowSize(oldRowSize) {}

    void Apply(CsvEditor& editor) override {
        if (m_dataRow >= editor.m_rows.size()) {
            return;
        }
        auto& row = editor.m_rows[m_dataRow];
        if (m_col >= row.size()) {
            if (m_newValue.empty()) {
                return;
            }
            row.resize(m_col + 1);
        }
        row[m_col] = m_newValue;
    }

    void Revert(CsvEditor& editor) override {
        if (m_dataRow >= editor.m_rows.size()) {
            return;
        }
        auto& row = editor.m_rows[m_dataRow];
        if (m_col < m_oldRowSize && m_col < row.size()) {
            row[m_col] = m_oldValue;
        }
        row.resize(m_oldRowSize);
    }

    bool TouchesHeaderRow() const noexcept override {
        return m_dataRow == 0;
    }

    std::pair<int, int> PreferredFocusCell(const CsvEditor& editor) const override {
        const auto viewRow = editor.DataRowToViewRow(m_dataRow);
        return {viewRow.value_or(0), static_cast<int>(m_col)};
    }

   private:
    std::size_t m_dataRow = 0;
    std::size_t m_col = 0;
    std::string m_oldValue;
    std::string m_newValue;
    std::size_t m_oldRowSize = 0;
};

class CsvEditor::BatchCellsCommand final : public EditCommand {
   public:
    struct CellDelta {
        std::size_t dataRow = 0;
        std::size_t col = 0;
        std::string oldValue;
        std::string newValue;
        std::size_t oldRowSize = 0;
    };

    BatchCellsCommand(std::vector<CellDelta> deltas, std::size_t oldRowCount, std::size_t newRowCount,
                      std::size_t oldColCount, std::size_t newColCount)
        : m_deltas(std::move(deltas)),
          m_oldRowCount(oldRowCount),
          m_newRowCount(newRowCount),
          m_oldColCount(oldColCount),
          m_newColCount(newColCount) {}

    void Apply(CsvEditor& editor) override {
        const int oldViewRows = editor.GetViewRowCount();
        const int oldCols = static_cast<int>(editor.m_columnCount);

        if (m_newRowCount > editor.m_rows.size()) {
            editor.m_rows.resize(m_newRowCount);
        }
        editor.m_columnCount = m_newColCount;

        for (const CellDelta& delta : m_deltas) {
            if (delta.dataRow >= editor.m_rows.size()) {
                continue;
            }
            auto& row = editor.m_rows[delta.dataRow];
            if (delta.col >= row.size()) {
                if (delta.newValue.empty()) {
                    continue;
                }
                row.resize(delta.col + 1);
            }
            row[delta.col] = delta.newValue;
        }

        editor.SyncGridDimensions(oldViewRows, oldCols, editor.GetViewRowCount(),
                                  static_cast<int>(editor.m_columnCount));
    }

    void Revert(CsvEditor& editor) override {
        const int oldViewRows = editor.GetViewRowCount();
        const int oldCols = static_cast<int>(editor.m_columnCount);

        for (auto it = m_deltas.rbegin(); it != m_deltas.rend(); ++it) {
            const CellDelta& delta = *it;
            if (delta.dataRow >= editor.m_rows.size()) {
                continue;
            }
            auto& row = editor.m_rows[delta.dataRow];
            if (delta.col < delta.oldRowSize && delta.col < row.size()) {
                row[delta.col] = delta.oldValue;
            }
            row.resize(delta.oldRowSize);
        }
        editor.m_rows.resize(m_oldRowCount);
        editor.m_columnCount = m_oldColCount;

        editor.SyncGridDimensions(oldViewRows, oldCols, editor.GetViewRowCount(),
                                  static_cast<int>(editor.m_columnCount));
    }

    bool TouchesHeaderRow() const noexcept override {
        return std::ranges::any_of(m_deltas, [](const CellDelta& delta) { return delta.dataRow == 0; }) ||
               m_oldRowCount != m_newRowCount;
    }

    std::pair<int, int> PreferredFocusCell(const CsvEditor& editor) const override {
        if (m_deltas.empty()) {
            return {0, 0};
        }
        const auto viewRow = editor.DataRowToViewRow(m_deltas.front().dataRow);
        return {viewRow.value_or(0), static_cast<int>(m_deltas.front().col)};
    }

   private:
    std::vector<CellDelta> m_deltas;
    std::size_t m_oldRowCount = 0;
    std::size_t m_newRowCount = 0;
    std::size_t m_oldColCount = 0;
    std::size_t m_newColCount = 0;
};

class CsvEditor::InsertRowsCommand final : public EditCommand {
   public:
    InsertRowsCommand(std::size_t dataPos, std::size_t count, std::size_t oldColCount, std::size_t newColCount)
        : m_dataPos(dataPos), m_count(count), m_oldColCount(oldColCount), m_newColCount(newColCount) {}

    void Apply(CsvEditor& editor) override {
        const int oldViewRows = editor.GetViewRowCount();
        const int oldCols = static_cast<int>(editor.m_columnCount);

        editor.m_columnCount = m_newColCount;
        std::vector<std::vector<std::string>> inserted(m_count, std::vector<std::string>(m_newColCount));
        const std::size_t clampedPos = std::min(m_dataPos, editor.m_rows.size());
        editor.m_rows.insert(editor.m_rows.begin() + static_cast<std::ptrdiff_t>(clampedPos),
                             std::make_move_iterator(inserted.begin()), std::make_move_iterator(inserted.end()));

        const int newViewRows = editor.GetViewRowCount();
        const int newCols = static_cast<int>(editor.m_columnCount);
        if (oldCols != newCols) {
            editor.SyncGridDimensions(oldViewRows, oldCols, newViewRows, newCols);
        } else if (newViewRows > oldViewRows) {
            const int viewPos = editor.DataRowToViewRow(clampedPos).value_or(0);
            editor.m_grid->ProcessTableMessage(wxGridTableMessage(editor.m_table, wxGRIDTABLE_NOTIFY_ROWS_INSERTED,
                                                                  viewPos, newViewRows - oldViewRows));
        }
    }

    void Revert(CsvEditor& editor) override {
        const int oldViewRows = editor.GetViewRowCount();
        const int oldCols = static_cast<int>(editor.m_columnCount);

        const std::size_t clampedPos = std::min(m_dataPos, editor.m_rows.size());
        const std::size_t removeCount = std::min(m_count, editor.m_rows.size() - clampedPos);
        const auto start = editor.m_rows.begin() + static_cast<std::ptrdiff_t>(clampedPos);
        const int viewPos = editor.DataRowToViewRow(clampedPos).value_or(0);
        editor.m_rows.erase(start, start + static_cast<std::ptrdiff_t>(removeCount));
        editor.m_columnCount = m_oldColCount;

        const int newViewRows = editor.GetViewRowCount();
        const int newCols = static_cast<int>(editor.m_columnCount);
        if (oldCols != newCols) {
            editor.SyncGridDimensions(oldViewRows, oldCols, newViewRows, newCols);
        } else if (newViewRows < oldViewRows) {
            editor.m_grid->ProcessTableMessage(wxGridTableMessage(editor.m_table, wxGRIDTABLE_NOTIFY_ROWS_DELETED,
                                                                  viewPos, oldViewRows - newViewRows));
        }
    }

    bool TouchesHeaderRow() const noexcept override {
        return m_dataPos == 0;
    }

    std::pair<int, int> PreferredFocusCell(const CsvEditor& editor) const override {
        return {editor.DataRowToViewRow(m_dataPos).value_or(0), 0};
    }

   private:
    std::size_t m_dataPos = 0;
    std::size_t m_count = 0;
    std::size_t m_oldColCount = 0;
    std::size_t m_newColCount = 0;
};

class CsvEditor::DeleteRowsCommand final : public EditCommand {
   public:
    explicit DeleteRowsCommand(std::vector<std::pair<std::size_t, std::vector<std::string>>> deletedRows)
        : m_deletedRows(std::move(deletedRows)) {}

    void Apply(CsvEditor& editor) override {
        for (auto it = m_deletedRows.rbegin(); it != m_deletedRows.rend(); ++it) {
            const std::size_t dataRow = it->first;
            if (dataRow >= editor.m_rows.size()) {
                continue;
            }
            const auto viewRow = editor.DataRowToViewRow(dataRow);
            editor.m_rows.erase(editor.m_rows.begin() + static_cast<std::ptrdiff_t>(dataRow));
            if (viewRow.has_value()) {
                editor.m_grid->ProcessTableMessage(
                    wxGridTableMessage(editor.m_table, wxGRIDTABLE_NOTIFY_ROWS_DELETED, *viewRow, 1));
            }
        }
    }

    void Revert(CsvEditor& editor) override {
        for (const auto& [dataRow, rowValues] : m_deletedRows) {
            const std::size_t insertPos = std::min(dataRow, editor.m_rows.size());
            editor.m_rows.insert(editor.m_rows.begin() + static_cast<std::ptrdiff_t>(insertPos), rowValues);
            if (const auto viewRow = editor.DataRowToViewRow(insertPos); viewRow.has_value()) {
                editor.m_grid->ProcessTableMessage(
                    wxGridTableMessage(editor.m_table, wxGRIDTABLE_NOTIFY_ROWS_INSERTED, *viewRow, 1));
            }
        }
    }

    bool TouchesHeaderRow() const noexcept override {
        return std::ranges::any_of(m_deletedRows, [](const auto& entry) { return entry.first == 0; });
    }

    std::pair<int, int> PreferredFocusCell(const CsvEditor& editor) const override {
        if (m_deletedRows.empty()) {
            return {0, 0};
        }
        return {editor.DataRowToViewRow(m_deletedRows.front().first).value_or(0), 0};
    }

   private:
    std::vector<std::pair<std::size_t, std::vector<std::string>>> m_deletedRows;
};

class CsvEditor::InsertColsCommand final : public EditCommand {
   public:
    InsertColsCommand(std::size_t colPos, std::size_t count, std::size_t oldRowCount, std::size_t newRowCount,
                      std::vector<std::size_t> oldRowSizes)
        : m_colPos(colPos),
          m_count(count),
          m_oldRowCount(oldRowCount),
          m_newRowCount(newRowCount),
          m_oldRowSizes(std::move(oldRowSizes)) {}

    void Apply(CsvEditor& editor) override {
        const int oldViewRows = editor.GetViewRowCount();
        const int oldCols = static_cast<int>(editor.m_columnCount);

        if (m_newRowCount > editor.m_rows.size()) {
            editor.m_rows.resize(m_newRowCount);
        }
        for (auto& row : editor.m_rows) {
            if (row.size() < m_colPos) {
                row.resize(m_colPos);
            }
            row.insert(row.begin() + static_cast<std::ptrdiff_t>(m_colPos), m_count, std::string{});
        }
        editor.m_columnCount += m_count;

        const int newViewRows = editor.GetViewRowCount();
        const int newCols = static_cast<int>(editor.m_columnCount);
        if (oldViewRows != newViewRows) {
            editor.SyncGridDimensions(oldViewRows, oldCols, newViewRows, newCols);
        } else {
            editor.m_grid->ProcessTableMessage(wxGridTableMessage(editor.m_table, wxGRIDTABLE_NOTIFY_COLS_INSERTED,
                                                                  static_cast<int>(m_colPos),
                                                                  static_cast<int>(m_count)));
        }
    }

    void Revert(CsvEditor& editor) override {
        const int oldViewRows = editor.GetViewRowCount();
        const int oldCols = static_cast<int>(editor.m_columnCount);

        for (std::size_t rowIdx = 0; rowIdx < editor.m_rows.size(); ++rowIdx) {
            auto& row = editor.m_rows[rowIdx];
            if (row.size() > m_colPos) {
                const std::size_t eraseCount = std::min(m_count, row.size() - m_colPos);
                const auto start = row.begin() + static_cast<std::ptrdiff_t>(m_colPos);
                row.erase(start, start + static_cast<std::ptrdiff_t>(eraseCount));
            }
            if (rowIdx < m_oldRowSizes.size()) {
                row.resize(m_oldRowSizes[rowIdx]);
            }
        }
        editor.m_rows.resize(m_oldRowCount);
        editor.m_columnCount = editor.m_columnCount >= m_count ? editor.m_columnCount - m_count : 0;

        const int newViewRows = editor.GetViewRowCount();
        const int newCols = static_cast<int>(editor.m_columnCount);
        if (oldViewRows != newViewRows) {
            editor.SyncGridDimensions(oldViewRows, oldCols, newViewRows, newCols);
        } else {
            editor.m_grid->ProcessTableMessage(wxGridTableMessage(editor.m_table, wxGRIDTABLE_NOTIFY_COLS_DELETED,
                                                                  static_cast<int>(m_colPos),
                                                                  static_cast<int>(m_count)));
        }
    }

    bool TouchesHeaderRow() const noexcept override {
        return true;
    }

    std::pair<int, int> PreferredFocusCell(const CsvEditor& editor) const override {
        (void)editor;
        return {0, static_cast<int>(m_colPos)};
    }

   private:
    std::size_t m_colPos = 0;
    std::size_t m_count = 0;
    std::size_t m_oldRowCount = 0;
    std::size_t m_newRowCount = 0;
    std::vector<std::size_t> m_oldRowSizes;
};

class CsvEditor::DeleteColsCommand final : public EditCommand {
   public:
    DeleteColsCommand(std::vector<std::size_t> cols, std::vector<std::vector<std::optional<std::string>>> savedValues,
                      std::size_t oldRowCount)
        : m_cols(std::move(cols)), m_savedValues(std::move(savedValues)), m_oldRowCount(oldRowCount) {}

    void Apply(CsvEditor& editor) override {
        const int oldViewRows = editor.GetViewRowCount();
        const int oldCols = static_cast<int>(editor.m_columnCount);

        for (auto it = m_cols.rbegin(); it != m_cols.rend(); ++it) {
            const std::size_t col = *it;
            for (auto& row : editor.m_rows) {
                if (col < row.size()) {
                    row.erase(row.begin() + static_cast<std::ptrdiff_t>(col));
                }
            }
            if (editor.m_columnCount > 0) {
                --editor.m_columnCount;
            }
            if (editor.m_columnCount > 0) {
                editor.m_grid->ProcessTableMessage(
                    wxGridTableMessage(editor.m_table, wxGRIDTABLE_NOTIFY_COLS_DELETED, static_cast<int>(col), 1));
            }
        }

        if (editor.m_columnCount == 0) {
            editor.m_rows.clear();
            const int currentCols = editor.m_grid->GetNumberCols();
            editor.SyncGridDimensions(oldViewRows, currentCols, 0, 0);
            (void)oldCols;
        }
    }

    void Revert(CsvEditor& editor) override {
        if (editor.m_columnCount == 0 && editor.m_rows.empty() && m_oldRowCount > 0) {
            const int oldViewRows = editor.GetViewRowCount();
            const int oldCols = static_cast<int>(editor.m_columnCount);
            editor.m_rows.resize(m_oldRowCount);
            for (std::size_t colIdx = 0; colIdx < m_cols.size(); ++colIdx) {
                const std::size_t col = m_cols[colIdx];
                for (std::size_t rowIdx = 0; rowIdx < editor.m_rows.size() && rowIdx < m_savedValues.size(); ++rowIdx) {
                    if (colIdx < m_savedValues[rowIdx].size() && m_savedValues[rowIdx][colIdx].has_value()) {
                        auto& row = editor.m_rows[rowIdx];
                        const std::size_t insertPos = std::min(col, row.size());
                        row.insert(row.begin() + static_cast<std::ptrdiff_t>(insertPos),
                                   *m_savedValues[rowIdx][colIdx]);
                    }
                }
                ++editor.m_columnCount;
            }
            editor.SyncGridDimensions(oldViewRows, oldCols, editor.GetViewRowCount(),
                                      static_cast<int>(editor.m_columnCount));
            return;
        }

        for (std::size_t colIdx = 0; colIdx < m_cols.size(); ++colIdx) {
            const std::size_t col = m_cols[colIdx];
            for (std::size_t rowIdx = 0; rowIdx < editor.m_rows.size() && rowIdx < m_savedValues.size(); ++rowIdx) {
                if (colIdx < m_savedValues[rowIdx].size() && m_savedValues[rowIdx][colIdx].has_value()) {
                    auto& row = editor.m_rows[rowIdx];
                    const std::size_t insertPos = std::min(col, row.size());
                    row.insert(row.begin() + static_cast<std::ptrdiff_t>(insertPos), *m_savedValues[rowIdx][colIdx]);
                }
            }
            ++editor.m_columnCount;
            editor.m_grid->ProcessTableMessage(
                wxGridTableMessage(editor.m_table, wxGRIDTABLE_NOTIFY_COLS_INSERTED, static_cast<int>(col), 1));
        }
    }

    bool TouchesHeaderRow() const noexcept override {
        return true;
    }

    std::pair<int, int> PreferredFocusCell(const CsvEditor& editor) const override {
        (void)editor;
        if (m_cols.empty()) {
            return {0, 0};
        }
        return {0, static_cast<int>(m_cols.front())};
    }

   private:
    std::vector<std::size_t> m_cols;
    std::vector<std::vector<std::optional<std::string>>> m_savedValues;
    std::size_t m_oldRowCount = 0;
};

class CsvEditor::ReplaceAllDataCommand final : public EditCommand {
   public:
    ReplaceAllDataCommand(std::vector<std::vector<std::string>> targetRows, std::size_t targetColCount,
                          bool coalescable = false)
        : m_snapshotRows(std::move(targetRows)), m_snapshotColCount(targetColCount), m_coalescable(coalescable) {}

    void Apply(CsvEditor& editor) override {
        SwapState(editor);
    }

    void Revert(CsvEditor& editor) override {
        SwapState(editor);
    }

    [[nodiscard]] bool IsCoalescable() const noexcept {
        return m_coalescable;
    }

    [[nodiscard]] bool MatchesSnapshot(const std::vector<std::vector<std::string>>& rows,
                                       std::size_t colCount) const noexcept {
        return m_snapshotColCount == colCount && m_snapshotRows == rows;
    }

    bool TouchesHeaderRow() const noexcept override {
        return true;
    }

   private:
    void SwapState(CsvEditor& editor) {
        const int oldViewRows = editor.GetViewRowCount();
        const int oldCols = static_cast<int>(editor.m_columnCount);
        std::swap(editor.m_rows, m_snapshotRows);
        std::swap(editor.m_columnCount, m_snapshotColCount);
        editor.SyncGridDimensions(oldViewRows, oldCols, editor.GetViewRowCount(),
                                  static_cast<int>(editor.m_columnCount));
    }

    std::vector<std::vector<std::string>> m_snapshotRows;
    std::size_t m_snapshotColCount = 0;
    bool m_coalescable = false;
};

CsvEditor::CsvEditor(wxWindow* parent) : CsvEditor(parent, {}) {}

CsvEditor::CsvEditor(wxWindow* parent, Callbacks callbacks) : wxPanel(parent), m_callbacks(std::move(callbacks)) {
    auto* rootSizer = new wxBoxSizer(wxVERTICAL);

    auto* toolbarPanel = new wxPanel(this, wxID_ANY);
    auto* toolbarSizer = new wxBoxSizer(wxHORIZONTAL);

    m_firstRowAsHeaderCheckBox = new wxCheckBox(toolbarPanel, wxID_ANY, _("First Row As Header"));
    m_firstRowAsHeaderCheckBox->SetValue(true);
    toolbarSizer->Add(m_firstRowAsHeaderCheckBox, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

    m_addRowButton = new wxButton(toolbarPanel, wxID_ANY, _("+ Row"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_deleteRowButton =
        new wxButton(toolbarPanel, wxID_ANY, _("- Row"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_addColButton =
        new wxButton(toolbarPanel, wxID_ANY, _("+ Column"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_deleteColButton =
        new wxButton(toolbarPanel, wxID_ANY, _("- Column"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);

    toolbarSizer->Add(m_addRowButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    toolbarSizer->Add(m_deleteRowButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    toolbarSizer->Add(m_addColButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    toolbarSizer->Add(m_deleteColButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

    toolbarSizer->AddStretchSpacer();

    m_summaryLabel = new wxStaticText(toolbarPanel, wxID_ANY, wxEmptyString);
    toolbarSizer->Add(m_summaryLabel, 0, wxALIGN_CENTER_VERTICAL);

    toolbarPanel->SetSizer(toolbarSizer);
    rootSizer->Add(toolbarPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(6));

    m_grid = new wxGrid(this, wxID_ANY);
    m_table = new CsvGridTable(*this);
    m_grid->SetTable(m_table, true, wxGrid::wxGridSelectCells);
    m_grid->EnableEditing(true);
    m_grid->EnableGridLines(true);
    m_grid->EnableDragGridSize(false);
    m_grid->EnableDragColMove(false);
    m_grid->EnableDragColSize(true);
    m_grid->EnableDragRowSize(true);
    m_grid->SetMargins(0, 0);
    m_grid->SetColLabelAlignment(wxALIGN_CENTER, wxALIGN_CENTER);
    m_grid->SetRowLabelAlignment(wxALIGN_CENTER, wxALIGN_CENTER);
    m_grid->SetDefaultCellAlignment(wxALIGN_LEFT, wxALIGN_TOP);
    m_grid->SetDefaultColSize(FromDIP(kMinColumnWidthDip), false);
    m_defaultColLabelHeight = m_grid->GetColLabelSize();
    m_defaultRowHeight = m_grid->GetDefaultRowSize();

    rootSizer->Add(m_grid, 1, wxEXPAND | wxALL, 0);
    SetSizer(rootSizer);

    m_firstRowAsHeaderCheckBox->Bind(wxEVT_CHECKBOX, &CsvEditor::HandleFirstRowAsHeaderCheckBox, this);
    m_addRowButton->Bind(wxEVT_BUTTON, &CsvEditor::HandleAddRowClick, this);
    m_deleteRowButton->Bind(wxEVT_BUTTON, &CsvEditor::HandleDeleteRowClick, this);
    m_addColButton->Bind(wxEVT_BUTTON, &CsvEditor::HandleAddColClick, this);
    m_deleteColButton->Bind(wxEVT_BUTTON, &CsvEditor::HandleDeleteColClick, this);

    m_grid->Bind(wxEVT_KEY_DOWN, &CsvEditor::HandleGridKeyDown, this);
    m_grid->Bind(wxEVT_GRID_CELL_RIGHT_CLICK, &CsvEditor::HandleGridCellRightClick, this);
    m_grid->Bind(wxEVT_GRID_LABEL_RIGHT_CLICK, &CsvEditor::HandleGridLabelRightClick, this);
    m_grid->Bind(wxEVT_GRID_LABEL_LEFT_DCLICK, &CsvEditor::HandleGridLabelLeftDoubleClick, this);
    m_grid->Bind(wxEVT_GRID_SELECT_CELL, &CsvEditor::HandleGridSelectCell, this);
    m_grid->Bind(wxEVT_GRID_RANGE_SELECTED, &CsvEditor::HandleGridRangeSelected, this);
    m_grid->Bind(wxEVT_GRID_CELL_CHANGED, &CsvEditor::HandleGridCellChanged, this);

    UpdateSummaryLabel();
    UpdateActionButtons();
    Layout();
}

CsvEditor::~CsvEditor() {
    if (m_grid != nullptr) {
        if (m_grid->IsCellEditControlShown()) {
            m_grid->DisableCellEditControl();
        }
        m_grid->Unbind(wxEVT_KEY_DOWN, &CsvEditor::HandleGridKeyDown, this);
        m_grid->Unbind(wxEVT_GRID_CELL_RIGHT_CLICK, &CsvEditor::HandleGridCellRightClick, this);
        m_grid->Unbind(wxEVT_GRID_LABEL_RIGHT_CLICK, &CsvEditor::HandleGridLabelRightClick, this);
        m_grid->Unbind(wxEVT_GRID_LABEL_LEFT_DCLICK, &CsvEditor::HandleGridLabelLeftDoubleClick, this);
        m_grid->Unbind(wxEVT_GRID_SELECT_CELL, &CsvEditor::HandleGridSelectCell, this);
        m_grid->Unbind(wxEVT_GRID_RANGE_SELECTED, &CsvEditor::HandleGridRangeSelected, this);
        m_grid->Unbind(wxEVT_GRID_CELL_CHANGED, &CsvEditor::HandleGridCellChanged, this);
    }
    DestroyChildren();
    m_firstRowAsHeaderCheckBox = nullptr;
    m_addRowButton = nullptr;
    m_deleteRowButton = nullptr;
    m_addColButton = nullptr;
    m_deleteColButton = nullptr;
    m_summaryLabel = nullptr;
    m_grid = nullptr;
    m_table = nullptr;
}

bool CsvEditor::HasHeaderRow() const noexcept {
    return m_firstRowAsHeader && !m_rows.empty();
}

int CsvEditor::GetViewRowCount() const noexcept {
    if (m_rows.empty()) {
        return 0;
    }
    return static_cast<int>(HasHeaderRow() ? m_rows.size() - 1 : m_rows.size());
}

std::size_t CsvEditor::ViewRowToDataRow(int viewRow) const noexcept {
    const std::size_t base = HasHeaderRow() ? 1U : 0U;
    return static_cast<std::size_t>(std::max(0, viewRow)) + base;
}

std::optional<int> CsvEditor::DataRowToViewRow(std::size_t dataRow) const noexcept {
    if (HasHeaderRow()) {
        if (dataRow == 0) {
            return std::nullopt;
        }
        return static_cast<int>(dataRow - 1);
    }
    return static_cast<int>(dataRow);
}

std::string CsvEditor::GetCellUtf8(std::size_t dataRow, std::size_t col) const {
    if (dataRow >= m_rows.size() || col >= m_rows[dataRow].size()) {
        return {};
    }
    return m_rows[dataRow][col];
}

wxString CsvEditor::GetCellWxString(std::size_t dataRow, std::size_t col) const {
    if (dataRow >= m_rows.size() || col >= m_rows[dataRow].size()) {
        return {};
    }
    const std::string& field = m_rows[dataRow][col];
    return wxString::FromUTF8(field.data(), field.size());
}

bool CsvEditor::NewDocument() {
    CommitActiveCellEdit();
    if (!ConfirmSaveBeforeDiscard()) {
        return false;
    }

    DiscardDocument();
    return true;
}

void CsvEditor::DiscardDocument() {
    CommitActiveCellEdit();
    m_currentFile = wxFileName();
    m_loadedText.clear();
    m_lineEnding = DefaultCsvLineEnding();
    m_firstRowAsHeader = false;
    m_firstRowAsHeaderCheckBox->SetValue(false);
    if (m_callbacks.firstRowAsHeaderChanged) {
        m_callbacks.firstRowAsHeaderChanged(false);
    }

    std::vector<std::vector<std::string>> initialRows(kDefaultNewDocumentRows,
                                                      std::vector<std::string>(kDefaultNewDocumentCols));
    ResetTableModel(std::move(initialRows), kDefaultNewDocumentCols, LoadBehavior::ResetToTop);
    ClearUndoHistory();
    RequestDocumentWatch();
    NotifyDocumentChanged(ChangeReason::NewDocument);
}

bool CsvEditor::ShowOpenDialog() {
    if (!m_callbacks.selectOpenFile) {
        return false;
    }

    const std::optional<wxFileName> selectedFile = m_callbacks.selectOpenFile();
    return selectedFile && selectedFile->IsOk() && OpenFile(*selectedFile);
}

bool CsvEditor::OpenFile(const wxFileName& filePath, bool confirmDiscard) {
    CommitActiveCellEdit();
    wxFileName absolutePath(filePath);
    absolutePath.MakeAbsolute();

    if (!absolutePath.FileExists()) {
        NotifyError(ErrorCode::FileDoesNotExist, absolutePath);
        return false;
    }
    if (!absolutePath.IsFileReadable()) {
        NotifyError(ErrorCode::FileNotReadable, absolutePath);
        return false;
    }

    wxString text;
    if (!ReadDocumentUtf8(absolutePath, text)) {
        NotifyError(ErrorCode::FileReadFailed, absolutePath);
        return false;
    }

    if (confirmDiscard) {
        if (!ConfirmSaveBeforeDiscard()) {
            return false;
        }

        // Re-read after modal confirmation in case the target changed while prompted.
        if (!ReadDocumentUtf8(absolutePath, text)) {
            NotifyError(ErrorCode::FileReadFailed, absolutePath);
            return false;
        }
    }

    std::size_t errorRecord = 0;
    if (!LoadCsvText(text, LoadBehavior::ResetToTop, &errorRecord)) {
        NotifyError(ErrorCode::InvalidCsvSyntax, absolutePath, errorRecord);
        return false;
    }

    m_currentFile = absolutePath;
    m_loadedText = text;
    RequestDocumentWatch();
    NotifyStatusChanged(Status::Loading);
    NotifyDocumentChanged(ChangeReason::Opened);
    return true;
}

bool CsvEditor::Save() {
    CommitActiveCellEdit();
    return m_currentFile.IsOk() ? SaveFile(m_currentFile) : SaveAs();
}

bool CsvEditor::SaveAs() {
    CommitActiveCellEdit();
    if (!m_callbacks.selectSaveFile) {
        return false;
    }

    const std::optional<wxFileName> selectedFile = m_callbacks.selectSaveFile(m_currentFile);
    return selectedFile && selectedFile->IsOk() && SaveFile(*selectedFile);
}

bool CsvEditor::ConfirmSaveBeforeDiscard() {
    CommitActiveCellEdit();
    const bool fileMissing = m_currentFile.IsOk() && !m_currentFile.FileExists();
    if (!HasUnsavedChanges() && !fileMissing) {
        return true;
    }

    if (!m_callbacks.confirmSaveBeforeDiscard) {
        return false;
    }

    const SavePrompt prompt = {
        .reason = fileMissing ? SavePromptReason::FileRemoved : SavePromptReason::UnsavedChanges,
        .filePath = m_currentFile,
    };
    switch (m_callbacks.confirmSaveBeforeDiscard(prompt)) {
        case SavePromptDecision::Save:
            return m_currentFile.IsOk() ? SaveFile(m_currentFile, fileMissing) : SaveAs();
        case SavePromptDecision::Discard:
            return true;
        case SavePromptDecision::Cancel:
            return false;
    }

    return false;
}

bool CsvEditor::SaveFile(const wxFileName& filePath, bool missingFileRecreationConfirmed) {
    wxFileName absolutePath(filePath);
    absolutePath.MakeAbsolute();
    const bool targetWasMissing = !absolutePath.FileExists();

    if (!targetWasMissing && !absolutePath.IsFileWritable()) {
        NotifyError(ErrorCode::FileNotWritable, absolutePath);
        return false;
    }
    if (!ConfirmOverwriteExternalChanges(absolutePath, missingFileRecreationConfirmed)) {
        return false;
    }

    const wxString text = GetCsvText();
    if (!WriteFileUtf8(absolutePath, text)) {
        NotifyError(ErrorCode::FileWriteFailed, absolutePath);
        return false;
    }

    const bool pathChanged = !m_currentFile.IsOk() || !m_currentFile.SameAs(absolutePath);
    m_currentFile = absolutePath;
    m_loadedText = text;
    MarkSaved();
    if (pathChanged || targetWasMissing) {
        RequestDocumentWatch();
    }

    NotifyStatusChanged(Status::Saved);
    NotifyDocumentChanged(ChangeReason::Saved, pathChanged || targetWasMissing);
    return true;
}

bool CsvEditor::ConfirmOverwriteExternalChanges(const wxFileName& filePath, bool missingFileRecreationConfirmed) {
    if (!m_currentFile.IsOk() || !m_currentFile.SameAs(filePath)) {
        return true;
    }

    OverwritePromptReason reason = OverwritePromptReason::FileRemoved;
    if (!filePath.FileExists()) {
        if (missingFileRecreationConfirmed) {
            return true;
        }
    } else {
        wxString onDisk;
        if (!ReadDocumentUtf8(filePath, onDisk)) {
            NotifyError(ErrorCode::ExternalChangeCheckFailed, filePath);
            return false;
        }
        if (onDisk == m_loadedText) {
            return true;
        }
        reason = OverwritePromptReason::FileChanged;
    }

    if (!m_callbacks.confirmOverwriteExternalChanges) {
        return false;
    }
    return m_callbacks.confirmOverwriteExternalChanges({.reason = reason, .filePath = filePath}) ==
           OverwritePromptDecision::Proceed;
}

bool CsvEditor::ParseUtf8Csv(std::string_view utf8, CsvResult& parsed, std::size_t* errorRecordNumber) const {
    std::optional<CsvError> parseError;
    const auto HandleParseSuccess = [&](const CsvResult& csv) { parsed = csv; };
    const auto HandleParseError = [&](const CsvError& error) { parseError = error; };
    const CsvParser parser({.delimiter = m_delimiter}, HandleParseSuccess, HandleParseError);
    parser.Parse(utf8);
    if (parseError.has_value()) {
        if (errorRecordNumber != nullptr) {
            *errorRecordNumber = parseError->recordNumber;
        }
        return false;
    }
    return true;
}

bool CsvEditor::LoadCsvText(const wxString& text, LoadBehavior loadBehavior, std::size_t* errorRecordNumber) {
    CommitActiveCellEdit();
    const std::string utf8 = ToUtf8(text);

    CsvResult parsed;
    if (!ParseUtf8Csv(utf8, parsed, errorRecordNumber)) {
        return false;
    }

    m_lineEnding = DetectCsvLineEnding(utf8);
    ResetTableModel(std::move(parsed.rows), parsed.columnCount, loadBehavior);
    ClearUndoHistory();
    return true;
}

bool CsvEditor::ReplaceCsvFromSource(const wxString& text, std::size_t* errorRecordNumber) {
    CommitActiveCellEdit();
    const std::string utf8 = ToUtf8(text);

    CsvResult parsed;
    if (!ParseUtf8Csv(utf8, parsed, errorRecordNumber)) {
        return false;
    }

    m_lineEnding = DetectCsvLineEnding(utf8);
    if (parsed.rows == m_rows && parsed.columnCount == m_columnCount) {
        return true;
    }

    ReplaceRowsWithCommand(std::move(parsed.rows), parsed.columnCount);
    return true;
}

void CsvEditor::ClearTable(const wxFileName& currentFile, const wxString& baselineText) {
    CommitActiveCellEdit();
    m_currentFile = currentFile;
    m_loadedText = baselineText;
    if (!baselineText.IsEmpty()) {
        m_lineEnding = DetectCsvLineEnding(ToUtf8(baselineText));
    } else {
        m_lineEnding = DefaultCsvLineEnding();
    }
    ResetTableModel({}, 0, LoadBehavior::ResetToTop);
    ClearUndoHistory();
    RequestDocumentWatch();
}

wxString CsvEditor::GetCsvText() const {
    const std::string serialized = SerializeCsv(m_rows, {.delimiter = m_delimiter, .lineEnding = m_lineEnding});
    return wxString::FromUTF8(serialized.data(), serialized.size());
}

const wxFileName& CsvEditor::GetCurrentFile() const noexcept {
    return m_currentFile;
}

void CsvEditor::RelocateCurrentFile(const wxFileName& filePath) {
    wxFileName absolutePath(filePath);
    absolutePath.MakeAbsolute();
    m_currentFile = absolutePath;
    RequestDocumentWatch();
}

void CsvEditor::SetDocumentBaseline(const wxFileName& filePath, const wxString& baselineText) {
    wxFileName absolutePath(filePath);
    absolutePath.MakeAbsolute();
    m_currentFile = absolutePath;
    m_loadedText = baselineText;
    RequestDocumentWatch();
}

bool CsvEditor::HasUnsavedChanges() const {
    return !m_savePointIndex.has_value() || m_undoIndex != *m_savePointIndex;
}

void CsvEditor::MarkSaved() {
    m_savePointIndex = m_undoIndex;
}

void CsvEditor::SetFirstRowAsHeader(bool enabled) {
    CommitActiveCellEdit();
    const bool wasHeader = HasHeaderRow();
    m_firstRowAsHeader = enabled;
    m_firstRowAsHeaderCheckBox->SetValue(enabled);
    const bool isHeader = HasHeaderRow();

    if (wasHeader != isHeader) {
        const wxGridUpdateLocker updates(m_grid);
        if (isHeader) {
            m_grid->ProcessTableMessage(wxGridTableMessage(m_table, wxGRIDTABLE_NOTIFY_ROWS_DELETED, 0, 1));
        } else {
            m_grid->ProcessTableMessage(wxGridTableMessage(m_table, wxGRIDTABLE_NOTIFY_ROWS_INSERTED, 0, 1));
            if (!m_rows.empty() && std::ranges::any_of(m_rows[0], [](const std::string& cell) {
                    return cell.find('\n') != std::string::npos;
                })) {
                m_grid->AutoSizeRow(0, false);
            }
        }
        UpdateColumnLabels();
        m_grid->ForceRefresh();
    } else {
        UpdateColumnLabels();
    }

    UpdateSummaryLabel();
    UpdateActionButtons();
    if (m_callbacks.firstRowAsHeaderChanged) {
        m_callbacks.firstRowAsHeaderChanged(enabled);
    }
}

bool CsvEditor::IsFirstRowAsHeader() const noexcept {
    return m_firstRowAsHeader;
}

void CsvEditor::InsertRowBefore() {
    CommitActiveCellEdit();
    if (m_rows.empty()) {
        InsertRowsAt(0, 1);
        return;
    }

    const int viewRowCount = GetViewRowCount();
    int targetViewRow = 0;
    const std::vector<int> selectedRows = GetTargetViewRows();
    if (!selectedRows.empty()) {
        targetViewRow = selectedRows.front();
    } else if (m_grid->GetGridCursorRow() >= 0 && m_grid->GetGridCursorRow() < viewRowCount) {
        targetViewRow = m_grid->GetGridCursorRow();
    }

    const std::size_t dataPos = viewRowCount == 0 ? m_rows.size() : ViewRowToDataRow(targetViewRow);
    InsertRowsAt(dataPos, 1);
}

void CsvEditor::InsertRowAfter() {
    CommitActiveCellEdit();
    if (m_rows.empty()) {
        InsertRowsAt(0, 1);
        return;
    }

    const int viewRowCount = GetViewRowCount();
    if (viewRowCount == 0) {
        InsertRowsAt(m_rows.size(), 1);
        return;
    }

    int targetViewRow = viewRowCount - 1;
    const std::vector<int> selectedRows = GetTargetViewRows();
    if (!selectedRows.empty()) {
        targetViewRow = selectedRows.back();
    } else if (m_grid->GetGridCursorRow() >= 0 && m_grid->GetGridCursorRow() < viewRowCount) {
        targetViewRow = m_grid->GetGridCursorRow();
    }

    InsertRowsAt(ViewRowToDataRow(targetViewRow) + 1, 1);
}

void CsvEditor::AppendRow() {
    CommitActiveCellEdit();
    InsertRowsAt(m_rows.size(), 1);
}

void CsvEditor::DeleteSelectedRows() {
    CommitActiveCellEdit();
    const std::vector<int> viewRows = GetTargetViewRows();
    if (viewRows.empty()) {
        return;
    }

    std::vector<std::pair<std::size_t, std::vector<std::string>>> deletedRows;
    deletedRows.reserve(viewRows.size());
    for (const int viewRow : viewRows) {
        const std::size_t dataRow = ViewRowToDataRow(viewRow);
        if (dataRow < m_rows.size()) {
            deletedRows.emplace_back(dataRow, m_rows[dataRow]);
        }
    }
    if (deletedRows.empty()) {
        return;
    }

    ApplyCommand(std::make_unique<DeleteRowsCommand>(std::move(deletedRows)));
}

void CsvEditor::InsertColumnBefore() {
    CommitActiveCellEdit();
    if (m_columnCount == 0) {
        InsertColsAt(0, 1);
        return;
    }

    int targetCol = 0;
    const std::vector<int> selectedCols = GetTargetCols();
    if (!selectedCols.empty()) {
        targetCol = selectedCols.front();
    } else if (m_grid->GetGridCursorCol() >= 0 && m_grid->GetGridCursorCol() < static_cast<int>(m_columnCount)) {
        targetCol = m_grid->GetGridCursorCol();
    }

    InsertColsAt(static_cast<std::size_t>(targetCol), 1);
}

void CsvEditor::InsertColumnAfter() {
    CommitActiveCellEdit();
    if (m_columnCount == 0) {
        InsertColsAt(0, 1);
        return;
    }

    int targetCol = static_cast<int>(m_columnCount) - 1;
    const std::vector<int> selectedCols = GetTargetCols();
    if (!selectedCols.empty()) {
        targetCol = selectedCols.back();
    } else if (m_grid->GetGridCursorCol() >= 0 && m_grid->GetGridCursorCol() < static_cast<int>(m_columnCount)) {
        targetCol = m_grid->GetGridCursorCol();
    }

    InsertColsAt(static_cast<std::size_t>(targetCol) + 1, 1);
}

void CsvEditor::AppendColumn() {
    CommitActiveCellEdit();
    InsertColsAt(m_columnCount, 1);
}

void CsvEditor::DeleteSelectedColumns() {
    CommitActiveCellEdit();
    const std::vector<int> cols = GetTargetCols();
    if (cols.empty()) {
        return;
    }

    std::vector<std::size_t> colIndices;
    colIndices.reserve(cols.size());
    for (const int col : cols) {
        if (col >= 0 && static_cast<std::size_t>(col) < m_columnCount) {
            colIndices.push_back(static_cast<std::size_t>(col));
        }
    }
    if (colIndices.empty()) {
        return;
    }

    std::vector<std::vector<std::optional<std::string>>> savedValues(m_rows.size());
    for (std::size_t rowIdx = 0; rowIdx < m_rows.size(); ++rowIdx) {
        savedValues[rowIdx].resize(colIndices.size());
        for (std::size_t colSlot = 0; colSlot < colIndices.size(); ++colSlot) {
            const std::size_t col = colIndices[colSlot];
            if (col < m_rows[rowIdx].size()) {
                savedValues[rowIdx][colSlot] = m_rows[rowIdx][col];
            }
        }
    }

    ApplyCommand(std::make_unique<DeleteColsCommand>(std::move(colIndices), std::move(savedValues), m_rows.size()));
}

void CsvEditor::AutoSizeColumns() {
    const int cols = m_grid->GetNumberCols();
    if (cols <= 0) {
        return;
    }

    const wxGridUpdateLocker updates(m_grid);
    const int minimumWidth = m_grid->FromDIP(kMinColumnWidthDip);
    const int maximumContentWidth = m_grid->FromDIP(kMaxContentWidthDip);
    const int cellPadding = m_grid->FromDIP(kCellPaddingDip);
    const int sampleRows = std::min(m_grid->GetNumberRows(), kRowsToMeasure);

    std::vector<int> columnWidths(static_cast<std::size_t>(cols), minimumWidth);
    wxClientDC textDC(m_grid);
    textDC.SetFont(m_grid->GetDefaultCellFont());
    for (int row = 0; row < sampleRows; ++row) {
        for (int col = 0; col < cols; ++col) {
            if (columnWidths[static_cast<std::size_t>(col)] >= maximumContentWidth) {
                continue;
            }
            const wxString value = m_table->GetValue(row, col);
            if (!value.empty()) {
                const int width = textDC.GetMultiLineTextExtent(value).GetWidth() + cellPadding;
                columnWidths[static_cast<std::size_t>(col)] =
                    std::clamp(width, columnWidths[static_cast<std::size_t>(col)], maximumContentWidth);
            }
        }
    }

    textDC.SetFont(m_grid->GetLabelFont());
    for (int col = 0; col < cols; ++col) {
        const wxString label = m_table->GetColLabelValue(col);
        const int headerWidth = textDC.GetMultiLineTextExtent(label).GetWidth() + cellPadding;
        m_grid->SetColSize(col,
                           std::clamp(headerWidth, columnWidths[static_cast<std::size_t>(col)], maximumContentWidth));
    }
}

void CsvEditor::Undo() {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        if (editorCtrl->CanUndo()) {
            editorCtrl->Undo();
            return;
        }
        CommitActiveCellEdit();
    }
    if (!CanUndo()) {
        return;
    }

    EditCommand& command = *m_undoStack[m_undoIndex - 1];
    {
        const wxGridUpdateLocker updates(m_grid);
        command.Revert(*this);
        --m_undoIndex;
        if (command.TouchesHeaderRow()) {
            UpdateColumnLabels();
        }
        m_grid->ForceRefresh();
    }
    FinishUndoRedo(command);
}

void CsvEditor::Redo() {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        if (editorCtrl->CanRedo()) {
            editorCtrl->Redo();
            return;
        }
        CommitActiveCellEdit();
    }
    if (!CanRedo()) {
        return;
    }

    EditCommand& command = *m_undoStack[m_undoIndex];
    {
        const wxGridUpdateLocker updates(m_grid);
        command.Apply(*this);
        ++m_undoIndex;
        if (command.TouchesHeaderRow()) {
            UpdateColumnLabels();
        }
        m_grid->ForceRefresh();
    }
    FinishUndoRedo(command);
}

void CsvEditor::Copy() {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        editorCtrl->Copy();
        return;
    }

    const std::vector<std::pair<int, int>> cells = GetTargetViewCells();
    if (cells.empty()) {
        return;
    }

    int minRow = cells.front().first;
    int maxRow = minRow;
    int minCol = cells.front().second;
    int maxCol = minCol;
    for (const auto& [row, col] : cells) {
        minRow = std::min(minRow, row);
        maxRow = std::max(maxRow, row);
        minCol = std::min(minCol, col);
        maxCol = std::max(maxCol, col);
    }

    std::vector<std::vector<std::string>> clipboardRows;
    clipboardRows.reserve(static_cast<std::size_t>(maxRow - minRow + 1));
    for (int row = minRow; row <= maxRow; ++row) {
        std::vector<std::string> line;
        line.reserve(static_cast<std::size_t>(maxCol - minCol + 1));
        const std::size_t dataRow = ViewRowToDataRow(row);
        for (int col = minCol; col <= maxCol; ++col) {
            line.push_back(GetCellUtf8(dataRow, static_cast<std::size_t>(col)));
        }
        clipboardRows.push_back(std::move(line));
    }

    wxClipboardLocker clipboard;
    if (!clipboard) {
        return;
    }
    wxTheClipboard->SetData(new wxTextDataObject(FormatClipboardTsv(clipboardRows)));
}

void CsvEditor::Cut() {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        editorCtrl->Cut();
        return;
    }

    Copy();
    ClearSelection();
}

void CsvEditor::Paste() {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        editorCtrl->Paste();
        return;
    }

    wxString text;
    {
        wxClipboardLocker clipboard;
        if (!clipboard || !wxTheClipboard->IsSupported(wxDF_TEXT)) {
            return;
        }
        wxTextDataObject data;
        if (!wxTheClipboard->GetData(data)) {
            return;
        }
        text = data.GetText();
    }

    const std::vector<std::vector<std::string>> pasted = ParseClipboardTsv(text);
    if (pasted.empty()) {
        return;
    }

    const std::vector<std::pair<int, int>> selectedCells = GetTargetViewCells();
    if (pasted.size() == 1 && pasted[0].size() == 1 && selectedCells.size() > 1) {
        std::vector<BatchCellsCommand::CellDelta> deltas;
        deltas.reserve(selectedCells.size());
        for (const auto& [viewRow, col] : selectedCells) {
            const std::size_t dataRow = ViewRowToDataRow(viewRow);
            const std::size_t colIdx = static_cast<std::size_t>(col);
            const std::string oldVal = GetCellUtf8(dataRow, colIdx);
            if (oldVal != pasted[0][0]) {
                deltas.push_back({.dataRow = dataRow,
                                  .col = colIdx,
                                  .oldValue = oldVal,
                                  .newValue = pasted[0][0],
                                  .oldRowSize = m_rows[dataRow].size()});
            }
        }
        if (!deltas.empty()) {
            ApplyCommand(std::make_unique<BatchCellsCommand>(std::move(deltas), m_rows.size(), m_rows.size(),
                                                             m_columnCount, m_columnCount));
        }
        return;
    }

    int startRow = 0;
    int startCol = 0;
    if (!selectedCells.empty()) {
        startRow = selectedCells.front().first;
        startCol = selectedCells.front().second;
        for (const auto& [row, col] : selectedCells) {
            startRow = std::min(startRow, row);
            startCol = std::min(startCol, col);
        }
    } else if (m_grid->GetGridCursorRow() >= 0 && m_grid->GetGridCursorCol() >= 0) {
        startRow = m_grid->GetGridCursorRow();
        startCol = m_grid->GetGridCursorCol();
    }

    PasteRangeAt(startRow, startCol, pasted);
}

void CsvEditor::PasteRangeAt(int startViewRow, int startCol, const std::vector<std::vector<std::string>>& values) {
    if (values.empty()) {
        return;
    }

    const auto maxRowIt = std::ranges::max_element(
        values, [](const auto& left, const auto& right) { return left.size() < right.size(); });
    const std::size_t maxPasteCols = maxRowIt != values.end() ? maxRowIt->size() : 0;
    if (maxPasteCols == 0) {
        return;
    }

    const std::size_t startDataRow = m_rows.empty() ? 0 : ViewRowToDataRow(startViewRow);
    const std::size_t startColIdx = static_cast<std::size_t>(std::max(0, startCol));
    const std::size_t newRowCount = std::max(m_rows.size(), startDataRow + values.size());
    const std::size_t newColCount = std::max(m_columnCount, startColIdx + maxPasteCols);

    std::vector<BatchCellsCommand::CellDelta> deltas;
    for (std::size_t rowOffset = 0; rowOffset < values.size(); ++rowOffset) {
        const std::size_t dataRow = startDataRow + rowOffset;
        const std::size_t oldRowSize = dataRow < m_rows.size() ? m_rows[dataRow].size() : 0;
        for (std::size_t colOffset = 0; colOffset < values[rowOffset].size(); ++colOffset) {
            const std::size_t colIdx = startColIdx + colOffset;
            const std::string oldValue = dataRow < m_rows.size() ? GetCellUtf8(dataRow, colIdx) : std::string{};
            const std::string& newValue = values[rowOffset][colOffset];
            if (oldValue != newValue ||
                (newRowCount > m_rows.size() && dataRow >= m_rows.size() && !newValue.empty())) {
                deltas.push_back({.dataRow = dataRow,
                                  .col = colIdx,
                                  .oldValue = oldValue,
                                  .newValue = newValue,
                                  .oldRowSize = oldRowSize});
            }
        }
    }

    if (deltas.empty() && newRowCount == m_rows.size() && newColCount == m_columnCount) {
        return;
    }

    ApplyCommand(
        std::make_unique<BatchCellsCommand>(std::move(deltas), m_rows.size(), newRowCount, m_columnCount, newColCount));
}

void CsvEditor::ClearSelection() {
    CommitActiveCellEdit();
    const std::vector<std::pair<int, int>> cells = GetTargetViewCells();
    if (cells.empty()) {
        return;
    }

    std::vector<BatchCellsCommand::CellDelta> deltas;
    for (const auto& [viewRow, col] : cells) {
        const std::size_t dataRow = ViewRowToDataRow(viewRow);
        const std::size_t colIdx = static_cast<std::size_t>(col);
        if (dataRow >= m_rows.size()) {
            continue;
        }
        const std::string oldValue = GetCellUtf8(dataRow, colIdx);
        if (!oldValue.empty()) {
            deltas.push_back({.dataRow = dataRow,
                              .col = colIdx,
                              .oldValue = oldValue,
                              .newValue = {},
                              .oldRowSize = m_rows[dataRow].size()});
        }
    }
    if (deltas.empty()) {
        return;
    }

    ApplyCommand(std::make_unique<BatchCellsCommand>(std::move(deltas), m_rows.size(), m_rows.size(), m_columnCount,
                                                     m_columnCount));
}

void CsvEditor::SelectAll() {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        editorCtrl->SelectAll();
        return;
    }
    m_grid->SelectAll();
}

bool CsvEditor::CanUndo() const {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        return editorCtrl->CanUndo();
    }
    return m_undoIndex > 0;
}

bool CsvEditor::CanRedo() const {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        return editorCtrl->CanRedo();
    }
    return m_undoIndex < m_undoStack.size();
}

bool CsvEditor::CanCopy() const {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        return editorCtrl->CanCopy();
    }
    return !GetTargetViewCells().empty();
}

bool CsvEditor::CanCut() const {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        return editorCtrl->CanCut();
    }
    return !GetTargetViewCells().empty();
}

bool CsvEditor::CanPaste() const {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        return editorCtrl->CanPaste();
    }
    wxClipboardLocker clipboard;
    if (!clipboard) {
        return false;
    }
    return wxTheClipboard->IsSupported(wxDF_TEXT);
}

bool CsvEditor::CanDeleteRows() const {
    return !GetTargetViewRows().empty();
}

bool CsvEditor::CanDeleteColumns() const {
    return !GetTargetCols().empty();
}

wxString CsvEditor::GetSelectedText() const {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        return editorCtrl->GetStringSelection();
    }
    const int row = m_grid->GetGridCursorRow();
    const int col = m_grid->GetGridCursorCol();
    if (row >= 0 && col >= 0 && row < m_grid->GetNumberRows() && col < m_grid->GetNumberCols()) {
        return m_table->GetValue(row, col);
    }
    return {};
}

bool CsvEditor::FindText(const wxString& text, const TextSearchOptions& options) {
    CommitActiveCellEdit();
    const int viewRows = m_grid->GetNumberRows();
    const int cols = m_grid->GetNumberCols();
    if (text.IsEmpty() || viewRows <= 0 || cols <= 0) {
        return false;
    }

    const int totalCells = viewRows * cols;
    const int curRow = std::clamp(m_grid->GetGridCursorRow(), 0, viewRows - 1);
    const int curCol = std::clamp(m_grid->GetGridCursorCol(), 0, cols - 1);
    const int curLinear = curRow * cols + curCol;
    const int step = options.backwards ? -1 : 1;
    const TextSearchOptions cellMatchOptions{
        .backwards = false, .matchCase = options.matchCase, .wholeWord = options.wholeWord, .wrap = false};

    for (int offset = 1; offset <= totalCells; ++offset) {
        int nextLinear = curLinear + step * offset;
        if (nextLinear < 0 || nextLinear >= totalCells) {
            if (!options.wrap) {
                break;
            }
            nextLinear = ((nextLinear % totalCells) + totalCells) % totalCells;
        }
        const int r = nextLinear / cols;
        const int c = nextLinear % cols;
        const wxString cellValue = m_table->GetValue(r, c);
        if (FindTextMatch(cellValue, text, cellMatchOptions).has_value()) {
            m_grid->SetGridCursor(r, c);
            m_grid->SelectBlock(r, c, r, c);
            m_grid->MakeCellVisible(r, c);
            return true;
        }
    }

    return false;
}

bool CsvEditor::ReplaceText(const wxString& text, const wxString& replacement, const TextSearchOptions& options) {
    CommitActiveCellEdit();
    const int viewRows = m_grid->GetNumberRows();
    const int cols = m_grid->GetNumberCols();
    if (text.IsEmpty() || viewRows <= 0 || cols <= 0) {
        return false;
    }

    const int row = m_grid->GetGridCursorRow();
    const int col = m_grid->GetGridCursorCol();
    if (row >= 0 && col >= 0 && row < viewRows && col < cols) {
        const wxString currentValue = m_table->GetValue(row, col);
        const TextSearchOptions matchOptions{
            .backwards = false, .matchCase = options.matchCase, .wholeWord = options.wholeWord, .wrap = false};
        if (const auto match = FindTextMatch(currentValue, text, matchOptions)) {
            wxString updated = currentValue.Left(match->first) + replacement + currentValue.Mid(match->second);
            const std::size_t dataRow = ViewRowToDataRow(row);
            const std::size_t colIdx = static_cast<std::size_t>(col);
            const std::string oldUtf8 = GetCellUtf8(dataRow, colIdx);
            const std::string newUtf8 = ToUtf8(updated);
            if (oldUtf8 != newUtf8) {
                ApplyCommand(
                    std::make_unique<SetCellCommand>(dataRow, colIdx, oldUtf8, newUtf8, m_rows[dataRow].size()));
            }
            (void)FindText(text, options);
            return true;
        }
    }

    return FindText(text, options);
}

int CsvEditor::ReplaceAllText(const wxString& text, const wxString& replacement, const TextSearchOptions& options) {
    CommitActiveCellEdit();
    const int viewRows = m_grid->GetNumberRows();
    const int cols = m_grid->GetNumberCols();
    if (text.IsEmpty() || viewRows <= 0 || cols <= 0) {
        return 0;
    }

    const TextSearchOptions matchOptions{
        .backwards = false, .matchCase = options.matchCase, .wholeWord = options.wholeWord, .wrap = false};
    std::vector<BatchCellsCommand::CellDelta> deltas;
    int replacementCount = 0;

    for (int viewRow = 0; viewRow < viewRows; ++viewRow) {
        const std::size_t dataRow = ViewRowToDataRow(viewRow);
        for (int col = 0; col < cols; ++col) {
            const std::size_t colIdx = static_cast<std::size_t>(col);
            const wxString cellText = GetCellWxString(dataRow, colIdx);
            if (cellText.IsEmpty()) {
                continue;
            }
            wxString rebuilt;
            std::size_t pos = 0;
            bool cellChanged = false;
            while (const auto match = FindTextMatch(cellText, text, matchOptions, pos)) {
                rebuilt += cellText.Mid(pos, match->first - pos) + replacement;
                pos = match->second;
                ++replacementCount;
                cellChanged = true;
            }
            if (cellChanged) {
                rebuilt += cellText.Mid(pos);
                const std::string oldUtf8 = GetCellUtf8(dataRow, colIdx);
                const std::string newUtf8 = ToUtf8(rebuilt);
                if (oldUtf8 != newUtf8) {
                    deltas.push_back({.dataRow = dataRow,
                                      .col = colIdx,
                                      .oldValue = oldUtf8,
                                      .newValue = newUtf8,
                                      .oldRowSize = m_rows[dataRow].size()});
                }
            }
        }
    }

    if (!deltas.empty()) {
        ApplyCommand(std::make_unique<BatchCellsCommand>(std::move(deltas), m_rows.size(), m_rows.size(), m_columnCount,
                                                         m_columnCount));
    }

    return replacementCount;
}

void CsvEditor::SetTableFont(const wxFont& font) {
    if (!font.IsOk()) {
        return;
    }
    const wxGridUpdateLocker updates(m_grid);
    m_grid->SetDefaultCellFont(font);
    wxClientDC dc(m_grid);
    dc.SetFont(font);
    const int rowHeight = std::max(m_defaultRowHeight, dc.GetCharHeight() + FromDIP(8));
    m_grid->SetDefaultRowSize(rowHeight, true);
    AutoSizeColumns();
    m_grid->ForceRefresh();
}

wxFont CsvEditor::GetTableFont() const {
    return m_grid->GetDefaultCellFont();
}

void CsvEditor::FocusGrid() {
    m_grid->SetFocus();
}

std::size_t CsvEditor::GetRowCount() const noexcept {
    return m_rows.size();
}

std::size_t CsvEditor::GetColumnCount() const noexcept {
    return m_columnCount;
}

void CsvEditor::HandleDocumentWatcherChange() {
    if (!m_currentFile.IsOk()) {
        return;
    }
    if (!m_currentFile.FileExists()) {
        NotifyStatusChanged(Status::FileRemoved);
        return;
    }

    wxString onDisk;
    if (!ReadDocumentUtf8(m_currentFile, onDisk)) {
        printError("[Watcher] Could not read changed CSV file: {}", m_currentFile.GetFullPath());
        return;
    }

    if (onDisk == m_loadedText) {
        return;
    }

    if (HasUnsavedChanges()) {
        NotifyStatusChanged(Status::FileChangedWithUnsavedEdits);
        return;
    }

    std::size_t errorRecord = 0;
    if (!LoadCsvText(onDisk, LoadBehavior::KeepPosition, &errorRecord)) {
        NotifyError(ErrorCode::InvalidCsvSyntax, m_currentFile, errorRecord);
        return;
    }

    m_loadedText = onDisk;
    NotifyStatusChanged(Status::Reloading);
    NotifyDocumentChanged(ChangeReason::Reloaded);
}

wxTextCtrl* CsvEditor::GetActiveCellTextEditor() const {
    if (!m_grid->IsCellEditControlShown()) {
        return nullptr;
    }
    auto* editorCtrl = dynamic_cast<wxTextCtrl*>(wxWindow::FindFocus());
    if (editorCtrl != nullptr && IsWindowOrDescendant(m_grid, editorCtrl)) {
        return editorCtrl;
    }
    return nullptr;
}

void CsvEditor::CommitActiveCellEdit() {
    if (m_grid->IsCellEditControlShown()) {
        m_grid->SaveEditControlValue();
        m_grid->DisableCellEditControl();
    }
}

void CsvEditor::PushUndoCommand(std::unique_ptr<EditCommand> command) {
    if (m_savePointIndex.has_value() && m_undoIndex < *m_savePointIndex) {
        m_savePointIndex.reset();
    }
    m_undoStack.erase(m_undoStack.begin() + static_cast<std::ptrdiff_t>(m_undoIndex), m_undoStack.end());
    m_undoStack.push_back(std::move(command));
    ++m_undoIndex;
}

void CsvEditor::FinishUndoRedo(const EditCommand& command) {
    m_firstRowAsHeaderCheckBox->Enable(!m_rows.empty());
    UpdateSummaryLabel();
    UpdateActionButtons();
    if (m_grid->GetNumberRows() > 0 && m_grid->GetNumberCols() > 0) {
        const auto [prefRow, prefCol] = command.PreferredFocusCell(*this);
        const int targetRow = std::clamp(prefRow, 0, m_grid->GetNumberRows() - 1);
        const int targetCol = std::clamp(prefCol, 0, m_grid->GetNumberCols() - 1);
        m_grid->SetGridCursor(targetRow, targetCol);
        m_grid->MakeCellVisible(targetRow, targetCol);
    }
    NotifyDocumentChanged(ChangeReason::Edited);
}

void CsvEditor::ApplyCommand(std::unique_ptr<EditCommand> command) {
    const EditCommand* applied = command.get();
    {
        const wxGridUpdateLocker updates(m_grid);
        command->Apply(*this);
        PushUndoCommand(std::move(command));
        if (applied->TouchesHeaderRow()) {
            UpdateColumnLabels();
        }
        m_grid->ForceRefresh();
    }
    FinishUndoRedo(*applied);
}

void CsvEditor::RecordInteractiveCellEdit(int viewRow, int col, const wxString& value) {
    if (viewRow < 0 || col < 0) {
        return;
    }
    const std::size_t dataRow = ViewRowToDataRow(viewRow);
    const std::size_t colIdx = static_cast<std::size_t>(col);
    if (dataRow >= m_rows.size() || colIdx >= m_columnCount) {
        return;
    }

    const std::string oldValue = GetCellUtf8(dataRow, colIdx);
    const std::string newValue = ToUtf8(value);
    if (oldValue == newValue) {
        return;
    }

    auto cmd = std::make_unique<SetCellCommand>(dataRow, colIdx, oldValue, newValue, m_rows[dataRow].size());
    cmd->Apply(*this);
    PushUndoCommand(std::move(cmd));

    if (dataRow == 0) {
        UpdateColumnLabels();
    }
    UpdateSummaryLabel();
    UpdateActionButtons();
    NotifyDocumentChanged(ChangeReason::Edited);
}

void CsvEditor::ReplaceRowsWithCommand(std::vector<std::vector<std::string>> rows, std::size_t columnCount) {
    const bool wasEmptyCols = m_columnCount == 0;
    const bool canCoalesce = m_undoIndex > 0 && m_undoIndex == m_undoStack.size() &&
                             (!m_savePointIndex.has_value() || *m_savePointIndex != m_undoIndex);
    const ReplaceAllDataCommand* coalescedCmd =
        canCoalesce ? dynamic_cast<const ReplaceAllDataCommand*>(m_undoStack[m_undoIndex - 1].get()) : nullptr;

    {
        const wxGridUpdateLocker updates(m_grid);
        if (coalescedCmd != nullptr && coalescedCmd->IsCoalescable()) {
            const int oldViewRows = GetViewRowCount();
            const int oldCols = static_cast<int>(m_columnCount);
            m_rows = std::move(rows);
            m_columnCount = columnCount;
            SyncGridDimensions(oldViewRows, oldCols, GetViewRowCount(), static_cast<int>(m_columnCount));
            if (coalescedCmd->MatchesSnapshot(m_rows, m_columnCount)) {
                m_undoStack.pop_back();
                --m_undoIndex;
            }
        } else {
            auto cmd = std::make_unique<ReplaceAllDataCommand>(std::move(rows), columnCount, true);
            cmd->Apply(*this);
            PushUndoCommand(std::move(cmd));
        }
        if (wasEmptyCols && m_columnCount > 0) {
            AutoSizeColumns();
        }
        UpdateColumnLabels();
        m_grid->ForceRefresh();
    }

    m_firstRowAsHeaderCheckBox->Enable(!m_rows.empty());
    UpdateSummaryLabel();
    UpdateActionButtons();
    NotifyDocumentChanged(ChangeReason::ReplacedFromSource);
}

void CsvEditor::ResetTableModel(std::vector<std::vector<std::string>> rows, std::size_t columnCount,
                                LoadBehavior loadBehavior) {
    const int oldViewRows = m_grid->GetNumberRows();
    const int oldCols = m_grid->GetNumberCols();
    const int prevCursorRow = m_grid->GetGridCursorRow();
    const int prevCursorCol = m_grid->GetGridCursorCol();

    {
        const wxGridUpdateLocker updates(m_grid);
        m_rows = std::move(rows);
        m_columnCount = columnCount;
        m_firstRowAsHeaderCheckBox->Enable(!m_rows.empty());

        const int newViewRows = GetViewRowCount();
        const int newCols = static_cast<int>(m_columnCount);
        SyncGridDimensions(oldViewRows, oldCols, newViewRows, newCols);

        if (loadBehavior == LoadBehavior::ResetToTop) {
            m_grid->ClearSelection();
            AutoSizeColumns();
            const int sampleRows = std::min(newViewRows, kRowsToMeasure);
            for (int viewRow = 0; viewRow < sampleRows; ++viewRow) {
                const std::size_t dataRow = ViewRowToDataRow(viewRow);
                const bool multiline = std::ranges::any_of(
                    m_rows[dataRow], [](const std::string& cell) { return cell.find('\n') != std::string::npos; });
                if (multiline) {
                    m_grid->AutoSizeRow(viewRow, false);
                }
            }
            if (newViewRows > 0 && newCols > 0) {
                m_grid->SetGridCursor(0, 0);
                m_grid->MakeCellVisible(0, 0);
            }
        } else if (newViewRows > 0 && newCols > 0 && prevCursorRow >= 0 && prevCursorCol >= 0) {
            m_grid->SetGridCursor(std::min(prevCursorRow, newViewRows - 1), std::min(prevCursorCol, newCols - 1));
        }

        UpdateColumnLabels();
        m_grid->ForceRefresh();
    }

    UpdateSummaryLabel();
    UpdateActionButtons();
}

void CsvEditor::SyncGridDimensions(int oldViewRows, int oldCols, int newViewRows, int newCols) {
    if (newViewRows < oldViewRows) {
        m_grid->ProcessTableMessage(
            wxGridTableMessage(m_table, wxGRIDTABLE_NOTIFY_ROWS_DELETED, newViewRows, oldViewRows - newViewRows));
    } else if (newViewRows > oldViewRows) {
        m_grid->ProcessTableMessage(
            wxGridTableMessage(m_table, wxGRIDTABLE_NOTIFY_ROWS_APPENDED, newViewRows - oldViewRows));
    }

    if (newCols < oldCols) {
        m_grid->ProcessTableMessage(
            wxGridTableMessage(m_table, wxGRIDTABLE_NOTIFY_COLS_DELETED, newCols, oldCols - newCols));
    } else if (newCols > oldCols) {
        m_grid->ProcessTableMessage(wxGridTableMessage(m_table, wxGRIDTABLE_NOTIFY_COLS_APPENDED, newCols - oldCols));
    }
}

void CsvEditor::UpdateColumnLabels() {
    const int cols = m_grid->GetNumberCols();
    if (cols <= 0 || !HasHeaderRow()) {
        m_grid->SetColLabelSize(m_defaultColLabelHeight);
        return;
    }

    wxClientDC labelDC(m_grid);
    labelDC.SetFont(m_grid->GetLabelFont());
    const int maximumHeight = std::max(m_defaultColLabelHeight, FromDIP(kMaxLabelHeightDip));
    const int padding = FromDIP(4);
    int labelHeight = m_defaultColLabelHeight;

    for (int col = 0; col < cols; ++col) {
        const std::size_t colIdx = static_cast<std::size_t>(col);
        if (colIdx < m_rows[0].size() && !m_rows[0][colIdx].empty()) {
            const wxString label = GetCellWxString(0, colIdx);
            const int height = labelDC.GetMultiLineTextExtent(label).GetHeight() + padding;
            labelHeight = std::clamp(height, labelHeight, maximumHeight);
        }
    }
    m_grid->SetColLabelSize(labelHeight);
}

void CsvEditor::UpdateSummaryLabel() {
    const std::size_t dataRows = static_cast<std::size_t>(GetViewRowCount());
    const wxString rowUnit = dataRows == 1 ? _("row") : _("rows");
    const wxString colUnit = m_columnCount == 1 ? _("col") : _("cols");
    m_summaryLabel->SetLabel(wxString::Format(wxString::FromUTF8("%zu %s \xC3\x97 %zu %s \xC2\xB7 UTF-8"), dataRows,
                                              rowUnit.c_str(), m_columnCount, colUnit.c_str()));
    m_summaryLabel->GetContainingSizer()->Layout();
}

void CsvEditor::UpdateActionButtons() {
    if (IsBeingDeleted() || m_deleteRowButton == nullptr || m_deleteColButton == nullptr || m_grid == nullptr) {
        return;
    }
    m_deleteRowButton->Enable(CanDeleteRows());
    m_deleteColButton->Enable(CanDeleteColumns());
}

void CsvEditor::ClearUndoHistory() {
    m_undoStack.clear();
    m_undoIndex = 0;
    m_savePointIndex = 0;
}

void CsvEditor::NotifyDocumentChanged(ChangeReason reason, bool diskEntryChanged) const {
    if (m_callbacks.documentChanged) {
        m_callbacks.documentChanged(
            {.reason = reason, .diskEntryChanged = diskEntryChanged, .filePath = m_currentFile});
    }
}

void CsvEditor::NotifyStatusChanged(Status status) const {
    if (m_callbacks.statusChanged) {
        m_callbacks.statusChanged(status, m_currentFile);
    }
}

void CsvEditor::NotifyError(ErrorCode code, const wxFileName& filePath, std::size_t csvRecordNumber) const {
    if (m_callbacks.onError) {
        m_callbacks.onError({.code = code, .filePath = filePath, .csvRecordNumber = csvRecordNumber});
    }
}

void CsvEditor::RequestDocumentWatch() const {
    if (m_callbacks.documentWatchRequested) {
        m_callbacks.documentWatchRequested(m_currentFile);
    }
}

std::vector<int> CsvEditor::GetTargetViewRows() const {
    const int viewRows = m_grid->GetNumberRows();
    if (viewRows <= 0) {
        return {};
    }

    std::set<int> rows;
    const wxArrayInt selectedRows = m_grid->GetSelectedRows();
    for (const int row : selectedRows) {
        if (row >= 0 && row < viewRows) {
            rows.insert(row);
        }
    }

    const wxGridCellCoordsArray topLeft = m_grid->GetSelectionBlockTopLeft();
    const wxGridCellCoordsArray bottomRight = m_grid->GetSelectionBlockBottomRight();
    const std::size_t blockCount = std::min(topLeft.size(), bottomRight.size());
    for (std::size_t i = 0; i < blockCount; ++i) {
        for (int row = topLeft[i].GetRow(); row <= bottomRight[i].GetRow(); ++row) {
            if (row >= 0 && row < viewRows) {
                rows.insert(row);
            }
        }
    }

    const wxGridCellCoordsArray selectedCells = m_grid->GetSelectedCells();
    for (const wxGridCellCoords& cell : selectedCells) {
        if (cell.GetRow() >= 0 && cell.GetRow() < viewRows) {
            rows.insert(cell.GetRow());
        }
    }

    if (rows.empty()) {
        const int cursorRow = m_grid->GetGridCursorRow();
        if (cursorRow >= 0 && cursorRow < viewRows) {
            rows.insert(cursorRow);
        }
    }

    return std::vector<int>(rows.begin(), rows.end());
}

std::vector<int> CsvEditor::GetTargetCols() const {
    const int cols = m_grid->GetNumberCols();
    if (cols <= 0) {
        return {};
    }

    std::set<int> selected;
    const wxArrayInt selectedCols = m_grid->GetSelectedCols();
    for (const int col : selectedCols) {
        if (col >= 0 && col < cols) {
            selected.insert(col);
        }
    }

    const wxGridCellCoordsArray topLeft = m_grid->GetSelectionBlockTopLeft();
    const wxGridCellCoordsArray bottomRight = m_grid->GetSelectionBlockBottomRight();
    const std::size_t blockCount = std::min(topLeft.size(), bottomRight.size());
    for (std::size_t i = 0; i < blockCount; ++i) {
        for (int col = topLeft[i].GetCol(); col <= bottomRight[i].GetCol(); ++col) {
            if (col >= 0 && col < cols) {
                selected.insert(col);
            }
        }
    }

    const wxGridCellCoordsArray selectedCells = m_grid->GetSelectedCells();
    for (const wxGridCellCoords& cell : selectedCells) {
        if (cell.GetCol() >= 0 && cell.GetCol() < cols) {
            selected.insert(cell.GetCol());
        }
    }

    if (selected.empty()) {
        const int cursorCol = m_grid->GetGridCursorCol();
        if (cursorCol >= 0 && cursorCol < cols) {
            selected.insert(cursorCol);
        }
    }

    return std::vector<int>(selected.begin(), selected.end());
}

std::vector<std::pair<int, int>> CsvEditor::GetTargetViewCells() const {
    const int viewRows = m_grid->GetNumberRows();
    const int cols = m_grid->GetNumberCols();
    if (viewRows <= 0 || cols <= 0) {
        return {};
    }

    std::set<std::pair<int, int>> cellSet;
    const wxGridCellCoordsArray topLeft = m_grid->GetSelectionBlockTopLeft();
    const wxGridCellCoordsArray bottomRight = m_grid->GetSelectionBlockBottomRight();
    const std::size_t blockCount = std::min(topLeft.size(), bottomRight.size());
    for (std::size_t i = 0; i < blockCount; ++i) {
        const int r0 = std::max(0, topLeft[i].GetRow());
        const int r1 = std::min(viewRows - 1, bottomRight[i].GetRow());
        const int c0 = std::max(0, topLeft[i].GetCol());
        const int c1 = std::min(cols - 1, bottomRight[i].GetCol());
        for (int r = r0; r <= r1; ++r) {
            for (int c = c0; c <= c1; ++c) {
                cellSet.emplace(r, c);
            }
        }
    }

    for (const int row : m_grid->GetSelectedRows()) {
        if (row >= 0 && row < viewRows) {
            for (int c = 0; c < cols; ++c) {
                cellSet.emplace(row, c);
            }
        }
    }

    for (const int col : m_grid->GetSelectedCols()) {
        if (col >= 0 && col < cols) {
            for (int r = 0; r < viewRows; ++r) {
                cellSet.emplace(r, col);
            }
        }
    }

    for (const wxGridCellCoords& cell : m_grid->GetSelectedCells()) {
        if (cell.GetRow() >= 0 && cell.GetRow() < viewRows && cell.GetCol() >= 0 && cell.GetCol() < cols) {
            cellSet.emplace(cell.GetRow(), cell.GetCol());
        }
    }

    if (cellSet.empty()) {
        const int cursorRow = m_grid->GetGridCursorRow();
        const int cursorCol = m_grid->GetGridCursorCol();
        if (cursorRow >= 0 && cursorRow < viewRows && cursorCol >= 0 && cursorCol < cols) {
            cellSet.emplace(cursorRow, cursorCol);
        }
    }

    return std::vector<std::pair<int, int>>(cellSet.begin(), cellSet.end());
}

void CsvEditor::InsertRowsAt(std::size_t dataPos, std::size_t count) {
    if (count == 0) {
        return;
    }
    const std::size_t oldColCount = m_columnCount;
    const std::size_t newColCount = m_columnCount == 0 ? 1 : m_columnCount;
    if (m_rows.empty() && m_firstRowAsHeader) {
        SetFirstRowAsHeader(false);
    }
    ApplyCommand(std::make_unique<InsertRowsCommand>(dataPos, count, oldColCount, newColCount));
}

void CsvEditor::InsertColsAt(std::size_t colPos, std::size_t count) {
    if (count == 0) {
        return;
    }
    const std::size_t clampedColPos = std::min(colPos, m_columnCount);
    const std::size_t oldRowCount = m_rows.size();
    const std::size_t newRowCount = m_rows.empty() ? 1 : m_rows.size();
    std::vector<std::size_t> oldRowSizes(m_rows.size());
    std::ranges::transform(m_rows, oldRowSizes.begin(), [](const auto& row) { return row.size(); });
    if (m_rows.empty() && m_firstRowAsHeader) {
        SetFirstRowAsHeader(false);
    }
    ApplyCommand(
        std::make_unique<InsertColsCommand>(clampedColPos, count, oldRowCount, newRowCount, std::move(oldRowSizes)));
}

void CsvEditor::RenameHeaderColumn(int col) {
    if (!HasHeaderRow() || col < 0 || static_cast<std::size_t>(col) >= m_columnCount) {
        return;
    }
    const std::size_t colIdx = static_cast<std::size_t>(col);
    const wxString currentHeader = GetCellWxString(0, colIdx);
    wxTextEntryDialog dialog(this, wxString::Format(_("Header name for column %d:"), col + 1),
                             _("Rename Column Header"), currentHeader);
    if (dialog.ShowModal() != wxID_OK) {
        return;
    }

    const std::string oldValue = GetCellUtf8(0, colIdx);
    const std::string newValue = ToUtf8(dialog.GetValue());
    if (oldValue == newValue) {
        return;
    }
    ApplyCommand(std::make_unique<SetCellCommand>(0, colIdx, oldValue, newValue, m_rows[0].size()));
}

void CsvEditor::HandleFirstRowAsHeaderCheckBox(wxCommandEvent& event) {
    SetFirstRowAsHeader(event.IsChecked());
    FocusGrid();
}

void CsvEditor::HandleAddRowClick(wxCommandEvent&) {
    AppendRow();
    FocusGrid();
}

void CsvEditor::HandleDeleteRowClick(wxCommandEvent&) {
    DeleteSelectedRows();
    FocusGrid();
}

void CsvEditor::HandleAddColClick(wxCommandEvent&) {
    AppendColumn();
    FocusGrid();
}

void CsvEditor::HandleDeleteColClick(wxCommandEvent&) {
    DeleteSelectedColumns();
    FocusGrid();
}

void CsvEditor::HandleGridKeyDown(wxKeyEvent& event) {
    if (m_grid->IsCellEditControlShown()) {
        event.Skip();
        return;
    }

    const int keyCode = event.GetKeyCode();
    if ((keyCode == WXK_DELETE || keyCode == WXK_BACK) && !event.HasAnyModifiers()) {
        ClearSelection();
        return;
    }

    event.Skip();
}

void CsvEditor::AppendRowContextMenuItems(wxMenu& menu) {
    wxMenuItem* insertAboveItem = menu.Append(wxID_ANY, _("Insert Row Above"));
    wxMenuItem* insertBelowItem = menu.Append(wxID_ANY, _("Insert Row Below"));
    wxMenuItem* deleteItem = menu.Append(wxID_ANY, _("Delete Selected Row(s)"));
    deleteItem->Enable(CanDeleteRows());

    const auto HandleMenuInsertRowAbove = [this](wxCommandEvent&) { InsertRowBefore(); };
    const auto HandleMenuInsertRowBelow = [this](wxCommandEvent&) { InsertRowAfter(); };
    const auto HandleMenuDeleteRows = [this](wxCommandEvent&) { DeleteSelectedRows(); };

    menu.Bind(wxEVT_MENU, HandleMenuInsertRowAbove, insertAboveItem->GetId());
    menu.Bind(wxEVT_MENU, HandleMenuInsertRowBelow, insertBelowItem->GetId());
    menu.Bind(wxEVT_MENU, HandleMenuDeleteRows, deleteItem->GetId());
}

void CsvEditor::AppendColumnContextMenuItems(wxMenu& menu) {
    wxMenuItem* insertLeftItem = menu.Append(wxID_ANY, _("Insert Column Left"));
    wxMenuItem* insertRightItem = menu.Append(wxID_ANY, _("Insert Column Right"));
    wxMenuItem* deleteItem = menu.Append(wxID_ANY, _("Delete Selected Column(s)"));
    deleteItem->Enable(CanDeleteColumns());

    const auto HandleMenuInsertColLeft = [this](wxCommandEvent&) { InsertColumnBefore(); };
    const auto HandleMenuInsertColRight = [this](wxCommandEvent&) { InsertColumnAfter(); };
    const auto HandleMenuDeleteCols = [this](wxCommandEvent&) { DeleteSelectedColumns(); };

    menu.Bind(wxEVT_MENU, HandleMenuInsertColLeft, insertLeftItem->GetId());
    menu.Bind(wxEVT_MENU, HandleMenuInsertColRight, insertRightItem->GetId());
    menu.Bind(wxEVT_MENU, HandleMenuDeleteCols, deleteItem->GetId());
}

void CsvEditor::HandleGridCellRightClick(wxGridEvent& event) {
    CommitActiveCellEdit();
    const int row = event.GetRow();
    const int col = event.GetCol();
    if (row >= 0 && col >= 0 && row < m_grid->GetNumberRows() && col < m_grid->GetNumberCols()) {
        if (!m_grid->IsInSelection(row, col)) {
            m_grid->SetGridCursor(row, col);
            m_grid->SelectBlock(row, col, row, col);
        }
    }

    wxMenu menu;
    wxMenuItem* cutItem = menu.Append(wxID_CUT, wxGetStockLabel(wxID_CUT));
    wxMenuItem* copyItem = menu.Append(wxID_COPY, wxGetStockLabel(wxID_COPY));
    wxMenuItem* pasteItem = menu.Append(wxID_PASTE, wxGetStockLabel(wxID_PASTE));
    wxMenuItem* clearItem = menu.Append(wxID_ANY, _("Clear"));
    menu.AppendSeparator();
    AppendRowContextMenuItems(menu);
    menu.AppendSeparator();
    AppendColumnContextMenuItems(menu);
    menu.AppendSeparator();
    wxMenuItem* autoSizeColsItem = menu.Append(wxID_ANY, _("Auto-Size Columns"));

    cutItem->Enable(CanCut());
    copyItem->Enable(CanCopy());
    pasteItem->Enable(CanPaste());
    clearItem->Enable(CanCut());

    const auto HandleMenuCut = [this](wxCommandEvent&) { Cut(); };
    const auto HandleMenuCopy = [this](wxCommandEvent&) { Copy(); };
    const auto HandleMenuPaste = [this](wxCommandEvent&) { Paste(); };
    const auto HandleMenuClear = [this](wxCommandEvent&) { ClearSelection(); };
    const auto HandleMenuAutoSizeCols = [this](wxCommandEvent&) { AutoSizeColumns(); };

    menu.Bind(wxEVT_MENU, HandleMenuCut, cutItem->GetId());
    menu.Bind(wxEVT_MENU, HandleMenuCopy, copyItem->GetId());
    menu.Bind(wxEVT_MENU, HandleMenuPaste, pasteItem->GetId());
    menu.Bind(wxEVT_MENU, HandleMenuClear, clearItem->GetId());
    menu.Bind(wxEVT_MENU, HandleMenuAutoSizeCols, autoSizeColsItem->GetId());

    m_grid->PopupMenu(&menu);
}

void CsvEditor::HandleGridLabelRightClick(wxGridEvent& event) {
    CommitActiveCellEdit();
    const int row = event.GetRow();
    const int col = event.GetCol();

    if (row >= 0 && row < m_grid->GetNumberRows()) {
        if (!m_grid->IsInSelection(row, 0)) {
            m_grid->SelectRow(row, false);
            if (m_grid->GetNumberCols() > 0) {
                m_grid->SetGridCursor(row, std::max(0, m_grid->GetGridCursorCol()));
            }
        }
        wxMenu menu;
        AppendRowContextMenuItems(menu);
        m_grid->PopupMenu(&menu);
        return;
    }

    if (col >= 0 && col < m_grid->GetNumberCols()) {
        if (m_grid->GetNumberRows() > 0 && !m_grid->IsInSelection(0, col)) {
            m_grid->SelectCol(col, false);
            m_grid->SetGridCursor(std::max(0, m_grid->GetGridCursorRow()), col);
        }
        wxMenu menu;
        wxMenuItem* renameItem = menu.Append(wxID_ANY, _("Rename Column Header..."));
        renameItem->Enable(HasHeaderRow());
        menu.AppendSeparator();
        AppendColumnContextMenuItems(menu);
        menu.AppendSeparator();
        wxMenuItem* autoSizeItem = menu.Append(wxID_ANY, _("Auto-Size Columns"));

        const auto HandleMenuRenameCol = [this, col](wxCommandEvent&) { RenameHeaderColumn(col); };
        const auto HandleMenuAutoSizeCols = [this](wxCommandEvent&) { AutoSizeColumns(); };

        menu.Bind(wxEVT_MENU, HandleMenuRenameCol, renameItem->GetId());
        menu.Bind(wxEVT_MENU, HandleMenuAutoSizeCols, autoSizeItem->GetId());
        m_grid->PopupMenu(&menu);
    }
}

void CsvEditor::HandleGridLabelLeftDoubleClick(wxGridEvent& event) {
    const int col = event.GetCol();
    if (col >= 0 && HasHeaderRow()) {
        RenameHeaderColumn(col);
        return;
    }
    event.Skip();
}

void CsvEditor::HandleGridSelectCell(wxGridEvent& event) {
    event.Skip();
    CallAfter(&CsvEditor::UpdateActionButtons);
}

void CsvEditor::HandleGridRangeSelected(wxGridRangeSelectEvent& event) {
    event.Skip();
    CallAfter(&CsvEditor::UpdateActionButtons);
}

void CsvEditor::HandleGridCellChanged(wxGridEvent& event) {
    const int viewRow = event.GetRow();
    if (viewRow >= 0 && viewRow < m_grid->GetNumberRows()) {
        const std::size_t dataRow = ViewRowToDataRow(viewRow);
        if (dataRow < m_rows.size() &&
            std::ranges::any_of(
                m_rows[dataRow], [](const std::string& cell) { return cell.find('\n') != std::string::npos; })) {
            m_grid->AutoSizeRow(viewRow, false);
        }
    }
    event.Skip();
}
