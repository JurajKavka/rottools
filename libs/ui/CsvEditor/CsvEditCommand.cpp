#include "CsvEditCommand.h"

#include <algorithm>
#include <utility>

CsvSetCellCommand::CsvSetCellCommand(std::size_t dataRow, std::size_t col, std::string oldValue, std::string newValue,
                                     std::size_t oldRowSize)
    : m_dataRow(dataRow),
      m_col(col),
      m_oldValue(std::move(oldValue)),
      m_newValue(std::move(newValue)),
      m_oldRowSize(oldRowSize) {}

void CsvSetCellCommand::Apply(CsvTableModel& model, CsvTableObserver& observer) {
    (void)observer;
    model.SetCell(m_dataRow, m_col, m_newValue);
}

void CsvSetCellCommand::Revert(CsvTableModel& model, CsvTableObserver& observer) {
    (void)observer;
    model.RestoreCell(m_dataRow, m_col, m_oldValue, m_oldRowSize);
}

bool CsvSetCellCommand::AffectsFirstRowOrColumns() const noexcept {
    return m_dataRow == 0;
}

CsvCellCoord CsvSetCellCommand::PreferredFocusCell() const noexcept {
    return {.dataRow = m_dataRow, .col = m_col};
}

CsvBatchCellsCommand::CsvBatchCellsCommand(std::vector<CsvCellDelta> deltas, std::size_t oldRowCount,
                                           std::size_t newRowCount, std::size_t oldColCount, std::size_t newColCount)
    : m_deltas(std::move(deltas)),
      m_oldRowCount(oldRowCount),
      m_newRowCount(newRowCount),
      m_oldColCount(oldColCount),
      m_newColCount(newColCount) {}

void CsvBatchCellsCommand::Apply(CsvTableModel& model, CsvTableObserver& observer) {
    model.ApplyCellDeltas(m_deltas, m_newRowCount, m_newColCount, observer);
}

void CsvBatchCellsCommand::Revert(CsvTableModel& model, CsvTableObserver& observer) {
    model.RevertCellDeltas(m_deltas, m_oldRowCount, m_oldColCount, observer);
}

bool CsvBatchCellsCommand::AffectsFirstRowOrColumns() const noexcept {
    return std::ranges::any_of(m_deltas, [](const CsvCellDelta& delta) { return delta.dataRow == 0; }) ||
           m_oldRowCount != m_newRowCount || m_oldColCount != m_newColCount;
}

CsvCellCoord CsvBatchCellsCommand::PreferredFocusCell() const noexcept {
    if (m_deltas.empty()) {
        return {0, 0};
    }
    return {.dataRow = m_deltas.front().dataRow, .col = m_deltas.front().col};
}

CsvInsertRowsCommand::CsvInsertRowsCommand(std::size_t dataPos, std::size_t count, std::size_t oldColCount,
                                           std::size_t newColCount)
    : m_dataPos(dataPos), m_count(count), m_oldColCount(oldColCount), m_newColCount(newColCount) {}

void CsvInsertRowsCommand::Apply(CsvTableModel& model, CsvTableObserver& observer) {
    model.InsertEmptyRows(m_dataPos, m_count, m_newColCount, observer);
}

void CsvInsertRowsCommand::Revert(CsvTableModel& model, CsvTableObserver& observer) {
    model.EraseRows(m_dataPos, m_count, m_oldColCount, observer);
}

bool CsvInsertRowsCommand::AffectsFirstRowOrColumns() const noexcept {
    return m_dataPos == 0;
}

CsvCellCoord CsvInsertRowsCommand::PreferredFocusCell() const noexcept {
    return {.dataRow = m_dataPos, .col = 0};
}

CsvDeleteRowsCommand::CsvDeleteRowsCommand(std::vector<std::pair<std::size_t, std::vector<std::string>>> deletedRows)
    : m_deletedRows(std::move(deletedRows)) {}

void CsvDeleteRowsCommand::Apply(CsvTableModel& model, CsvTableObserver& observer) {
    for (auto it = m_deletedRows.rbegin(); it != m_deletedRows.rend(); ++it) {
        model.EraseRows(it->first, 1, model.ColumnCount(), observer);
    }
}

