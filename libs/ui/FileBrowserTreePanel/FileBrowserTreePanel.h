#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "DirectoryScanner.h"
#include "FileBrowserTreePanelWx.h"
#include "FileManagerClipboard.h"
#include "HelperFunctions.h"
#include "KeyboardBindings.h"

class FileBrowserTreePanel : public FileBrowserTreePanelWx {
   public:
    static constexpr char kFilterAllFiles[] = "*";

    struct FileTypeFilter {
        wxString label;
        std::vector<std::string> extensions;
    };

    using FileOpenedCallback = std::function<void(const wxFileName&)>;
    using DirectoryChangedCallback = std::function<void(const wxFileName&)>;
    using ActionRequestedCallback = std::function<void()>;
    using SelectNewFolderNameCallback =
        std::function<std::optional<wxString>(const std::optional<wxString>& previousName)>;

    struct DeletePrompt {
        wxFileName path;
        bool isDirectory = false;
    };
    enum class DeleteMode { Trash, Permanent };
    using ConfirmDeleteCallback = std::function<bool(const std::vector<DeletePrompt>&)>;
    using PathDeletedCallback = std::function<void(const DeletePrompt&)>;

    struct CreateFileError {
        wxString name;
        std::error_code error;
    };
    using CreateFileErrorCallback = std::function<void(const CreateFileError&)>;

    struct CreateFolderError {
        wxString name;
        std::error_code error;
    };
    using CreateFolderErrorCallback = std::function<void(const CreateFolderError&)>;

    struct DeleteError {
        wxFileName path;
        bool isDirectory = false;
        std::error_code error;
    };
    using DeleteErrorCallback = std::function<void(const std::vector<DeleteError>&, DeleteMode)>;

    struct MoveError {
        wxFileName path;
        std::error_code error;
    };
    using MoveErrorCallback = std::function<void(const std::vector<MoveError>&)>;

    struct CopyError {
        wxFileName path;
        std::error_code error;
    };
    using CopyErrorCallback = std::function<void(const std::vector<CopyError>&)>;

    struct RenameError {
        wxString oldName;
        wxString newName;
        std::error_code error;
    };
    using RenameErrorCallback = std::function<void(const RenameError&)>;

    struct OverwritePrompt {
        wxFileName source;
        wxFileName destination;
    };
    using ConfirmOverwriteCallback = std::function<bool(const OverwritePrompt&)>;
    using PathCopiedCallback = std::function<void(const wxFileName& destination)>;

    struct MovePrompt {
        wxFileName path;
        bool isDirectory = false;
        bool isRename = false;
    };
    using BeforeMoveCallback = std::function<bool(const std::vector<MovePrompt>&)>;
    using PathMovedCallback = std::function<void(const MovePrompt&, const wxFileName& destination)>;

    struct Callbacks {
        FileOpenedCallback onFileOpened;
        DirectoryChangedCallback onDirectoryChanged;
        ActionRequestedCallback onHomeRequested;
        ActionRequestedCallback onCloseRequested;
        /** Reports a failed file creation so the host can present the error. */
        CreateFileErrorCallback onCreateFileError;
        /** Returning nullopt cancels creation. previousName is nullopt on the first prompt. */
        SelectNewFolderNameCallback selectNewFolderName;
        /** Reports a failed folder creation so the host can present the error. */
        CreateFolderErrorCallback onCreateFolderError;
        /** The host confirms each move to Trash; false or an omitted callback cancels it. */
        ConfirmDeleteCallback onConfirmMoveToTrash;
        /** The host confirms each permanent removal; false or an omitted callback cancels it. */
        ConfirmDeleteCallback onConfirmPermanentlyDelete;
        /** Called for each file or directory moved to Trash or completely deleted. */
        PathDeletedCallback onPathDeleted;
        /** Reports all failed removals together so the host can present one error. */
        DeleteErrorCallback onDeleteError;
        /** Reports all failed moves together so the host can present one error. */
        MoveErrorCallback onMoveError;
        /** Called before a rename or a batch of paste moves. False cancels the operation. */
        BeforeMoveCallback onBeforeMove;
        /** Reports successful moves and renames with the full destination path, using directory form for folders. */
        PathMovedCallback onPathMoved;
        /** Reports all failed copies together so the host can present one error. */
        CopyErrorCallback onCopyError;
        /** Confirms replacing a regular file during copy or move. False skips it; omission refuses replacement. */
        ConfirmOverwriteCallback onConfirmOverwrite;
        /** Reports a successful copy, allowing the host to reload an open destination. */
        PathCopiedCallback onPathCopied;
        /** Reports a failed rename so the host can present the error. */
        RenameErrorCallback onRenameError;
    };

