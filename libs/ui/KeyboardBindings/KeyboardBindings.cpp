#include "KeyboardBindings.h"

#include <wx/platinfo.h>
#include <wx/stockitem.h>

#include <utility>

namespace {
constexpr auto kTypeAheadTimeout = std::chrono::seconds(1);

int StockCommandIdFor(KeyboardOperation operation) noexcept {
    switch (operation) {
        case KeyboardOperation::Cut:
            return wxID_CUT;
        case KeyboardOperation::Copy:
            return wxID_COPY;
        case KeyboardOperation::Paste:
            return wxID_PASTE;
        case KeyboardOperation::Undo:
            return wxID_UNDO;
        case KeyboardOperation::Redo:
            return wxID_REDO;
        case KeyboardOperation::SelectAll:
            return wxID_SELECTALL;
        case KeyboardOperation::ConfirmEdit:
            return wxID_OK;
        case KeyboardOperation::Cancel:
            return wxID_CANCEL;
        case KeyboardOperation::OpenItem:
        case KeyboardOperation::OpenParent:
        case KeyboardOperation::RenameFile:
        case KeyboardOperation::MoveToTrash:
        case KeyboardOperation::PermanentlyDelete:
        case KeyboardOperation::EditCell:
        case KeyboardOperation::ClearSelection:
            return wxID_NONE;
    }
    return wxID_NONE;
}
}  // namespace

KeyboardBindings::KeyboardBindings(wxWindow& window, std::vector<wxAcceleratorEntry> otherEntries)
    : m_window(&window),
      m_originalTable(*window.GetAcceleratorTable()),
      m_otherEntries(std::move(otherEntries)),
      m_isMac(wxPlatformInfo::Get().GetPortId() == wxPORT_OSX) {}

KeyboardBindings::~KeyboardBindings() {
    if (m_window && !m_window->IsBeingDeleted()) {
        m_window->SetAcceleratorTable(m_originalTable);
    }
}

