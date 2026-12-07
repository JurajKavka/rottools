#include "CsvTableModel.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>

std::size_t CsvTableModel::RowCount() const noexcept {
    return m_rows.size();
}

std::size_t CsvTableModel::ColumnCount() const noexcept {
    return m_columnCount;
}

bool CsvTableModel::IsEmpty() const noexcept {
    return m_rows.empty();
}

const std::vector<std::vector<std::string>>& CsvTableModel::Rows() const noexcept {
    return m_rows;
}

const std::vector<std::string>& CsvTableModel::Row(std::size_t dataRow) const {
    return m_rows.at(dataRow);
}

std::size_t CsvTableModel::RowSize(std::size_t dataRow) const noexcept {
    return dataRow < m_rows.size() ? m_rows[dataRow].size() : 0;
}

std::string CsvTableModel::GetCellUtf8(std::size_t dataRow, std::size_t col) const {
    if (dataRow >= m_rows.size() || col >= m_rows[dataRow].size()) {
        return {};
    }
    return m_rows[dataRow][col];
}

void CsvTableModel::Reset(std::vector<std::vector<std::string>> rows, std::size_t columnCount,
                          CsvTableObserver* observer) {
    const std::size_t oldDataRows = m_rows.size();
    const std::size_t oldCols = m_columnCount;
    m_rows = std::move(rows);
    m_columnCount = columnCount;
    if (m_columnCount == 0) {
        m_rows.clear();
    }
    if (observer != nullptr) {
        observer->NotifyTableReset(oldDataRows, oldCols, m_rows.size(), m_columnCount);
    }
}

void CsvTableModel::SwapAll(std::vector<std::vector<std::string>>& snapshotRows, std::size_t& snapshotColCount,
                            CsvTableObserver& observer) {
    const std::size_t oldDataRows = m_rows.size();
    const std::size_t oldCols = m_columnCount;
    std::swap(m_rows, snapshotRows);
    std::swap(m_columnCount, snapshotColCount);
    if (m_columnCount == 0) {
        m_rows.clear();
    }
    observer.NotifyTableReset(oldDataRows, oldCols, m_rows.size(), m_columnCount);
}

void CsvTableModel::SetCell(std::size_t dataRow, std::size_t col, std::string_view value) {
    if (dataRow >= m_rows.size()) {
        return;
    }
    auto& row = m_rows[dataRow];
    if (col >= row.size()) {
        if (value.empty()) {
            return;
        }
        row.resize(col + 1);
    }
    row[col].assign(value);
}

void CsvTableModel::RestoreCell(std::size_t dataRow, std::size_t col, std::string_view oldValue,
                                std::size_t oldRowSize) {
    if (dataRow >= m_rows.size()) {
        return;
    }
    auto& row = m_rows[dataRow];
    if (col < oldRowSize && col < row.size()) {
        row[col].assign(oldValue);
    }
    row.resize(oldRowSize);
}

void CsvTableModel::ApplyCellDeltas(std::span<const CsvCellDelta> deltas, std::size_t newRowCount,
                                    std::size_t newColCount, CsvTableObserver& observer) {
    const std::size_t oldDataRows = m_rows.size();
    const std::size_t oldCols = m_columnCount;

    if (newRowCount > m_rows.size()) {
        m_rows.resize(newRowCount);
    }
    m_columnCount = newColCount;

    for (const CsvCellDelta& delta : deltas) {
        if (delta.dataRow >= m_rows.size()) {
            continue;
        }
        auto& row = m_rows[delta.dataRow];
        if (delta.col >= row.size()) {
            if (delta.newValue.empty()) {
                continue;
            }
            row.resize(delta.col + 1);
        }
        row[delta.col] = delta.newValue;
    }

    if (m_columnCount == 0) {
        m_rows.clear();
    }
    observer.NotifyTableReset(oldDataRows, oldCols, m_rows.size(), m_columnCount);
}

