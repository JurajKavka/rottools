#include "KeyboardBindings.h"

#include <wx/platinfo.h>
#include <wx/stockitem.h>

#include <utility>

namespace rottools::ui {
KeyboardBindings::KeyboardBindings(wxWindow& window, std::vector<wxAcceleratorEntry> otherEntries)
    : m_window(window),
      m_originalTable(*window.GetAcceleratorTable()),
      m_otherEntries(std::move(otherEntries)),
      m_renameId(wxWindow::NewControlId()),
      m_isMac(wxPlatformInfo::Get().GetPortId() == wxPORT_OSX) {}

KeyboardBindings::~KeyboardBindings() {
    m_window.SetAcceleratorTable(m_originalTable);
}

int KeyboardBindings::RegisterEvent(KeyboardOperation operation) {
    int id = wxID_NONE;
    switch (operation) {
        case KeyboardOperation::RenameFile: id = m_renameId; break;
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
