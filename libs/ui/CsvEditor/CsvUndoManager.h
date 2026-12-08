#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "CsvTableModel.h"

class CsvEditCommand;

struct CsvCommandOutcome {
    bool affectsFirstRowOrColumns = false;
    CsvCellCoord preferredFocusCell{0, 0};
};

class CsvUndoManager final {
   public:
    CsvUndoManager();
    ~CsvUndoManager();

    CsvUndoManager(const CsvUndoManager&) = delete;
    CsvUndoManager& operator=(const CsvUndoManager&) = delete;

    CsvCommandOutcome Execute(std::unique_ptr<CsvEditCommand> command, CsvTableModel& model,
                              CsvTableObserver& observer);
    void ExecuteOrCoalesceReplaceAll(CsvTableModel& model, CsvTableObserver& observer,
                                     std::vector<std::vector<std::string>> rows, std::size_t columnCount);

    [[nodiscard]] std::optional<CsvCommandOutcome> Undo(CsvTableModel& model, CsvTableObserver& observer);
    [[nodiscard]] std::optional<CsvCommandOutcome> Redo(CsvTableModel& model, CsvTableObserver& observer);

    [[nodiscard]] bool CanUndo() const noexcept;
    [[nodiscard]] bool CanRedo() const noexcept;
    [[nodiscard]] bool HasUnsavedChanges() const noexcept;

    void MarkSaved() noexcept;
    void Clear() noexcept;

   private:
    void PushExecuted(std::unique_ptr<CsvEditCommand> command);

    std::vector<std::unique_ptr<CsvEditCommand>> m_stack;
    std::size_t m_index = 0;
    std::optional<std::size_t> m_savePointIndex = 0;
};