void CsvTableModel::RevertCellDeltas(std::span<const CsvCellDelta> deltas, std::size_t oldRowCount,
                                     std::size_t oldColCount, CsvTableObserver& observer) {
    const std::size_t oldDataRows = m_rows.size();
    const std::size_t oldCols = m_columnCount;

    for (auto it = deltas.rbegin(); it != deltas.rend(); ++it) {
        const CsvCellDelta& delta = *it;
        if (delta.dataRow >= m_rows.size()) {
            continue;
        }
        auto& row = m_rows[delta.dataRow];
        if (delta.col < delta.oldRowSize && delta.col < row.size()) {
            row[delta.col] = delta.oldValue;
        }
        row.resize(delta.oldRowSize);
    }
    m_rows.resize(oldRowCount);
    m_columnCount = oldColCount;
    if (m_columnCount == 0) {
        m_rows.clear();
    }

    observer.NotifyTableReset(oldDataRows, oldCols, m_rows.size(), m_columnCount);
}

void CsvTableModel::InsertEmptyRows(std::size_t dataPos, std::size_t count, std::size_t newColCount,
                                    CsvTableObserver& observer) {
    const std::size_t oldDataRows = m_rows.size();
    const std::size_t oldCols = m_columnCount;

    m_columnCount = newColCount;
    std::vector<std::vector<std::string>> inserted(count, std::vector<std::string>(newColCount));
    const std::size_t clampedPos = std::min(dataPos, m_rows.size());
    m_rows.insert(m_rows.begin() + static_cast<std::ptrdiff_t>(clampedPos), std::make_move_iterator(inserted.begin()),
                  std::make_move_iterator(inserted.end()));

    observer.NotifyRowsInserted(oldDataRows, oldCols, clampedPos, count, m_rows.size(), m_columnCount);
}

void CsvTableModel::InsertRow(std::size_t dataPos, const std::vector<std::string>& rowValues,
                              CsvTableObserver& observer) {
    const std::size_t oldDataRows = m_rows.size();
    const std::size_t oldCols = m_columnCount;

    const std::size_t insertPos = std::min(dataPos, m_rows.size());
    m_rows.insert(m_rows.begin() + static_cast<std::ptrdiff_t>(insertPos), rowValues);

    observer.NotifyRowsInserted(oldDataRows, oldCols, insertPos, 1, m_rows.size(), m_columnCount);
}

void CsvTableModel::EraseRows(std::size_t dataPos, std::size_t count, std::size_t restoredColCount,
                              CsvTableObserver& observer) {
    if (dataPos >= m_rows.size() && restoredColCount == m_columnCount) {
        return;
    }

    const std::size_t oldDataRows = m_rows.size();
    const std::size_t oldCols = m_columnCount;

    const std::size_t clampedPos = std::min(dataPos, m_rows.size());
    const std::size_t removeCount = std::min(count, m_rows.size() - clampedPos);
    const auto start = m_rows.begin() + static_cast<std::ptrdiff_t>(clampedPos);
    m_rows.erase(start, start + static_cast<std::ptrdiff_t>(removeCount));
    m_columnCount = restoredColCount;
    if (m_columnCount == 0) {
        m_rows.clear();
    }

    observer.NotifyRowsErased(oldDataRows, oldCols, clampedPos, removeCount, m_rows.size(), m_columnCount);
}

void CsvTableModel::InsertEmptyColumns(std::size_t colPos, std::size_t count, std::size_t minRowCount,
                                       CsvTableObserver& observer) {
    const std::size_t oldDataRows = m_rows.size();
    const std::size_t oldCols = m_columnCount;

    if (minRowCount > m_rows.size()) {
        m_rows.resize(minRowCount);
    }
    for (auto& row : m_rows) {
        if (row.size() < colPos) {
            row.resize(colPos);
        }
        row.insert(row.begin() + static_cast<std::ptrdiff_t>(colPos), count, std::string{});
    }
    m_columnCount += count;

    observer.NotifyColumnsInserted(oldDataRows, oldCols, colPos, count, m_rows.size(), m_columnCount);
}

