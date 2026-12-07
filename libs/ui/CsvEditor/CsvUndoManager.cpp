#include "CsvUndoManager.h"

#include <cstddef>
#include <utility>

#include "CsvEditCommand.h"

CsvUndoManager::CsvUndoManager() = default;
CsvUndoManager::~CsvUndoManager() = default;

CsvCommandOutcome CsvUndoManager::Execute(std::unique_ptr<CsvEditCommand> command, CsvTableModel& model,
                                          CsvTableObserver& observer) {
    if (!command) {
        return {};
    }
    command->Apply(model, observer);
    const CsvCommandOutcome outcome{
        .affectsFirstRowOrColumns = command->AffectsFirstRowOrColumns(),
        .preferredFocusCell = command->PreferredFocusCell(),
    };
    PushExecuted(std::move(command));
    return outcome;
}

void CsvUndoManager::ExecuteOrCoalesceReplaceAll(CsvTableModel& model, CsvTableObserver& observer,
                                                 std::vector<std::vector<std::string>> rows, std::size_t columnCount) {
    const bool canCoalesce =
        m_index > 0 && m_index == m_stack.size() && (!m_savePointIndex.has_value() || *m_savePointIndex != m_index);
    const auto* coalescedCmd =
        canCoalesce ? dynamic_cast<const CsvReplaceAllDataCommand*>(m_stack[m_index - 1].get()) : nullptr;

    if (coalescedCmd != nullptr && coalescedCmd->IsCoalescable()) {
        model.Reset(std::move(rows), columnCount, &observer);
        if (coalescedCmd->MatchesSnapshot(model.Rows(), model.ColumnCount())) {
            m_stack.pop_back();
            --m_index;
        }
        return;
    }

    auto cmd = std::make_unique<CsvReplaceAllDataCommand>(std::move(rows), columnCount, true);
    cmd->Apply(model, observer);
    PushExecuted(std::move(cmd));
}

std::optional<CsvCommandOutcome> CsvUndoManager::Undo(CsvTableModel& model, CsvTableObserver& observer) {
    if (!CanUndo()) {
        return std::nullopt;
    }

    CsvEditCommand& command = *m_stack[m_index - 1];
    command.Revert(model, observer);
    --m_index;
    return CsvCommandOutcome{
        .affectsFirstRowOrColumns = command.AffectsFirstRowOrColumns(),
        .preferredFocusCell = command.PreferredFocusCell(),
    };
}

std::optional<CsvCommandOutcome> CsvUndoManager::Redo(CsvTableModel& model, CsvTableObserver& observer) {
    if (!CanRedo()) {
        return std::nullopt;
    }

    CsvEditCommand& command = *m_stack[m_index];
    command.Apply(model, observer);
    ++m_index;
    return CsvCommandOutcome{
        .affectsFirstRowOrColumns = command.AffectsFirstRowOrColumns(),
        .preferredFocusCell = command.PreferredFocusCell(),
    };
}

bool CsvUndoManager::CanUndo() const noexcept {
    return m_index > 0;
}

bool CsvUndoManager::CanRedo() const noexcept {
    return m_index < m_stack.size();
}

bool CsvUndoManager::HasUnsavedChanges() const noexcept {
    return !m_savePointIndex.has_value() || m_index != *m_savePointIndex;
}

void CsvUndoManager::MarkSaved() noexcept {
    m_savePointIndex = m_index;
}

void CsvUndoManager::Clear() noexcept {
    m_stack.clear();
    m_index = 0;
    m_savePointIndex = 0;
}

void CsvUndoManager::PushExecuted(std::unique_ptr<CsvEditCommand> command) {
    if (m_savePointIndex.has_value() && m_index < *m_savePointIndex) {
        m_savePointIndex.reset();
    }
    m_stack.erase(m_stack.begin() + static_cast<std::ptrdiff_t>(m_index), m_stack.end());
    m_stack.push_back(std::move(command));
    ++m_index;
}
