#pragma once

#include <wx/grid.h>
#include <wx/string.h>

#include <cstddef>
#include <functional>
#include <optional>

class CsvTableModel;

[[nodiscard]] bool HasCsvViewHeaderRow(std::size_t dataRowCount, bool firstRowAsHeader) noexcept;
[[nodiscard]] int GetCsvViewRowCount(std::size_t dataRowCount, bool firstRowAsHeader) noexcept;
[[nodiscard]] std::size_t CsvViewRowToDataRow(int viewRow, std::size_t dataRowCount, bool firstRowAsHeader) noexcept;
[[nodiscard]] std::optional<int> CsvDataRowToViewRow(std::size_t dataRow, std::size_t dataRowCount,
                                                     bool firstRowAsHeader) noexcept;

/** Virtual wxGrid table reading directly from CsvTableModel using the active header-row view mode. */
class CsvGridTable final : public wxGridTableBase {
   public:
    using CellEditedCallback = std::function<void(int viewRow, int col, const wxString& value)>;

    CsvGridTable(const CsvTableModel& model, const bool& firstRowAsHeader, CellEditedCallback onCellEdited);

    int GetNumberRows() override;
    int GetNumberCols() override;
    wxString GetValue(int row, int col) override;
    void SetValue(int row, int col, const wxString& value) override;
    wxString GetColLabelValue(int col) override;
    wxString GetRowLabelValue(int row) override;
    bool CanMeasureColUsingSameAttr(int col) const override;

   private:
    const CsvTableModel& m_model;
    const bool& m_firstRowAsHeader;
    CellEditedCallback m_onCellEdited;
};