    /**
     * @param fileTypeFilter File type choices in context menu order. Each choice has a
     *        label and case-insensitive extensions (with or without a leading
     *        dot). The first choice is selected initially. An empty collection
     *        omits the File type submenu and shows all ordinary files. Use
     *        kFilterAllFiles for an explicit unfiltered choice.
     */
    explicit FileBrowserTreePanel(wxWindow* parent, Callbacks callbacks = {},
                                  std::vector<FileTypeFilter> fileTypeFilter = {});
    ~FileBrowserTreePanel();

    [[nodiscard]] static wxString GetTrashName();

    /**
     * @brief Lists a directory in the tree.
     *
     * @param fileName Directory to list
     * @param scrollBehavior KeepPosition holds the scroll when re-listing the
     *        same directory (a live reload); the default starts at the top, as
     *        navigating to a new directory should.
     */
    void ListDir(const wxFileName& fileName, ScrollBehavior scrollBehavior = ScrollBehavior::ResetToTop);
    /** List the containing directory and select the given file when the scan completes. */
    void ShowFile(const wxFileName& fileName);
    [[nodiscard]] wxFileName GetCurrentDirectory() const;
    void SetKeyboardLayout(FileBrowserKeyboardLayout fileBrowserlayout);
    /// Returns true if the browser handled Open or kept an inline edit active.
    [[nodiscard]] bool HandleOpenMenuCommand();
    void HandleUpdateOpenMenuItem(wxUpdateUIEvent& event);
    void ReloadCurrentDir();
    bool IsShowingDir(const wxFileName& dir) const;
    [[nodiscard]] bool HasFindFocus() const;
    /// Selects the next matching name in the current listing.
    [[nodiscard]] bool FindName(const wxString& text, const TextSearchOptions& options = {});
    void FocusTree();
    [[nodiscard]] bool CanCut() const;
    [[nodiscard]] bool CanCopy() const;
    [[nodiscard]] bool CanPaste() const;
    void Cut();
    void Copy();
    void Paste();

   private:
    struct RequestedSelection {
        wxString name;
        bool directoryOnly = false;
    };

    DirectoryScanner m_directoryScanner;
    std::uint64_t m_scanRequestId = 0;
    std::uint64_t m_treeGeneration = 0;
    ScanOptions m_scanOptions;
    std::vector<FileTypeFilter> m_fileTypeFilters;
    int m_fileTypeSelection = 0;
    wxFileName m_currentPath;
    wxFileName m_listedDirectory;
    wxDataViewItem m_pendingNewFileItem;
    std::optional<RequestedSelection> m_requestedSelection;
    std::vector<wxString> m_savedSelectionTexts;
    /// Text of the row at the top of the viewport, saved so a KeepPosition
    /// re-list can scroll back to it (item handles do not survive the rebuild)
    wxString m_savedTopItemText;
    /// Behavior for the scan in flight, applied when its results arrive
    ScrollBehavior m_scrollBehavior = ScrollBehavior::ResetToTop;

    Callbacks m_callbacks;
    KeyboardBindings m_keyboardBindings;
    bool m_editingName = false;

