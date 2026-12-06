#pragma once

#include <wx/accel.h>
#include <wx/window.h>

#include <chrono>
#include <map>
#include <optional>
#include <vector>

enum class KeyboardOperation {
    OpenItem,
    OpenParent,
    RenameFile,
    MoveToTrash,
    PermanentlyDelete,
    Cut,
    Copy,
    Paste,
    Cancel
};
enum class FileBrowserKeyboardLayout { MacOsStyle, LinuxStyle };

// Owns the accelerator table of a window for its lifetime. The window must
// outlive this object; pass any other entries needed by the window here.
class KeyboardBindings {
   public:
    explicit KeyboardBindings(wxWindow& window, std::vector<wxAcceleratorEntry> otherEntries = {});
    ~KeyboardBindings();
    KeyboardBindings(const KeyboardBindings&) = delete;
    KeyboardBindings& operator=(const KeyboardBindings&) = delete;

    // Returns the command ID for binding wxEVT_MENU, or wxID_NONE if the
    // operation was already registered.
    int RegisterEvent(KeyboardOperation operation);
    void SetEnabled(KeyboardOperation operation, bool enabled);
    void SetFileBrowserLayout(FileBrowserKeyboardLayout fileBrowserlayout);
    // Returns the primary shortcut for a registered operation, for menu labels.
    [[nodiscard]] wxString GetShortcutText(KeyboardOperation operation) const;

    // Collects text from wxEVT_CHAR. A pause starts a new prefix.
    // Returns nullopt if the key should go to the control's normal handler.
    [[nodiscard]] std::optional<wxString> HandleTypeAheadKey(const wxKeyEvent& event);
    void ResetTypeAhead();

   private:
    struct Binding {
        int id = wxID_NONE;
        bool enabled = true;
    };

    struct CommandIds {
        wxWindowIDRef open{wxWindow::NewControlId()};
        wxWindowIDRef openParent{wxWindow::NewControlId()};
        wxWindowIDRef rename{wxWindow::NewControlId()};
        wxWindowIDRef trash{wxWindow::NewControlId()};
        wxWindowIDRef permanentDelete{wxWindow::NewControlId()};
    };

    void UpdateTable();
    [[nodiscard]] wxAcceleratorEntry GetPrimaryEntry(KeyboardOperation operation, int id) const;

    wxWindow& m_window;
    wxAcceleratorTable m_originalTable;
    std::vector<wxAcceleratorEntry> m_otherEntries;
    CommandIds m_commandIds;
    std::map<KeyboardOperation, Binding> m_bindings;
    wxString m_typeAheadPrefix;
    std::chrono::steady_clock::time_point m_lastTypeAheadKey;
    bool m_isMac;
    FileBrowserKeyboardLayout m_fileBrowserkeyboardLayout = FileBrowserKeyboardLayout::MacOsStyle;
};
