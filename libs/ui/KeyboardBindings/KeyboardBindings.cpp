#include "KeyboardBindings.h"

#include <wx/platinfo.h>
#include <wx/stockitem.h>

#include <utility>

namespace {
constexpr auto kTypeAheadTimeout = std::chrono::seconds(1);
}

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
        case KeyboardOperation::OpenItem:
            id = m_commandIds.open;
            break;
        case KeyboardOperation::OpenParent:
            id = m_commandIds.openParent;
            break;
        case KeyboardOperation::RenameFile:
            id = m_commandIds.rename;
            break;
        case KeyboardOperation::MoveToTrash:
            id = m_commandIds.trash;
            break;
        case KeyboardOperation::PermanentlyDelete:
            id = m_commandIds.permanentDelete;
            break;
        case KeyboardOperation::Cut:
            id = wxID_CUT;
            break;
        case KeyboardOperation::Copy:
            id = wxID_COPY;
            break;
        case KeyboardOperation::Paste:
            id = wxID_PASTE;
            break;
        case KeyboardOperation::Cancel:
            id = wxID_CANCEL;
            break;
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
    const wxAcceleratorEntry entry = GetPrimaryEntry(operation, it->second.id);
    return entry.IsOk() ? entry.ToString() : wxString{};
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

wxAcceleratorEntry KeyboardBindings::GetPrimaryEntry(KeyboardOperation operation, int id) const {
    switch (operation) {
        case KeyboardOperation::OpenItem:
            if (m_isMac && m_fileBrowserkeyboardLayout == FileBrowserKeyboardLayout::LinuxStyle) {
                return {wxACCEL_NORMAL, WXK_RETURN, id};
            }
            return {};
        case KeyboardOperation::OpenParent:
            return {wxACCEL_NORMAL, WXK_BACK, id};
        case KeyboardOperation::RenameFile:
            return {
                wxACCEL_NORMAL,
                m_isMac && m_fileBrowserkeyboardLayout == FileBrowserKeyboardLayout::MacOsStyle ? WXK_RETURN : WXK_F2,
                id};
        case KeyboardOperation::MoveToTrash:
            return {m_isMac ? wxACCEL_CMD : wxACCEL_NORMAL, m_isMac ? WXK_BACK : WXK_DELETE, id};
        case KeyboardOperation::PermanentlyDelete:
            return {m_isMac ? wxACCEL_CMD | wxACCEL_ALT : wxACCEL_SHIFT, m_isMac ? WXK_BACK : WXK_DELETE, id};
        case KeyboardOperation::Cut:
        case KeyboardOperation::Copy:
        case KeyboardOperation::Paste:
            return wxGetStockAccelerator(id);
        case KeyboardOperation::Cancel:
            return {wxACCEL_NORMAL, WXK_ESCAPE, id};
    }
    return {};
}

void KeyboardBindings::UpdateTable() {
    std::vector<wxAcceleratorEntry> entries = m_otherEntries;
    for (const auto& [operation, binding] : m_bindings) {
        if (!binding.enabled) {
            continue;
        }
        const wxAcceleratorEntry entry = GetPrimaryEntry(operation, binding.id);
        if (entry.IsOk()) {
            entries.push_back(entry);
            if (entry.GetFlags() == wxACCEL_NORMAL && entry.GetKeyCode() == WXK_RETURN) {
                entries.emplace_back(wxACCEL_NORMAL, WXK_NUMPAD_ENTER, binding.id);
            }
        }
    }
    m_window.SetAcceleratorTable(
        entries.empty() ? wxAcceleratorTable{} : wxAcceleratorTable(static_cast<int>(entries.size()), entries.data()));
}
