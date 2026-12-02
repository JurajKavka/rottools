#include "KeyboardBindings.h"

#include <wx/platinfo.h>
#include <wx/stockitem.h>

#include <utility>

namespace rottools::ui {
KeyboardBindings::KeyboardBindings(wxWindow& window, std::vector<wxAcceleratorEntry> otherEntries)
    : m_window(window),
      m_originalTable(*window.GetAcceleratorTable()),
      m_otherEntries(std::move(otherEntries)),
      m_isMac(wxPlatformInfo::Get().GetPortId() == wxPORT_OSX) {}

KeyboardBindings::~KeyboardBindings() {
    m_window.SetAcceleratorTable(m_originalTable);
}

int KeyboardBindings::RegisterEvent(KeyboardOperation operation) {
    int id = wxID_NONE;
    switch (operation) {
        case KeyboardOperation::RenameFile: id = m_commandIds.rename; break;
        case KeyboardOperation::MoveToTrash: id = m_commandIds.trash; break;
        case KeyboardOperation::PermanentlyDelete: id = m_commandIds.permanentDelete; break;
        case KeyboardOperation::Cut: id = wxID_CUT; break;
        case KeyboardOperation::Copy: id = wxID_COPY; break;
        case KeyboardOperation::Paste: id = wxID_PASTE; break;
    }
    if (!m_bindings.emplace(operation, Binding{id}).second) {
        return wxID_NONE;
    }
    UpdateTable();
    return id;
}

void KeyboardBindings::SetEnabled(KeyboardOperation operation, bool enabled) {
    const auto it = m_bindings.find(operation);
    if (it != m_bindings.end() && it->second.enabled != enabled) {
        it->second.enabled = enabled;
        UpdateTable();
    }
}

void KeyboardBindings::UpdateTable() {
    std::vector<wxAcceleratorEntry> entries = m_otherEntries;
    for (const auto& [operation, binding] : m_bindings) {
        if (!binding.enabled) {
            continue;
        }
        if (operation == KeyboardOperation::RenameFile) {
            entries.emplace_back(wxACCEL_NORMAL, m_isMac ? WXK_RETURN : WXK_F2, binding.id);
            if (m_isMac) {
                entries.emplace_back(wxACCEL_NORMAL, WXK_NUMPAD_ENTER, binding.id);
            }
        } else if (operation == KeyboardOperation::MoveToTrash) {
            entries.emplace_back(m_isMac ? wxACCEL_CMD : wxACCEL_NORMAL, m_isMac ? WXK_BACK : WXK_DELETE,
                                 binding.id);
        } else if (operation == KeyboardOperation::PermanentlyDelete) {
            entries.emplace_back(m_isMac ? wxACCEL_CMD | wxACCEL_ALT : wxACCEL_SHIFT,
                                 m_isMac ? WXK_BACK : WXK_DELETE, binding.id);
        } else {
            const wxAcceleratorEntry entry = wxGetStockAccelerator(binding.id);
            if (entry.IsOk()) {
                entries.push_back(entry);
            }
        }
    }
    m_window.SetAcceleratorTable(entries.empty() ? wxAcceleratorTable{}
                                                  : wxAcceleratorTable(static_cast<int>(entries.size()), entries.data()));
}
}  // namespace rottools::ui
