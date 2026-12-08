#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "CsvTableModel.h"

class CsvEditCommand {
   public:
    virtual ~CsvEditCommand() = default;

    virtual void Apply(CsvTableModel& model, CsvTableObserver& observer) = 0;
    virtual void Revert(CsvTableModel& model, CsvTableObserver& observer) = 0;

    /** True when data row 0 or column positions may have changed (so column header labels need refresh). */
    [[nodiscard]] virtual bool AffectsFirstRowOrColumns() const noexcept {
        return false;
    }

    /** Preferred cursor target after Undo/Redo in data coordinates. */
    [[nodiscard]] virtual CsvCellCoord PreferredFocusCell() const noexcept {
        return {0, 0};
    }
};

class CsvSetCellCommand final : public CsvEditCommand {
   public:
    CsvSetCellCommand(std::size_t dataRow, std::size_t col, std::string oldValue, std::string newValue,
                      std::size_t oldRowSize);

    void Apply(CsvTableModel& model, CsvTableObserver& observer) override;
    void Revert(CsvTableModel& model, CsvTableObserver& observer) override;
    [[nodiscard]] bool AffectsFirstRowOrColumns() const noexcept override;
    [[nodiscard]] CsvCellCoord PreferredFocusCell() const noexcept override;

   private:
    std::size_t m_dataRow = 0;
    std::size_t m_col = 0;
    std::string m_oldValue;
    std::string m_newValue;
    std::size_t m_oldRowSize = 0;
};

class CsvBatchCellsCommand final : public CsvEditCommand {
   public:
    CsvBatchCellsCommand(std::vector<CsvCellDelta> deltas, std::size_t oldRowCount, std::size_t newRowCount,
                         std::size_t oldColCount, std::size_t newColCount);

    void Apply(CsvTableModel& model, CsvTableObserver& observer) override;
    void Revert(CsvTableModel& model, CsvTableObserver& observer) override;
    [[nodiscard]] bool AffectsFirstRowOrColumns() const noexcept override;
    [[nodiscard]] CsvCellCoord PreferredFocusCell() const noexcept override;

   private:
    std::vector<CsvCellDelta> m_deltas;
    std::size_t m_oldRowCount = 0;
    std::size_t m_newRowCount = 0;
    std::size_t m_oldColCount = 0;
    std::size_t m_newColCount = 0;
};

class CsvInsertRowsCommand final : public CsvEditCommand {
   public:
    CsvInsertRowsCommand(std::size_t dataPos, std::size_t count, std::size_t oldColCount, std::size_t newColCount);

    void Apply(CsvTableModel& model, CsvTableObserver& observer) override;
    void Revert(CsvTableModel& model, CsvTableObserver& observer) override;
    [[nodiscard]] bool AffectsFirstRowOrColumns() const noexcept override;
    [[nodiscard]] CsvCellCoord PreferredFocusCell() const noexcept override;

   private:
    std::size_t m_dataPos = 0;
    std::size_t m_count = 0;
    std::size_t m_oldColCount = 0;
    std::size_t m_newColCount = 0;
};

class CsvDeleteRowsCommand final : public CsvEditCommand {
   public:
    explicit CsvDeleteRowsCommand(std::vector<std::pair<std::size_t, std::vector<std::string>>> deletedRows);

    void Apply(CsvTableModel& model, CsvTableObserver& observer) override;
    void Revert(CsvTableModel& model, CsvTableObserver& observer) override;
    [[nodiscard]] bool AffectsFirstRowOrColumns() const noexcept override;
    [[nodiscard]] CsvCellCoord PreferredFocusCell() const noexcept override;

   private:
    std::vector<std::pair<std::size_t, std::vector<std::string>>> m_deletedRows;
};

class CsvInsertColsCommand final : public CsvEditCommand {
   public:
    CsvInsertColsCommand(std::size_t colPos, std::size_t count, std::size_t oldRowCount, std::size_t newRowCount,
                         std::vector<std::size_t> oldRowSizes);

    void Apply(CsvTableModel& model, CsvTableObserver& observer) override;
    void Revert(CsvTableModel& model, CsvTableObserver& observer) override;
    [[nodiscard]] bool AffectsFirstRowOrColumns() const noexcept override;
    [[nodiscard]] CsvCellCoord PreferredFocusCell() const noexcept override;

   private:
    std::size_t m_colPos = 0;
    std::size_t m_count = 0;
    std::size_t m_oldRowCount = 0;
    std::size_t m_newRowCount = 0;
    std::vector<std::size_t> m_oldRowSizes;
};

class CsvDeleteColsCommand final : public CsvEditCommand {
   public:
    CsvDeleteColsCommand(std::vector<std::size_t> cols,
                         std::vector<std::vector<std::optional<std::string>>> savedValues, std::size_t oldRowCount);

    void Apply(CsvTableModel& model, CsvTableObserver& observer) override;
    void Revert(CsvTableModel& model, CsvTableObserver& observer) override;
    [[nodiscard]] bool AffectsFirstRowOrColumns() const noexcept override;
    [[nodiscard]] CsvCellCoord PreferredFocusCell() const noexcept override;

   private:
    std::vector<std::size_t> m_cols;
    std::vector<std::vector<std::optional<std::string>>> m_savedValues;
    std::size_t m_oldRowCount = 0;
};

class CsvReplaceAllDataCommand final : public CsvEditCommand {
   public:
    CsvReplaceAllDataCommand(std::vector<std::vector<std::string>> targetRows, std::size_t targetColCount,
                             bool coalescable = false);

    void Apply(CsvTableModel& model, CsvTableObserver& observer) override;
    void Revert(CsvTableModel& model, CsvTableObserver& observer) override;
    [[nodiscard]] bool AffectsFirstRowOrColumns() const noexcept override;

    [[nodiscard]] bool IsCoalescable() const noexcept;
    [[nodiscard]] bool MatchesSnapshot(const std::vector<std::vector<std::string>>& rows,
                                       std::size_t colCount) const noexcept;

   private:
    std::vector<std::vector<std::string>> m_snapshotRows;
    std::size_t m_snapshotColCount = 0;
    bool m_coalescable = false;
};