int KeyboardBindings::RegisterEvent(KeyboardOperation operation) {
    if (m_bindings.contains(operation)) {
        return wxID_NONE;
    }

    Binding binding;
    binding.id = StockCommandIdFor(operation);
    if (binding.id == wxID_NONE) {
        binding.ownedId = wxWindow::NewControlId();
        binding.id = binding.ownedId.GetValue();
    }

    const int id = binding.id;
    m_bindings.emplace(operation, binding);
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

void KeyboardBindings::SetEnabled(std::initializer_list<KeyboardOperation> operations, bool enabled) {
    bool changed = false;
    for (const KeyboardOperation operation : operations) {
        const auto it = m_bindings.find(operation);
        if (it != m_bindings.end() && it->second.enabled != enabled) {
            it->second.enabled = enabled;
            changed = true;
        }
    }
    if (changed) {
        UpdateTable();
    }
}

void KeyboardBindings::SetFileBrowserLayout(FileBrowserKeyboardLayout fileBrowserlayout) {
    if (m_fileBrowserkeyboardLayout != fileBrowserlayout) {
        m_fileBrowserkeyboardLayout = fileBrowserlayout;
        UpdateTable();
    }
}

wxString KeyboardBindings::GetShortcutText(KeyboardOperation operation) const {
    const auto it = m_bindings.find(operation);
    if (it == m_bindings.end()) {
        return {};
    }
    const std::vector<wxAcceleratorEntry> entries = GetEntries(operation, it->second.id);
    if (entries.empty() || !entries.front().IsOk()) {
        return {};
    }
    return entries.front().ToString();
}

std::optional<wxString> KeyboardBindings::HandleTypeAheadKey(const wxKeyEvent& event) {
#if wxMAJOR_VERSION > 3 || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION > 3) || \
    (wxMAJOR_VERSION == 3 && wxMINOR_VERSION == 3 && wxRELEASE_NUMBER >= 4)
    const wxUniChar character = event.GetUnicodeChar();
#else
    const wxUniChar character = event.GetUnicodeKey();
#endif
    if (event.HasModifiers() || event.MetaDown() || character < WXK_SPACE ||
        (character >= WXK_DELETE && character < 0xA0)) {
        ResetTypeAhead();
        return std::nullopt;
    }

    const auto now = std::chrono::steady_clock::now();
    if (now - m_lastTypeAheadKey >= kTypeAheadTimeout) {
        ResetTypeAhead();
    }
    // A standalone Space can have a native action. Within a prefix it's text.
    if (character == WXK_SPACE && m_typeAheadPrefix.empty()) {
        return std::nullopt;
    }

    m_typeAheadPrefix += character;
    m_lastTypeAheadKey = now;
    return m_typeAheadPrefix;
}

void KeyboardBindings::ResetTypeAhead() {
    m_typeAheadPrefix.clear();
}

std::vector<wxAcceleratorEntry> KeyboardBindings::GetEntries(KeyboardOperation operation, int id) const {
    switch (operation) {
        case KeyboardOperation::OpenItem:
            if (m_isMac && m_fileBrowserkeyboardLayout == FileBrowserKeyboardLayout::LinuxStyle) {
                return {{wxACCEL_NORMAL, WXK_RETURN, id}};
            }
            return {};
        case KeyboardOperation::OpenParent:
            return {{wxACCEL_NORMAL, WXK_BACK, id}};
        case KeyboardOperation::RenameFile:
            return {
                {wxACCEL_NORMAL,
                 m_isMac && m_fileBrowserkeyboardLayout == FileBrowserKeyboardLayout::MacOsStyle ? WXK_RETURN : WXK_F2,
                 id}};
        case KeyboardOperation::MoveToTrash:
            return {{m_isMac ? wxACCEL_CMD : wxACCEL_NORMAL, m_isMac ? WXK_BACK : WXK_DELETE, id}};
        case KeyboardOperation::PermanentlyDelete:
            return {{m_isMac ? wxACCEL_CMD | wxACCEL_ALT : wxACCEL_SHIFT, m_isMac ? WXK_BACK : WXK_DELETE, id}};
        case KeyboardOperation::Cut:
        case KeyboardOperation::Copy:
        case KeyboardOperation::Paste:
        case KeyboardOperation::Undo:
        case KeyboardOperation::Redo:
        case KeyboardOperation::SelectAll: {
            wxAcceleratorEntry entry = wxGetStockAccelerator(id);
            if (!entry.IsOk()) {
                if (operation == KeyboardOperation::Redo) {
                    entry.Set(wxACCEL_CMD | wxACCEL_SHIFT, 'Z', id);
                } else if (operation == KeyboardOperation::SelectAll) {
                    entry.Set(wxACCEL_CMD, 'A', id);
                }
            }
            if (entry.IsOk()) {
                return {entry};
            }
            return {};
        }
        case KeyboardOperation::ConfirmEdit:
            return {{wxACCEL_CMD, WXK_RETURN, id}};
        case KeyboardOperation::Cancel:
            return {{wxACCEL_NORMAL, WXK_ESCAPE, id}};
        case KeyboardOperation::EditCell:
            return {{wxACCEL_CMD, 'E', id}};
        case KeyboardOperation::ClearSelection:
            if (m_isMac) {
                return {{wxACCEL_NORMAL, WXK_BACK, id}, {wxACCEL_NORMAL, WXK_DELETE, id}};
            }
            return {{wxACCEL_NORMAL, WXK_DELETE, id}, {wxACCEL_NORMAL, WXK_BACK, id}};
    }
    return {};
}

void KeyboardBindings::UpdateTable() {
    if (!m_window || m_window->IsBeingDeleted()) {
        return;
    }

    std::vector<wxAcceleratorEntry> entries = m_otherEntries;
    for (const auto& [operation, binding] : m_bindings) {
        if (!binding.enabled) {
            continue;
        }
        for (const wxAcceleratorEntry& entry : GetEntries(operation, binding.id)) {
            if (entry.IsOk()) {
                entries.push_back(entry);
                if (entry.GetKeyCode() == WXK_RETURN) {
                    entries.emplace_back(entry.GetFlags(), WXK_NUMPAD_ENTER, binding.id);
                }
            }
        }
    }
    m_window->SetAcceleratorTable(
        entries.empty() ? wxAcceleratorTable{} : wxAcceleratorTable(static_cast<int>(entries.size()), entries.data()));
}
