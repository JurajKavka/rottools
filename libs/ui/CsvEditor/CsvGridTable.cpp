#include "CsvGridTable.h"

#include <algorithm>
#include <string>
#include <utility>

#include "CsvTableModel.h"

bool HasCsvViewHeaderRow(std::size_t dataRowCount, bool firstRowAsHeader) noexcept {
    return firstRowAsHeader && dataRowCount > 0;
}

int GetCsvViewRowCount(std::size_t dataRowCount, bool firstRowAsHeader) noexcept {
    if (dataRowCount == 0) {
        return 0;
    }
    return static_cast<int>(firstRowAsHeader ? dataRowCount - 1 : dataRowCount);
}

std::size_t CsvViewRowToDataRow(int viewRow, std::size_t dataRowCount, bool firstRowAsHeader) noexcept {
    const std::size_t base = HasCsvViewHeaderRow(dataRowCount, firstRowAsHeader) ? 1U : 0U;
    return static_cast<std::size_t>(std::max(0, viewRow)) + base;
}

std::optional<int> CsvDataRowToViewRow(std::size_t dataRow, std::size_t dataRowCount, bool firstRowAsHeader) noexcept {
    if (HasCsvViewHeaderRow(dataRowCount, firstRowAsHeader)) {
        if (dataRow == 0) {
            return std::nullopt;
        }
        return static_cast<int>(dataRow - 1);
    }
    return static_cast<int>(dataRow);
}

CsvGridTable::CsvGridTable(const CsvTableModel& model, const bool& firstRowAsHeader, CellEditedCallback onCellEdited)
    : m_model(model), m_firstRowAsHeader(firstRowAsHeader), m_onCellEdited(std::move(onCellEdited)) {}

int CsvGridTable::GetNumberRows() {
    return GetCsvViewRowCount(m_model.RowCount(), m_firstRowAsHeader);
}

int CsvGridTable::GetNumberCols() {
    return static_cast<int>(m_model.ColumnCount());
}

wxString CsvGridTable::GetValue(int row, int col) {
    if (row < 0 || col < 0 || row >= GetNumberRows() || col >= GetNumberCols()) {
        return {};
    }
    const std::size_t dataRow = CsvViewRowToDataRow(row, m_model.RowCount(), m_firstRowAsHeader);
    const std::string value = m_model.GetCellUtf8(dataRow, static_cast<std::size_t>(col));
    return wxString::FromUTF8(value.data(), value.size());
}

void CsvGridTable::SetValue(int row, int col, const wxString& value) {
    if (m_onCellEdited) {
        m_onCellEdited(row, col, value);
    }
}

wxString CsvGridTable::GetColLabelValue(int col) {
    if (col >= 0 && HasCsvViewHeaderRow(m_model.RowCount(), m_firstRowAsHeader)) {
        const auto colIndex = static_cast<std::size_t>(col);
        const auto& headerRow = m_model.Row(0);
        if (colIndex < headerRow.size() && !headerRow[colIndex].empty()) {
            const std::string& header = headerRow[colIndex];
            return wxString::FromUTF8(header.data(), header.size());
        }
    }
    return wxString::Format("%d", col + 1);
}

wxString CsvGridTable::GetRowLabelValue(int row) {
    return wxString::Format("%d", row + 1);
}

bool CsvGridTable::CanMeasureColUsingSameAttr(int col) const {
    (void)col;
    return true;
}
