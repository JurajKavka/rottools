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
#include <wx/textbuf.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>

#include <algorithm>
#include <limits>
#include <numeric>
#include <set>
#include <utility>

#include "CsvCellEditorDialog.h"
#include "CsvEditCommand.h"
#include "CsvGridTable.h"
#include "KeyboardBindings.h"

namespace {
constexpr int kRowsToMeasure = 200;
constexpr int kMinColumnWidthDip = 96;
constexpr int kMaxContentWidthDip = 320;
constexpr int kCellPaddingDip = 24;
constexpr int kCellOverflowPaddingDip = 8;
constexpr int kMaxLabelHeightDip = 96;
constexpr int kMaxRowHeightDip = 120;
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

/// Sends a grid table notification using an lvalue message (required by wxWidgets 3.2).
void SendGridTableMessage(wxGrid* grid, wxGridTableBase* table, int id, int extraInt1 = -1, int extraInt2 = -1) {
    wxGridTableMessage message(table, id, extraInt1, extraInt2);
    grid->ProcessTableMessage(message);
}

class ScopedFlag final {
   public:
    explicit ScopedFlag(bool& target) noexcept : m_flag(target) {
        m_flag = true;
    }

    ~ScopedFlag() {
        m_flag = false;
    }

    ScopedFlag(const ScopedFlag&) = delete;
    ScopedFlag& operator=(const ScopedFlag&) = delete;

   private:
    bool& m_flag;
};

class WxCsvGridObserver final : public CsvTableObserver {
   public:
    WxCsvGridObserver(wxGrid* grid, wxGridTableBase* table, bool firstRowAsHeader)
        : m_grid(grid), m_table(table), m_firstRowAsHeader(firstRowAsHeader) {}

    void NotifyTableReset(std::size_t oldDataRows, std::size_t oldCols, std::size_t newDataRows,
                          std::size_t newCols) override {
        SyncViewDimensions(GetCsvViewRowCount(oldDataRows, m_firstRowAsHeader), static_cast<int>(oldCols),
                           GetCsvViewRowCount(newDataRows, m_firstRowAsHeader), static_cast<int>(newCols));
    }

    void NotifyRowsInserted(std::size_t oldDataRows, std::size_t oldCols, std::size_t dataPos, std::size_t count,
                            std::size_t newDataRows, std::size_t newCols) override {
        (void)count;
        const int oldViewRows = GetCsvViewRowCount(oldDataRows, m_firstRowAsHeader);
        const int newViewRows = GetCsvViewRowCount(newDataRows, m_firstRowAsHeader);
        if (oldCols != newCols) {
            SyncViewDimensions(oldViewRows, static_cast<int>(oldCols), newViewRows, static_cast<int>(newCols));
            return;
        }
        if (newViewRows > oldViewRows) {
            const int viewPos =
                m_firstRowAsHeader ? (dataPos == 0 ? 0 : static_cast<int>(dataPos - 1)) : static_cast<int>(dataPos);
            SendGridTableMessage(m_grid, m_table, wxGRIDTABLE_NOTIFY_ROWS_INSERTED, viewPos, newViewRows - oldViewRows);
        }
    }

    void NotifyRowsErased(std::size_t oldDataRows, std::size_t oldCols, std::size_t dataPos, std::size_t count,
                          std::size_t newDataRows, std::size_t newCols) override {
        (void)count;
        const int oldViewRows = GetCsvViewRowCount(oldDataRows, m_firstRowAsHeader);
        const int newViewRows = GetCsvViewRowCount(newDataRows, m_firstRowAsHeader);
        if (oldCols != newCols) {
            SyncViewDimensions(oldViewRows, static_cast<int>(oldCols), newViewRows, static_cast<int>(newCols));
            return;
        }
        if (newViewRows < oldViewRows) {
            const int viewPos =
                m_firstRowAsHeader ? (dataPos == 0 ? 0 : static_cast<int>(dataPos - 1)) : static_cast<int>(dataPos);
            SendGridTableMessage(m_grid, m_table, wxGRIDTABLE_NOTIFY_ROWS_DELETED, viewPos, oldViewRows - newViewRows);
        }
    }

    void NotifyColumnsInserted(std::size_t oldDataRows, std::size_t oldCols, std::size_t colPos, std::size_t count,
                               std::size_t newDataRows, std::size_t newCols) override {
        const int oldViewRows = GetCsvViewRowCount(oldDataRows, m_firstRowAsHeader);
        const int newViewRows = GetCsvViewRowCount(newDataRows, m_firstRowAsHeader);
        if (oldViewRows != newViewRows) {
            SyncViewDimensions(oldViewRows, static_cast<int>(oldCols), newViewRows, static_cast<int>(newCols));
            return;
        }
        if (count > 0) {
            SendGridTableMessage(m_grid, m_table, wxGRIDTABLE_NOTIFY_COLS_INSERTED, static_cast<int>(colPos),
                                 static_cast<int>(count));
        }
    }

    void NotifyColumnsErased(std::size_t oldDataRows, std::size_t oldCols, std::size_t colPos, std::size_t count,
                             std::size_t newDataRows, std::size_t newCols) override {
        const int oldViewRows = GetCsvViewRowCount(oldDataRows, m_firstRowAsHeader);
        const int newViewRows = GetCsvViewRowCount(newDataRows, m_firstRowAsHeader);
        if (oldViewRows != newViewRows) {
            SyncViewDimensions(oldViewRows, static_cast<int>(oldCols), newViewRows, static_cast<int>(newCols));
            return;
        }
        if (count > 0) {
            SendGridTableMessage(m_grid, m_table, wxGRIDTABLE_NOTIFY_COLS_DELETED, static_cast<int>(colPos),
                                 static_cast<int>(count));
        }
    }