void CsvDeleteRowsCommand::Revert(CsvTableModel& model, CsvTableObserver& observer) {
    for (const auto& [dataRow, rowValues] : m_deletedRows) {
        model.InsertRow(dataRow, rowValues, observer);
    }
}

bool CsvDeleteRowsCommand::AffectsFirstRowOrColumns() const noexcept {
    return std::ranges::any_of(m_deletedRows, [](const auto& entry) { return entry.first == 0; });
}

CsvCellCoord CsvDeleteRowsCommand::PreferredFocusCell() const noexcept {
    if (m_deletedRows.empty()) {
        return {0, 0};
    }
    return {.dataRow = m_deletedRows.front().first, .col = 0};
}

CsvInsertColsCommand::CsvInsertColsCommand(std::size_t colPos, std::size_t count, std::size_t oldRowCount,
                                           std::size_t newRowCount, std::vector<std::size_t> oldRowSizes)
    : m_colPos(colPos),
      m_count(count),
      m_oldRowCount(oldRowCount),
      m_newRowCount(newRowCount),
      m_oldRowSizes(std::move(oldRowSizes)) {}

void CsvInsertColsCommand::Apply(CsvTableModel& model, CsvTableObserver& observer) {
    model.InsertEmptyColumns(m_colPos, m_count, m_newRowCount, observer);
}

void CsvInsertColsCommand::Revert(CsvTableModel& model, CsvTableObserver& observer) {
    model.EraseInsertedColumns(m_colPos, m_count, m_oldRowCount, m_oldRowSizes, observer);
}

bool CsvInsertColsCommand::AffectsFirstRowOrColumns() const noexcept {
    return true;
}

CsvCellCoord CsvInsertColsCommand::PreferredFocusCell() const noexcept {
    return {.dataRow = 0, .col = m_colPos};
}

CsvDeleteColsCommand::CsvDeleteColsCommand(std::vector<std::size_t> cols,
                                           std::vector<std::vector<std::optional<std::string>>> savedValues,
                                           std::size_t oldRowCount)
    : m_cols(std::move(cols)), m_savedValues(std::move(savedValues)), m_oldRowCount(oldRowCount) {}

void CsvDeleteColsCommand::Apply(CsvTableModel& model, CsvTableObserver& observer) {
    for (auto it = m_cols.rbegin(); it != m_cols.rend(); ++it) {
        model.EraseColumn(*it, observer);
    }
}

void CsvDeleteColsCommand::Revert(CsvTableModel& model, CsvTableObserver& observer) {
    model.RestoreDeletedColumns(m_cols, m_savedValues, m_oldRowCount, observer);
}

bool CsvDeleteColsCommand::AffectsFirstRowOrColumns() const noexcept {
    return true;
}

CsvCellCoord CsvDeleteColsCommand::PreferredFocusCell() const noexcept {
    if (m_cols.empty()) {
        return {0, 0};
    }
    return {.dataRow = 0, .col = m_cols.front()};
}

CsvReplaceAllDataCommand::CsvReplaceAllDataCommand(std::vector<std::vector<std::string>> targetRows,
                                                   std::size_t targetColCount, bool coalescable)
    : m_snapshotRows(std::move(targetRows)), m_snapshotColCount(targetColCount), m_coalescable(coalescable) {}

void CsvReplaceAllDataCommand::Apply(CsvTableModel& model, CsvTableObserver& observer) {
    model.SwapAll(m_snapshotRows, m_snapshotColCount, observer);
}

void CsvReplaceAllDataCommand::Revert(CsvTableModel& model, CsvTableObserver& observer) {
    model.SwapAll(m_snapshotRows, m_snapshotColCount, observer);
}

bool CsvReplaceAllDataCommand::AffectsFirstRowOrColumns() const noexcept {
    return true;
}

bool CsvReplaceAllDataCommand::IsCoalescable() const noexcept {
    return m_coalescable;
}

bool CsvReplaceAllDataCommand::MatchesSnapshot(const std::vector<std::vector<std::string>>& rows,
                                               std::size_t colCount) const noexcept {
    return m_snapshotColCount == colCount && m_snapshotRows == rows;
}