    void ListDirectory(const wxFileName& directory, ScrollBehavior scrollBehavior,
                       std::optional<RequestedSelection> selection);
    void UpdateTree(const std::vector<FileEntry>& entries);
    /// Finds the top-level row with the given text; invalid item if none match
    wxDataViewItem FindChildByText(const wxString& text) const;
    /// Returns the index of the last directory row (or ".." if none), or -1 when empty
    [[nodiscard]] int FindLastDirectoryIndex() const;
    /// Scrolls the tree so the top-level row at @p index is visible
    void ScrollToIndex(int index);
    void SelectSearchMatch(const wxDataViewItem& item);
    /// Resolves a file-browser row, including "..", to its filesystem path.
    [[nodiscard]] wxFileName ResolveItemPath(const wxDataViewItem& item) const;
    [[nodiscard]] bool IsItemCut(const wxDataViewItem& item) const;
    [[nodiscard]] wxFileName GetFocusedSelectionPath() const;
    void OpenPath(const wxFileName& path);
    void CopyPath(const wxFileName& path);
    void SetClipboardPaths(const std::vector<DeletePrompt>& paths, FileManagerClipboard::Operation operation);
    void PastePaths(const wxFileName& destination);
    [[nodiscard]] wxFileName PasteDestination(const wxDataViewItem& row, const wxFileName& path) const;
    void BeginCreateFile();
    void DiscardPendingNewFileItem();
    void CreateFolder();
    [[nodiscard]] bool CanRenameItem(const wxDataViewItem& item) const;
    [[nodiscard]] bool IsEditingName() const;
    void SetNameEditing(bool editing);
    void BeginRename(const wxDataViewItem& item);
    void HandleIdle(wxIdleEvent& event);
    void HandleTreeFocus(wxFocusEvent& event);
    void HandleTreeChar(wxKeyEvent& event);
    void HandleItemStartEditing(wxDataViewEvent& event);
    void HandleItemEditingDone(wxDataViewEvent& event);
    void HandleNameEdited(const wxDataViewItem& item, const wxString& newName);
    void HandleCreateFile(const wxFileName& directory, std::uint64_t generation, const wxDataViewItem& pendingItem,
                          const wxString& newName);
    void HandleRename(const wxFileName& directory, const MovePrompt& source, const wxString& newName);
    [[nodiscard]] std::vector<DeletePrompt> GetSelectedDeletePaths() const;
    void MoveToTrash(const std::vector<DeletePrompt>& paths);
    void PermanentlyDelete(const std::vector<DeletePrompt>& paths);
    void HandleDirectoryScanComplete(DirectoryScannerEvent& event);
    void SetShowHiddenFiles(bool showHiddenFiles);
    void SetFileTypeSelection(int selection);
    void ApplySelectedFileType();
    void HandleItemActivated(wxDataViewEvent& event);
    void HandleKeyboardOpen(wxCommandEvent& event);
    void HandleOpenParentCommand(wxCommandEvent& event);
    void HandleItemContextMenu(wxDataViewEvent& event);
    void HandleTrashCommand(wxCommandEvent& event);
    void HandlePermanentDeleteCommand(wxCommandEvent& event);
    void HandleDeleteCommand(DeleteMode mode, wxCommandEvent& event);
    void HandleRenameCommand(wxCommandEvent& event);
    void HandleCutCommand(wxCommandEvent& event);
    void HandleCopyCommand(wxCommandEvent& event);
    void HandlePasteCommand(wxCommandEvent& event);
    void HandleCancelCommand(wxCommandEvent& event);
    void HandleUpdateCutCommand(wxUpdateUIEvent& event);
    void HandleUpdateCopyCommand(wxUpdateUIEvent& event);
    void HandleUpdatePasteCommand(wxUpdateUIEvent& event);
    void ShowBrowserContextMenu(const wxDataViewItem& row, const wxFileName& path,
                                const std::vector<DeletePrompt>& deletePaths);
};