   private:
    void SyncViewDimensions(int oldViewRows, int oldCols, int newViewRows, int newCols) const {
        if (newViewRows < oldViewRows) {
            SendGridTableMessage(m_grid, m_table, wxGRIDTABLE_NOTIFY_ROWS_DELETED, newViewRows,
                                 oldViewRows - newViewRows);
        } else if (newViewRows > oldViewRows) {
            SendGridTableMessage(m_grid, m_table, wxGRIDTABLE_NOTIFY_ROWS_APPENDED, newViewRows - oldViewRows);
        }

        if (newCols < oldCols) {
            SendGridTableMessage(m_grid, m_table, wxGRIDTABLE_NOTIFY_COLS_DELETED, newCols, oldCols - newCols);
        } else if (newCols > oldCols) {
            SendGridTableMessage(m_grid, m_table, wxGRIDTABLE_NOTIFY_COLS_APPENDED, newCols - oldCols);
        }
    }

    wxGrid* m_grid = nullptr;
    wxGridTableBase* m_table = nullptr;
    bool m_firstRowAsHeader = true;
};
}  // namespace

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
    m_table =
        new CsvGridTable(m_model, m_firstRowAsHeader, std::bind_front(&CsvEditor::HandleGridTableCellEdited, this));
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

    m_keyboardBindings = std::make_unique<KeyboardBindings>(*m_grid);
    m_clearSelectionCommandId = m_keyboardBindings->RegisterEvent(KeyboardOperation::ClearSelection);
    m_editCellCommandId = m_keyboardBindings->RegisterEvent(KeyboardOperation::EditCell);

    m_grid->Bind(wxEVT_MENU, &CsvEditor::HandleClearSelectionCommand, this, m_clearSelectionCommandId);
    m_grid->Bind(wxEVT_MENU, &CsvEditor::HandleEditCellCommand, this, m_editCellCommandId);
    m_grid->Bind(wxEVT_GRID_CELL_LEFT_DCLICK, &CsvEditor::HandleGridCellLeftDoubleClick, this);
    m_grid->Bind(wxEVT_GRID_CELL_RIGHT_CLICK, &CsvEditor::HandleGridCellRightClick, this);
    m_grid->Bind(wxEVT_GRID_LABEL_RIGHT_CLICK, &CsvEditor::HandleGridLabelRightClick, this);
    m_grid->Bind(wxEVT_GRID_LABEL_LEFT_DCLICK, &CsvEditor::HandleGridLabelLeftDoubleClick, this);
    m_grid->Bind(wxEVT_GRID_SELECT_CELL, &CsvEditor::HandleGridSelectCell, this);
    m_grid->Bind(wxEVT_GRID_RANGE_SELECTED, &CsvEditor::HandleGridRangeSelected, this);
    m_grid->Bind(wxEVT_GRID_CELL_CHANGED, &CsvEditor::HandleGridCellChanged, this);
    m_grid->Bind(wxEVT_GRID_EDITOR_SHOWN, &CsvEditor::HandleGridEditorShown, this);
    m_grid->Bind(wxEVT_GRID_EDITOR_HIDDEN, &CsvEditor::HandleGridEditorHidden, this);

    UpdateSummaryLabel();
    UpdateActionButtons();
    Layout();
}

CsvEditor::~CsvEditor() {
    if (m_grid != nullptr) {
        if (m_grid->IsCellEditControlShown()) {
            m_grid->DisableCellEditControl();
        }
        m_grid->Unbind(wxEVT_MENU, &CsvEditor::HandleClearSelectionCommand, this, m_clearSelectionCommandId);
        m_grid->Unbind(wxEVT_MENU, &CsvEditor::HandleEditCellCommand, this, m_editCellCommandId);
        m_grid->Unbind(wxEVT_GRID_CELL_LEFT_DCLICK, &CsvEditor::HandleGridCellLeftDoubleClick, this);
        m_grid->Unbind(wxEVT_GRID_CELL_RIGHT_CLICK, &CsvEditor::HandleGridCellRightClick, this);
        m_grid->Unbind(wxEVT_GRID_LABEL_RIGHT_CLICK, &CsvEditor::HandleGridLabelRightClick, this);
        m_grid->Unbind(wxEVT_GRID_LABEL_LEFT_DCLICK, &CsvEditor::HandleGridLabelLeftDoubleClick, this);
        m_grid->Unbind(wxEVT_GRID_SELECT_CELL, &CsvEditor::HandleGridSelectCell, this);
        m_grid->Unbind(wxEVT_GRID_RANGE_SELECTED, &CsvEditor::HandleGridRangeSelected, this);
        m_grid->Unbind(wxEVT_GRID_CELL_CHANGED, &CsvEditor::HandleGridCellChanged, this);
        m_grid->Unbind(wxEVT_GRID_EDITOR_SHOWN, &CsvEditor::HandleGridEditorShown, this);
        m_grid->Unbind(wxEVT_GRID_EDITOR_HIDDEN, &CsvEditor::HandleGridEditorHidden, this);
    }
    m_keyboardBindings.reset();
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
    return HasCsvViewHeaderRow(m_model.RowCount(), m_firstRowAsHeader);
}

int CsvEditor::GetViewRowCount() const noexcept {
    return GetCsvViewRowCount(m_model.RowCount(), m_firstRowAsHeader);
}

bool CsvEditor::IsValidViewCell(int viewRow, int col) const {
    return viewRow >= 0 && col >= 0 && viewRow < m_grid->GetNumberRows() && col < m_grid->GetNumberCols();
}

std::size_t CsvEditor::ViewRowToDataRow(int viewRow) const noexcept {
    return CsvViewRowToDataRow(viewRow, m_model.RowCount(), m_firstRowAsHeader);
}

std::optional<int> CsvEditor::DataRowToViewRow(std::size_t dataRow) const noexcept {
    return CsvDataRowToViewRow(dataRow, m_model.RowCount(), m_firstRowAsHeader);
}