void CsvTableModel::EraseInsertedColumns(std::size_t colPos, std::size_t count, std::size_t oldRowCount,
                                         std::span<const std::size_t> oldRowSizes, CsvTableObserver& observer) {
    const std::size_t oldDataRows = m_rows.size();
    const std::size_t oldCols = m_columnCount;

    for (std::size_t rowIdx = 0; rowIdx < m_rows.size(); ++rowIdx) {
        auto& row = m_rows[rowIdx];
        if (row.size() > colPos) {
            const std::size_t eraseCount = std::min(count, row.size() - colPos);
            const auto start = row.begin() + static_cast<std::ptrdiff_t>(colPos);
            row.erase(start, start + static_cast<std::ptrdiff_t>(eraseCount));
        }
        if (rowIdx < oldRowSizes.size()) {
            row.resize(oldRowSizes[rowIdx]);
        }
    }
    m_rows.resize(oldRowCount);
    m_columnCount = m_columnCount >= count ? m_columnCount - count : 0;
    if (m_columnCount == 0) {
        m_rows.clear();
    }

    observer.NotifyColumnsErased(oldDataRows, oldCols, colPos, count, m_rows.size(), m_columnCount);
}

void CsvTableModel::EraseColumn(std::size_t col, CsvTableObserver& observer) {
    const std::size_t oldDataRows = m_rows.size();
    const std::size_t oldCols = m_columnCount;

    for (auto& row : m_rows) {
        if (col < row.size()) {
            row.erase(row.begin() + static_cast<std::ptrdiff_t>(col));
        }
    }
    if (m_columnCount > 0) {
        --m_columnCount;
    }
    if (m_columnCount == 0) {
        m_rows.clear();
    }

    observer.NotifyColumnsErased(oldDataRows, oldCols, col, 1, m_rows.size(), m_columnCount);
}

namespace {
void RestoreColumnValues(std::vector<std::vector<std::string>>& rows, std::size_t colIdx, std::size_t col,
                         const std::vector<std::vector<std::optional<std::string>>>& savedValues) {
    for (std::size_t rowIdx = 0; rowIdx < rows.size() && rowIdx < savedValues.size(); ++rowIdx) {
        if (colIdx < savedValues[rowIdx].size() && savedValues[rowIdx][colIdx].has_value()) {
            auto& row = rows[rowIdx];
            const std::size_t insertPos = std::min(col, row.size());
            row.insert(row.begin() + static_cast<std::ptrdiff_t>(insertPos), *savedValues[rowIdx][colIdx]);
        }
    }
}
}  // namespace

void CsvTableModel::RestoreDeletedColumns(std::span<const std::size_t> cols,
                                          const std::vector<std::vector<std::optional<std::string>>>& savedValues,
                                          std::size_t oldRowCount, CsvTableObserver& observer) {
    if (m_columnCount == 0 && m_rows.empty() && oldRowCount > 0) {
        const std::size_t oldDataRows = m_rows.size();
        const std::size_t oldCols = m_columnCount;
        m_rows.resize(oldRowCount);
        for (std::size_t colIdx = 0; colIdx < cols.size(); ++colIdx) {
            RestoreColumnValues(m_rows, colIdx, cols[colIdx], savedValues);
            ++m_columnCount;
        }
        observer.NotifyTableReset(oldDataRows, oldCols, m_rows.size(), m_columnCount);
        return;
    }

    for (std::size_t colIdx = 0; colIdx < cols.size(); ++colIdx) {
        const std::size_t oldDataRows = m_rows.size();
        const std::size_t oldCols = m_columnCount;
        const std::size_t col = cols[colIdx];
        RestoreColumnValues(m_rows, colIdx, col, savedValues);
        ++m_columnCount;
        observer.NotifyColumnsInserted(oldDataRows, oldCols, col, 1, m_rows.size(), m_columnCount);
    }
}
