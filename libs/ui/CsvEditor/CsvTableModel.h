#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct CsvCellCoord {
    std::size_t dataRow = 0;
    std::size_t col = 0;
};

struct CsvCellDelta {
    std::size_t dataRow = 0;
    std::size_t col = 0;
    std::string oldValue;
    std::string newValue;
    std::size_t oldRowSize = 0;
};

/**
 * Receives structural table mutation notifications in pure data coordinates.
 */
class CsvTableObserver {
   public:
    virtual ~CsvTableObserver() = default;

    virtual void NotifyTableReset(std::size_t oldDataRows, std::size_t oldCols, std::size_t newDataRows,
                                  std::size_t newCols) = 0;
    virtual void NotifyRowsInserted(std::size_t oldDataRows, std::size_t oldCols, std::size_t dataPos,
                                    std::size_t count, std::size_t newDataRows, std::size_t newCols) = 0;
    virtual void NotifyRowsErased(std::size_t oldDataRows, std::size_t oldCols, std::size_t dataPos, std::size_t count,
                                  std::size_t newDataRows, std::size_t newCols) = 0;
    virtual void NotifyColumnsInserted(std::size_t oldDataRows, std::size_t oldCols, std::size_t colPos,
                                       std::size_t count, std::size_t newDataRows, std::size_t newCols) = 0;
    virtual void NotifyColumnsErased(std::size_t oldDataRows, std::size_t oldCols, std::size_t colPos,
                                     std::size_t count, std::size_t newDataRows, std::size_t newCols) = 0;
};

/**
 * Pure UTF-8 CSV data table (rows and column count) independent of any UI or header-view mode.
 */
class CsvTableModel final {
   public:
    [[nodiscard]] std::size_t RowCount() const noexcept;
    [[nodiscard]] std::size_t ColumnCount() const noexcept;
    [[nodiscard]] bool IsEmpty() const noexcept;
    [[nodiscard]] const std::vector<std::vector<std::string>>& Rows() const noexcept;
    [[nodiscard]] const std::vector<std::string>& Row(std::size_t dataRow) const;
    [[nodiscard]] std::size_t RowSize(std::size_t dataRow) const noexcept;
    [[nodiscard]] std::string GetCellUtf8(std::size_t dataRow, std::size_t col) const;

    void Reset(std::vector<std::vector<std::string>> rows, std::size_t columnCount,
               CsvTableObserver* observer = nullptr);
    void SwapAll(std::vector<std::vector<std::string>>& snapshotRows, std::size_t& snapshotColCount,
                 CsvTableObserver& observer);

    void SetCell(std::size_t dataRow, std::size_t col, std::string_view value);
    void RestoreCell(std::size_t dataRow, std::size_t col, std::string_view oldValue, std::size_t oldRowSize);

    void ApplyCellDeltas(std::span<const CsvCellDelta> deltas, std::size_t newRowCount, std::size_t newColCount,
                         CsvTableObserver& observer);
    void RevertCellDeltas(std::span<const CsvCellDelta> deltas, std::size_t oldRowCount, std::size_t oldColCount,
                          CsvTableObserver& observer);

    void InsertEmptyRows(std::size_t dataPos, std::size_t count, std::size_t newColCount, CsvTableObserver& observer);
    void InsertRow(std::size_t dataPos, const std::vector<std::string>& rowValues, CsvTableObserver& observer);
    void EraseRows(std::size_t dataPos, std::size_t count, std::size_t restoredColCount, CsvTableObserver& observer);

    void InsertEmptyColumns(std::size_t colPos, std::size_t count, std::size_t minRowCount, CsvTableObserver& observer);
    void EraseInsertedColumns(std::size_t colPos, std::size_t count, std::size_t oldRowCount,
                              std::span<const std::size_t> oldRowSizes, CsvTableObserver& observer);

    void EraseColumn(std::size_t col, CsvTableObserver& observer);
    void RestoreDeletedColumns(std::span<const std::size_t> cols,
                               const std::vector<std::vector<std::optional<std::string>>>& savedValues,
                               std::size_t oldRowCount, CsvTableObserver& observer);

   private:
    std::vector<std::vector<std::string>> m_rows;
    std::size_t m_columnCount = 0;
};