wxString CsvEditor::GetCellWxString(std::size_t dataRow, std::size_t col) const {
    const std::string field = m_model.GetCellUtf8(dataRow, col);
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
    ApplyFirstRowAsHeaderState(true);

    std::vector<std::vector<std::string>> initialRows(kDefaultNewDocumentRows,
                                                      std::vector<std::string>(kDefaultNewDocumentCols));
    ResetTableModel(std::move(initialRows), kDefaultNewDocumentCols, LoadBehavior::ResetToTop);
    m_undoManager.Clear();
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
    if (!LoadCsvTextInternal(text, LoadBehavior::ResetToTop, true, &errorRecord)) {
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
    return LoadCsvTextInternal(text, loadBehavior, false, errorRecordNumber);
}

bool CsvEditor::LoadCsvTextInternal(const wxString& text, LoadBehavior loadBehavior, bool resetHeaderToDefault,
                                    std::size_t* errorRecordNumber) {
    CommitActiveCellEdit();
    const std::string utf8 = ToUtf8(text);

    CsvResult parsed;
    if (!ParseUtf8Csv(utf8, parsed, errorRecordNumber)) {
        return false;
    }

    if (resetHeaderToDefault) {
        ApplyFirstRowAsHeaderState(true);
    }
    m_lineEnding = DetectCsvLineEnding(utf8);
    ResetTableModel(std::move(parsed.rows), parsed.columnCount, loadBehavior);
    m_undoManager.Clear();
    return true;
}

void CsvEditor::ApplyFirstRowAsHeaderState(bool enabled) {
    m_firstRowAsHeader = enabled;
    m_firstRowAsHeaderCheckBox->SetValue(enabled);
    if (m_callbacks.firstRowAsHeaderChanged) {
        m_callbacks.firstRowAsHeaderChanged(enabled);
    }
}

bool CsvEditor::ReplaceCsvFromSource(const wxString& text, std::size_t* errorRecordNumber) {
    CommitActiveCellEdit();
    const std::string utf8 = ToUtf8(text);

    CsvResult parsed;
    if (!ParseUtf8Csv(utf8, parsed, errorRecordNumber)) {
        return false;
    }

    m_lineEnding = DetectCsvLineEnding(utf8);
    if (parsed.rows == m_model.Rows() && parsed.columnCount == m_model.ColumnCount()) {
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
    ApplyFirstRowAsHeaderState(true);
    ResetTableModel({}, 0, LoadBehavior::ResetToTop);
    m_undoManager.Clear();
    RequestDocumentWatch();
}

wxString CsvEditor::GetCsvText() const {
    const std::string serialized = SerializeCsv(m_model.Rows(), {.delimiter = m_delimiter, .lineEnding = m_lineEnding});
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
    return m_undoManager.HasUnsavedChanges();
}

void CsvEditor::MarkSaved() {
    m_undoManager.MarkSaved();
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
            SendGridTableMessage(m_grid, m_table, wxGRIDTABLE_NOTIFY_ROWS_DELETED, 0, 1);
        } else {
            SendGridTableMessage(m_grid, m_table, wxGRIDTABLE_NOTIFY_ROWS_INSERTED, 0, 1);
            UpdateRowHeight(0);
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
    if (m_model.IsEmpty()) {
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

    const std::size_t dataPos = viewRowCount == 0 ? m_model.RowCount() : ViewRowToDataRow(targetViewRow);
    InsertRowsAt(dataPos, 1);
}

void CsvEditor::InsertRowAfter() {
    CommitActiveCellEdit();
    if (m_model.IsEmpty()) {
        InsertRowsAt(0, 1);
        return;
    }

    const int viewRowCount = GetViewRowCount();
    if (viewRowCount == 0) {
        InsertRowsAt(m_model.RowCount(), 1);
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
    InsertRowsAt(m_model.RowCount(), 1);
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
        if (dataRow < m_model.RowCount()) {
            deletedRows.emplace_back(dataRow, m_model.Row(dataRow));
        }
    }
    if (deletedRows.empty()) {
        return;
    }

    ApplyCommand(std::make_unique<CsvDeleteRowsCommand>(std::move(deletedRows)));
}

void CsvEditor::InsertColumnBefore() {
    CommitActiveCellEdit();
    const std::size_t columnCount = m_model.ColumnCount();
    if (columnCount == 0) {
        InsertColsAt(0, 1);
        return;
    }

    int targetCol = 0;
    const std::vector<int> selectedCols = GetTargetCols();
    if (!selectedCols.empty()) {
        targetCol = selectedCols.front();
    } else if (m_grid->GetGridCursorCol() >= 0 && m_grid->GetGridCursorCol() < static_cast<int>(columnCount)) {
        targetCol = m_grid->GetGridCursorCol();
    }

    InsertColsAt(static_cast<std::size_t>(targetCol), 1);
}

void CsvEditor::InsertColumnAfter() {
    CommitActiveCellEdit();
    const std::size_t columnCount = m_model.ColumnCount();
    if (columnCount == 0) {
        InsertColsAt(0, 1);
        return;
    }

    int targetCol = static_cast<int>(columnCount) - 1;
    const std::vector<int> selectedCols = GetTargetCols();
    if (!selectedCols.empty()) {
        targetCol = selectedCols.back();
    } else if (m_grid->GetGridCursorCol() >= 0 && m_grid->GetGridCursorCol() < static_cast<int>(columnCount)) {
        targetCol = m_grid->GetGridCursorCol();
    }

    InsertColsAt(static_cast<std::size_t>(targetCol) + 1, 1);
}

void CsvEditor::AppendColumn() {
    CommitActiveCellEdit();
    InsertColsAt(m_model.ColumnCount(), 1);
}

void CsvEditor::DeleteSelectedColumns() {
    CommitActiveCellEdit();
    DeleteColumns(GetTargetCols());
}

void CsvEditor::DeleteColumns(const std::vector<int>& cols) {
    if (cols.empty()) {
        return;
    }

    const std::size_t columnCount = m_model.ColumnCount();
    std::vector<std::size_t> colIndices;
    colIndices.reserve(cols.size());
    for (const int col : cols) {
        if (col >= 0 && static_cast<std::size_t>(col) < columnCount) {
            colIndices.push_back(static_cast<std::size_t>(col));
        }
    }
    if (colIndices.empty()) {
        return;
    }

    const std::size_t rowCount = m_model.RowCount();
    std::vector<std::vector<std::optional<std::string>>> savedValues(rowCount);
    for (std::size_t rowIdx = 0; rowIdx < rowCount; ++rowIdx) {
        savedValues[rowIdx].resize(colIndices.size());
        const auto& row = m_model.Row(rowIdx);
        for (std::size_t colSlot = 0; colSlot < colIndices.size(); ++colSlot) {
            const std::size_t col = colIndices[colSlot];
            if (col < row.size()) {
                savedValues[rowIdx][colSlot] = row[col];
            }
        }
    }

    ApplyCommand(std::make_unique<CsvDeleteColsCommand>(std::move(colIndices), std::move(savedValues), rowCount));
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

    std::optional<CsvCommandOutcome> outcome;
    {
        const wxGridUpdateLocker updates(m_grid);
        WxCsvGridObserver observer(m_grid, m_table, m_firstRowAsHeader);
        outcome = m_undoManager.Undo(m_model, observer);
        if (outcome.has_value()) {
            if (outcome->affectsFirstRowOrColumns) {
                UpdateColumnLabels();
            }
            if (const std::optional<int> affectedRow = DataRowToViewRow(outcome->preferredFocusCell.dataRow)) {
                UpdateRowHeight(*affectedRow);
            }
        }
        m_grid->ForceRefresh();
    }
    if (outcome.has_value()) {
        FinishUndoRedo(*outcome);
    }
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

    std::optional<CsvCommandOutcome> outcome;
    {
        const wxGridUpdateLocker updates(m_grid);
        WxCsvGridObserver observer(m_grid, m_table, m_firstRowAsHeader);
        outcome = m_undoManager.Redo(m_model, observer);
        if (outcome.has_value()) {
            if (outcome->affectsFirstRowOrColumns) {
                UpdateColumnLabels();
            }
            if (const std::optional<int> affectedRow = DataRowToViewRow(outcome->preferredFocusCell.dataRow)) {
                UpdateRowHeight(*affectedRow);
            }
        }
        m_grid->ForceRefresh();
    }
    if (outcome.has_value()) {
        FinishUndoRedo(*outcome);
    }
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
            line.push_back(m_model.GetCellUtf8(dataRow, static_cast<std::size_t>(col)));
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
        std::vector<CsvCellDelta> deltas;
        deltas.reserve(selectedCells.size());
        for (const auto& [viewRow, col] : selectedCells) {
            const std::size_t dataRow = ViewRowToDataRow(viewRow);
            const std::size_t colIdx = static_cast<std::size_t>(col);
            const std::string oldVal = m_model.GetCellUtf8(dataRow, colIdx);
            if (oldVal != pasted[0][0]) {
                deltas.push_back({.dataRow = dataRow,
                                  .col = colIdx,
                                  .oldValue = oldVal,
                                  .newValue = pasted[0][0],
                                  .oldRowSize = m_model.RowSize(dataRow)});
            }
        }
        if (!deltas.empty()) {
            const std::size_t rowCount = m_model.RowCount();
            const std::size_t columnCount = m_model.ColumnCount();
            ApplyCommand(std::make_unique<CsvBatchCellsCommand>(std::move(deltas), rowCount, rowCount, columnCount,
                                                                columnCount));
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

    const std::size_t rowCount = m_model.RowCount();
    const std::size_t columnCount = m_model.ColumnCount();
    const std::size_t startDataRow = m_model.IsEmpty() ? 0 : ViewRowToDataRow(startViewRow);
    const std::size_t startColIdx = static_cast<std::size_t>(std::max(0, startCol));
    const std::size_t newRowCount = std::max(rowCount, startDataRow + values.size());
    const std::size_t newColCount = std::max(columnCount, startColIdx + maxPasteCols);

    std::vector<CsvCellDelta> deltas;
    for (std::size_t rowOffset = 0; rowOffset < values.size(); ++rowOffset) {
        const std::size_t dataRow = startDataRow + rowOffset;
        const std::size_t oldRowSize = m_model.RowSize(dataRow);
        for (std::size_t colOffset = 0; colOffset < values[rowOffset].size(); ++colOffset) {
            const std::size_t colIdx = startColIdx + colOffset;
            const std::string oldValue = dataRow < rowCount ? m_model.GetCellUtf8(dataRow, colIdx) : std::string{};
            const std::string& newValue = values[rowOffset][colOffset];
            const bool expandsTable = colIdx >= columnCount || (newRowCount > rowCount && dataRow >= rowCount);
            if (oldValue != newValue || (expandsTable && colIdx >= oldRowSize)) {
                deltas.push_back({.dataRow = dataRow,
                                  .col = colIdx,
                                  .oldValue = oldValue,
                                  .newValue = newValue,
                                  .oldRowSize = oldRowSize});
            }
        }
    }

    if (deltas.empty() && newRowCount == rowCount && newColCount == columnCount) {
        return;
    }

    ApplyCommand(
        std::make_unique<CsvBatchCellsCommand>(std::move(deltas), rowCount, newRowCount, columnCount, newColCount));
}

void CsvEditor::ClearSelection() {
    CommitActiveCellEdit();
    const std::vector<std::pair<int, int>> cells = GetTargetViewCells();
    if (cells.empty()) {
        return;
    }

    const std::size_t rowCount = m_model.RowCount();
    const std::size_t columnCount = m_model.ColumnCount();
    std::vector<CsvCellDelta> deltas;
    for (const auto& [viewRow, col] : cells) {
        const std::size_t dataRow = ViewRowToDataRow(viewRow);
        const std::size_t colIdx = static_cast<std::size_t>(col);
        if (dataRow >= rowCount) {
            continue;
        }
        const std::string oldValue = m_model.GetCellUtf8(dataRow, colIdx);
        if (!oldValue.empty()) {
            deltas.push_back({.dataRow = dataRow,
                              .col = colIdx,
                              .oldValue = oldValue,
                              .newValue = {},
                              .oldRowSize = m_model.RowSize(dataRow)});
        }
    }
    if (deltas.empty()) {
        return;
    }

    ApplyCommand(
        std::make_unique<CsvBatchCellsCommand>(std::move(deltas), rowCount, rowCount, columnCount, columnCount));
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
    return m_undoManager.CanUndo();
}

bool CsvEditor::CanRedo() const {
    if (wxTextCtrl* editorCtrl = GetActiveCellTextEditor()) {
        return editorCtrl->CanRedo();
    }
    return m_undoManager.CanRedo();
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
    if (IsValidViewCell(row, col)) {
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
            const std::string oldUtf8 = m_model.GetCellUtf8(dataRow, colIdx);
            const std::string newUtf8 = ToUtf8(updated);
            if (oldUtf8 != newUtf8) {
                ApplyCommand(
                    std::make_unique<CsvSetCellCommand>(dataRow, colIdx, oldUtf8, newUtf8, m_model.RowSize(dataRow)));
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
    std::vector<CsvCellDelta> deltas;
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
                const std::string oldUtf8 = m_model.GetCellUtf8(dataRow, colIdx);
                const std::string newUtf8 = ToUtf8(rebuilt);
                if (oldUtf8 != newUtf8) {
                    deltas.push_back({.dataRow = dataRow,
                                      .col = colIdx,
                                      .oldValue = oldUtf8,
                                      .newValue = newUtf8,
                                      .oldRowSize = m_model.RowSize(dataRow)});
                }
            }
        }
    }

    if (!deltas.empty()) {
        const std::size_t rowCount = m_model.RowCount();
        const std::size_t columnCount = m_model.ColumnCount();
        ApplyCommand(
            std::make_unique<CsvBatchCellsCommand>(std::move(deltas), rowCount, rowCount, columnCount, columnCount));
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
    UpdateSampleRowHeights();
    m_grid->ForceRefresh();
}

wxFont CsvEditor::GetTableFont() const {
    return m_grid->GetDefaultCellFont();
}

void CsvEditor::FocusGrid() {
    m_grid->SetFocus();
}

std::size_t CsvEditor::GetRowCount() const noexcept {
    return m_model.RowCount();
}

std::size_t CsvEditor::GetColumnCount() const noexcept {
    return m_model.ColumnCount();
}

void CsvEditor::HandleDocumentWatcherChange() {
    if (m_cellEditorDialogOpen) {
        m_deferredWatcherChange = true;
        return;
    }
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

void CsvEditor::SetGridShortcutsEnabled(bool enabled) {
    if (m_keyboardBindings == nullptr) {
        return;
    }
    m_keyboardBindings->SetEnabled({KeyboardOperation::ClearSelection, KeyboardOperation::EditCell}, enabled);
}

void CsvEditor::CommitActiveCellEdit() {
    if (m_grid->IsCellEditControlShown()) {
        m_grid->SaveEditControlValue();
        m_grid->DisableCellEditControl();
    }
    SetGridShortcutsEnabled(true);
}

void CsvEditor::FinishUndoRedo(const CsvCommandOutcome& outcome) {
    m_firstRowAsHeaderCheckBox->Enable(!m_model.IsEmpty());
    UpdateSummaryLabel();
    UpdateActionButtons();
    if (m_grid->GetNumberRows() > 0 && m_grid->GetNumberCols() > 0) {
        const int prefRow = DataRowToViewRow(outcome.preferredFocusCell.dataRow).value_or(0);
        const int prefCol = static_cast<int>(outcome.preferredFocusCell.col);
        const int targetRow = std::clamp(prefRow, 0, m_grid->GetNumberRows() - 1);
        const int targetCol = std::clamp(prefCol, 0, m_grid->GetNumberCols() - 1);
        m_grid->SetGridCursor(targetRow, targetCol);
        m_grid->MakeCellVisible(targetRow, targetCol);
    }
    NotifyDocumentChanged(ChangeReason::Edited);
}

void CsvEditor::ApplyCommand(std::unique_ptr<CsvEditCommand> command) {
    CsvCommandOutcome outcome;
    {
        const wxGridUpdateLocker updates(m_grid);
        WxCsvGridObserver observer(m_grid, m_table, m_firstRowAsHeader);
        outcome = m_undoManager.Execute(std::move(command), m_model, observer);
        if (outcome.affectsFirstRowOrColumns) {
            UpdateColumnLabels();
        }
        if (const std::optional<int> affectedRow = DataRowToViewRow(outcome.preferredFocusCell.dataRow)) {
            UpdateRowHeight(*affectedRow);
        }
        m_grid->ForceRefresh();
    }
    FinishUndoRedo(outcome);
}

void CsvEditor::HandleGridTableCellEdited(int viewRow, int col, const wxString& value) {
    if (viewRow < 0 || col < 0) {
        return;
    }
    const std::size_t dataRow = ViewRowToDataRow(viewRow);
    const std::size_t colIdx = static_cast<std::size_t>(col);
    if (dataRow >= m_model.RowCount() || colIdx >= m_model.ColumnCount()) {
        return;
    }

    const std::string oldValue = m_model.GetCellUtf8(dataRow, colIdx);
    const std::string newValue = ToUtf8(value);
    if (oldValue == newValue) {
        return;
    }

    WxCsvGridObserver observer(m_grid, m_table, m_firstRowAsHeader);
    auto cmd = std::make_unique<CsvSetCellCommand>(dataRow, colIdx, oldValue, newValue, m_model.RowSize(dataRow));
    const CsvCommandOutcome outcome = m_undoManager.Execute(std::move(cmd), m_model, observer);

    if (outcome.affectsFirstRowOrColumns) {
        UpdateColumnLabels();
    }
    UpdateSummaryLabel();
    UpdateActionButtons();
    NotifyDocumentChanged(ChangeReason::Edited);
}

void CsvEditor::ReplaceRowsWithCommand(std::vector<std::vector<std::string>> rows, std::size_t columnCount) {
    const bool wasEmptyCols = m_model.ColumnCount() == 0;
    {
        const wxGridUpdateLocker updates(m_grid);
        WxCsvGridObserver observer(m_grid, m_table, m_firstRowAsHeader);
        m_undoManager.ExecuteOrCoalesceReplaceAll(m_model, observer, std::move(rows), columnCount);
        if (wasEmptyCols && m_model.ColumnCount() > 0) {
            AutoSizeColumns();
        }
        UpdateSampleRowHeights();
        UpdateColumnLabels();
        m_grid->ForceRefresh();
    }

    m_firstRowAsHeaderCheckBox->Enable(!m_model.IsEmpty());
    UpdateSummaryLabel();
    UpdateActionButtons();
    NotifyDocumentChanged(ChangeReason::ReplacedFromSource);
}

void CsvEditor::ResetTableModel(std::vector<std::vector<std::string>> rows, std::size_t columnCount,
                                LoadBehavior loadBehavior) {
    const int prevCursorRow = m_grid->GetGridCursorRow();
    const int prevCursorCol = m_grid->GetGridCursorCol();

    {
        const wxGridUpdateLocker updates(m_grid);
        WxCsvGridObserver observer(m_grid, m_table, m_firstRowAsHeader);
        m_model.Reset(std::move(rows), columnCount, &observer);
        m_firstRowAsHeaderCheckBox->Enable(!m_model.IsEmpty());

        const int newViewRows = GetViewRowCount();
        const int newCols = static_cast<int>(m_model.ColumnCount());

        if (loadBehavior == LoadBehavior::ResetToTop) {
            m_grid->ClearSelection();
            AutoSizeColumns();
            if (newViewRows > 0 && newCols > 0) {
                m_grid->SetGridCursor(0, 0);
                m_grid->MakeCellVisible(0, 0);
            }
        } else if (newViewRows > 0 && newCols > 0 && prevCursorRow >= 0 && prevCursorCol >= 0) {
            m_grid->SetGridCursor(std::min(prevCursorRow, newViewRows - 1), std::min(prevCursorCol, newCols - 1));
        }

        UpdateSampleRowHeights();

        UpdateColumnLabels();
        m_grid->ForceRefresh();
    }

    UpdateSummaryLabel();
    UpdateActionButtons();
}

void CsvEditor::UpdateSampleRowHeights() {
    const int sampleRows = std::min(m_grid->GetNumberRows(), kRowsToMeasure);
    for (int viewRow = 0; viewRow < sampleRows; ++viewRow) {
        UpdateRowHeight(viewRow);
    }
}

void CsvEditor::UpdateRowHeight(int viewRow) {
    if (viewRow < 0 || viewRow >= m_grid->GetNumberRows()) {
        return;
    }

    const std::size_t dataRow = ViewRowToDataRow(viewRow);
    if (dataRow >= m_model.RowCount()) {
        return;
    }

    const int defaultHeight = std::max(m_defaultRowHeight, m_grid->GetDefaultRowSize());
    const auto& row = m_model.Row(dataRow);
    const bool multiline = std::ranges::any_of(row, [](const std::string& cell) { return ContainsLineBreak(cell); });
    if (!multiline) {
        if (m_grid->GetRowSize(viewRow) != defaultHeight) {
            m_grid->SetRowSize(viewRow, defaultHeight);
        }
        return;
    }

    const int maximumHeight = std::max(defaultHeight, m_grid->FromDIP(kMaxRowHeightDip));
    const int padding = m_grid->FromDIP(8);
    wxClientDC textDC(m_grid);
    textDC.SetFont(m_grid->GetDefaultCellFont());
    int targetHeight = defaultHeight;
    for (const std::string& cell : row) {
        if (!ContainsLineBreak(cell)) {
            continue;
        }
        const wxString value =
            wxTextBuffer::Translate(wxString::FromUTF8(cell.data(), cell.size()), wxTextFileType_Unix);
        const int height = textDC.GetMultiLineTextExtent(value).GetHeight() + padding;
        targetHeight = std::clamp(height, targetHeight, maximumHeight);
        if (targetHeight >= maximumHeight) {
            break;
        }
    }

    if (m_grid->GetRowSize(viewRow) != targetHeight) {
        m_grid->SetRowSize(viewRow, targetHeight);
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

    const auto& headerRow = m_model.Row(0);
    for (int col = 0; col < cols; ++col) {
        const std::size_t colIdx = static_cast<std::size_t>(col);
        if (colIdx < headerRow.size() && !headerRow[colIdx].empty()) {
            const wxString label = GetCellWxString(0, colIdx);
            const int height = labelDC.GetMultiLineTextExtent(label).GetHeight() + padding;
            labelHeight = std::clamp(height, labelHeight, maximumHeight);
        }
    }
    m_grid->SetColLabelSize(labelHeight);
}

void CsvEditor::UpdateSummaryLabel() {
    const std::size_t dataRows = static_cast<std::size_t>(GetViewRowCount());
    const std::size_t columnCount = m_model.ColumnCount();
    const wxString rowUnit = dataRows == 1 ? _("row") : _("rows");
    const wxString colUnit = columnCount == 1 ? _("col") : _("cols");
    m_summaryLabel->SetLabel(wxString::Format(wxString::FromUTF8("%zu %s \xC3\x97 %zu %s \xC2\xB7 UTF-8"), dataRows,
                                              rowUnit.c_str(), columnCount, colUnit.c_str()));
    m_summaryLabel->GetContainingSizer()->Layout();
}

void CsvEditor::UpdateActionButtons() {
    if (IsBeingDeleted() || m_deleteRowButton == nullptr || m_deleteColButton == nullptr || m_grid == nullptr) {
        return;
    }
    m_deleteRowButton->Enable(CanDeleteRows());
    m_deleteColButton->Enable(CanDeleteColumns());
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
    for (std::size_t i = 0; i < selectedCells.size(); ++i) {
        const wxGridCellCoords& cell = selectedCells[i];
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
    for (std::size_t i = 0; i < selectedCells.size(); ++i) {
        const wxGridCellCoords& cell = selectedCells[i];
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

    const wxGridCellCoordsArray selectedCells = m_grid->GetSelectedCells();
    for (std::size_t i = 0; i < selectedCells.size(); ++i) {
        const wxGridCellCoords& cell = selectedCells[i];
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
    const std::size_t oldColCount = m_model.ColumnCount();
    const std::size_t newColCount = oldColCount == 0 ? 1 : oldColCount;
    if (m_model.IsEmpty() && m_firstRowAsHeader) {
        SetFirstRowAsHeader(false);
    }
    ApplyCommand(std::make_unique<CsvInsertRowsCommand>(dataPos, count, oldColCount, newColCount));
}

void CsvEditor::InsertColsAt(std::size_t colPos, std::size_t count) {
    if (count == 0) {
        return;
    }
    const std::size_t clampedColPos = std::min(colPos, m_model.ColumnCount());
    const std::size_t oldRowCount = m_model.RowCount();
    const std::size_t newRowCount = m_model.IsEmpty() ? 1 : oldRowCount;
    std::vector<std::size_t> oldRowSizes(oldRowCount);
    std::ranges::transform(m_model.Rows(), oldRowSizes.begin(), [](const auto& row) { return row.size(); });
    if (m_model.IsEmpty() && m_firstRowAsHeader) {
        SetFirstRowAsHeader(false);
    }
    ApplyCommand(
        std::make_unique<CsvInsertColsCommand>(clampedColPos, count, oldRowCount, newRowCount, std::move(oldRowSizes)));
}

void CsvEditor::RenameHeaderColumn(int col) {
    if (!HasHeaderRow() || col < 0 || static_cast<std::size_t>(col) >= m_model.ColumnCount()) {
        return;
    }
    const std::size_t colIdx = static_cast<std::size_t>(col);
    const wxString currentHeader = GetCellWxString(0, colIdx);
    wxTextEntryDialog dialog(this, wxString::Format(_("Header name for column %d:"), col + 1),
                             _("Rename Column Header"), currentHeader);
    if (dialog.ShowModal() != wxID_OK) {
        return;
    }

    const std::string oldValue = m_model.GetCellUtf8(0, colIdx);
    const std::string newValue = ToUtf8(dialog.GetValue());
    if (oldValue == newValue) {
        return;
    }
    ApplyCommand(std::make_unique<CsvSetCellCommand>(0, colIdx, oldValue, newValue, m_model.RowSize(0)));
}

wxString CsvEditor::FormatCellEditorTitle(int viewRow, int col) const {
    const wxString emDash = wxString::FromUTF8("\xE2\x80\x94");
    if (HasHeaderRow() && col >= 0 && static_cast<std::size_t>(col) < m_model.ColumnCount()) {
        wxString header =
            wxTextBuffer::Translate(GetCellWxString(0, static_cast<std::size_t>(col)), wxTextFileType_Unix);
        header.Replace(wxTextBuffer::GetEOL(wxTextFileType_Unix), " ");
        header.Trim(true);
        header.Trim(false);
        if (!header.IsEmpty()) {
            return wxString::Format(_("Edit Cell %s Row %d, Column \"%s\""), emDash, viewRow + 1, header);
        }
    }
    return wxString::Format(_("Edit Cell %s Row %d, Column %d"), emDash, viewRow + 1, col + 1);
}

void CsvEditor::EditCell(int viewRow, int col) {
    if (m_cellEditorDialogOpen) {
        return;
    }

    CommitActiveCellEdit();
    if (!IsValidViewCell(viewRow, col)) {
        return;
    }

    const std::size_t dataRow = ViewRowToDataRow(viewRow);
    const std::size_t colIdx = static_cast<std::size_t>(col);
    if (dataRow >= m_model.RowCount() || colIdx >= m_model.ColumnCount()) {
        return;
    }

    const std::string oldValue = m_model.GetCellUtf8(dataRow, colIdx);
    const wxString initialText = wxString::FromUTF8(oldValue.data(), oldValue.size());

    {
        const ScopedFlag dialogGuard(m_cellEditorDialogOpen);
        CsvCellEditorDialog dialog(this, FormatCellEditorTitle(viewRow, col), initialText, GetTableFont());
        if (dialog.ShowModal() == wxID_OK) {
            const std::string newValue = ToUtf8(dialog.GetText());
            if (oldValue != newValue) {
                ApplyCommand(
                    std::make_unique<CsvSetCellCommand>(dataRow, colIdx, oldValue, newValue, m_model.RowSize(dataRow)));
            }
        }
    }

    if (m_deferredWatcherChange && !IsBeingDeleted()) {
        m_deferredWatcherChange = false;
        HandleDocumentWatcherChange();
    }

    if (!IsBeingDeleted()) {
        FocusGrid();
    }
}

void CsvEditor::EditCurrentCell() {
    CommitActiveCellEdit();
    EditCell(m_grid->GetGridCursorRow(), m_grid->GetGridCursorCol());
}

bool CsvEditor::CellHasLineBreak(int viewRow, int col) const {
    if (!IsValidViewCell(viewRow, col)) {
        return false;
    }

    const std::size_t dataRow = ViewRowToDataRow(viewRow);
    const std::size_t colIdx = static_cast<std::size_t>(col);
    if (dataRow >= m_model.RowCount() || colIdx >= m_model.ColumnCount()) {
        return false;
    }

    const std::string cellContentUtf8 = m_model.GetCellUtf8(dataRow, colIdx);
    return ContainsLineBreak(cellContentUtf8);
}

bool CsvEditor::ShouldOpenExternalCellEditor(int viewRow, int col) const {
    if (!IsValidViewCell(viewRow, col)) {
        return false;
    }

    const std::size_t dataRow = ViewRowToDataRow(viewRow);
    const std::size_t colIdx = static_cast<std::size_t>(col);
    if (dataRow >= m_model.RowCount() || colIdx >= m_model.ColumnCount()) {
        return false;
    }

    const std::string cellContentUtf8 = m_model.GetCellUtf8(dataRow, colIdx);
    if (cellContentUtf8.empty()) {
        return false;
    }
    if (ContainsLineBreak(cellContentUtf8)) {
        return true;
    }

    const wxString value = wxString::FromUTF8(cellContentUtf8.data(), cellContentUtf8.size());
    wxClientDC textDC(m_grid);
    textDC.SetFont(m_grid->GetDefaultCellFont());
    const wxSize extent = textDC.GetMultiLineTextExtent(value);
    const int horizontalPadding = m_grid->FromDIP(kCellOverflowPaddingDip);
    const int availableWidth = m_grid->GetColSize(col) - horizontalPadding;
    const int availableHeight = m_grid->GetRowSize(viewRow);
    return extent.GetWidth() > availableWidth || extent.GetHeight() > availableHeight;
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

void CsvEditor::HandleClearSelectionCommand(wxCommandEvent& event) {
    if (m_grid->IsCellEditControlShown()) {
        event.Skip();
        return;
    }
    ClearSelection();
}

void CsvEditor::HandleEditCellCommand(wxCommandEvent& event) {
    if (m_grid->IsCellEditControlShown()) {
        event.Skip();
        return;
    }
    EditCurrentCell();
}

void CsvEditor::HandleGridCellLeftDoubleClick(wxGridEvent& event) {
    const int row = event.GetRow();
    const int col = event.GetCol();
    if (ShouldOpenExternalCellEditor(row, col)) {
        CommitActiveCellEdit();
        m_grid->SetGridCursor(row, col);
        m_grid->SelectBlock(row, col, row, col);
        EditCell(row, col);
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

void CsvEditor::AppendColumnContextMenuItems(wxMenu& menu, std::optional<int> fallbackCol) {
    wxMenuItem* insertLeftItem = menu.Append(wxID_ANY, _("Insert Column Left"));
    wxMenuItem* insertRightItem = menu.Append(wxID_ANY, _("Insert Column Right"));
    wxMenuItem* deleteItem = menu.Append(wxID_ANY, _("Delete Selected Column(s)"));
    const bool hasValidFallback =
        fallbackCol.has_value() && *fallbackCol >= 0 && *fallbackCol < m_grid->GetNumberCols();
    deleteItem->Enable(CanDeleteColumns() || hasValidFallback);

    const auto HandleMenuInsertColLeft = [this, fallbackCol, hasValidFallback](wxCommandEvent&) {
        if (GetTargetCols().empty() && hasValidFallback) {
            InsertColsAt(static_cast<std::size_t>(*fallbackCol), 1);
            return;
        }
        InsertColumnBefore();
    };
    const auto HandleMenuInsertColRight = [this, fallbackCol, hasValidFallback](wxCommandEvent&) {
        if (GetTargetCols().empty() && hasValidFallback) {
            InsertColsAt(static_cast<std::size_t>(*fallbackCol) + 1, 1);
            return;
        }
        InsertColumnAfter();
    };
    const auto HandleMenuDeleteCols = [this, fallbackCol, hasValidFallback](wxCommandEvent&) {
        if (GetTargetCols().empty() && hasValidFallback) {
            DeleteColumns({*fallbackCol});
            return;
        }
        DeleteSelectedColumns();
    };

    menu.Bind(wxEVT_MENU, HandleMenuInsertColLeft, insertLeftItem->GetId());
    menu.Bind(wxEVT_MENU, HandleMenuInsertColRight, insertRightItem->GetId());
    menu.Bind(wxEVT_MENU, HandleMenuDeleteCols, deleteItem->GetId());
}

void CsvEditor::HandleGridCellRightClick(wxGridEvent& event) {
    CommitActiveCellEdit();
    const int row = event.GetRow();
    const int col = event.GetCol();
    const bool hasValidCell = IsValidViewCell(row, col);
    if (hasValidCell) {
        if (!m_grid->IsInSelection(row, col)) {
            m_grid->SetGridCursor(row, col);
            m_grid->SelectBlock(row, col, row, col);
        }
    }

    const long stockLabelFlags = wxSTOCK_WITH_MNEMONIC | wxSTOCK_WITH_ACCELERATOR;
    wxMenu menu;
    wxString editCellLabel = _("Edit Cell...");
    const wxString editCellShortcut = m_keyboardBindings->GetShortcutText(KeyboardOperation::EditCell);
    if (!editCellShortcut.empty()) {
        editCellLabel += wxS("\t") + editCellShortcut;
    }
    wxMenuItem* editCellItem = menu.Append(wxID_ANY, editCellLabel);
    editCellItem->Enable(hasValidCell);
    menu.AppendSeparator();
    wxMenuItem* cutItem = menu.Append(wxID_CUT, wxGetStockLabel(wxID_CUT, stockLabelFlags));
    wxMenuItem* copyItem = menu.Append(wxID_COPY, wxGetStockLabel(wxID_COPY, stockLabelFlags));
    wxMenuItem* pasteItem = menu.Append(wxID_PASTE, wxGetStockLabel(wxID_PASTE, stockLabelFlags));
    wxString clearLabel = _("Clear");
    const wxString clearShortcut = m_keyboardBindings->GetShortcutText(KeyboardOperation::ClearSelection);
    if (!clearShortcut.empty()) {
        clearLabel += wxS("\t") + clearShortcut;
    }
    wxMenuItem* clearItem = menu.Append(wxID_ANY, clearLabel);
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

    const auto HandleMenuEditCell = [this, row, col](wxCommandEvent&) { EditCell(row, col); };
    const auto HandleMenuCut = [this](wxCommandEvent&) { Cut(); };
    const auto HandleMenuCopy = [this](wxCommandEvent&) { Copy(); };
    const auto HandleMenuPaste = [this](wxCommandEvent&) { Paste(); };
    const auto HandleMenuClear = [this](wxCommandEvent&) { ClearSelection(); };
    const auto HandleMenuAutoSizeCols = [this](wxCommandEvent&) { AutoSizeColumns(); };

    menu.Bind(wxEVT_MENU, HandleMenuEditCell, editCellItem->GetId());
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
        AppendColumnContextMenuItems(menu, col);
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
    UpdateRowHeight(event.GetRow());
    event.Skip();
}

void CsvEditor::HandleGridEditorShown(wxGridEvent& event) {
    const int row = event.GetRow();
    const int col = event.GetCol();
    if (CellHasLineBreak(row, col)) {
        event.Veto();
        CallAfter([this, row, col]() { EditCell(row, col); });
        return;
    }

    SetGridShortcutsEnabled(false);
    event.Skip();
}

void CsvEditor::HandleGridEditorHidden(wxGridEvent& event) {
    SetGridShortcutsEnabled(true);
    event.Skip();
}
