#pragma once

#include <wx/bmpbndl.h>
#include <wx/filename.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "AsyncFileManager.h"
#include "FileManagerClipboard.h"
#include "FileTreeViewPanel.h"

/**
 * Filesystem browser and file-management panel built on FileTreeViewPanel and
 * backed asynchronously by a host-injected AsyncFileManager::Manager.
 */
class FileManagerTreePanel final : public FileTreeViewPanel {
   public:
    static constexpr char kFilterAllFiles[] = "*";

    enum class ViewMode {
        FlatList,
        Tree,
    };

    struct FileTypeFilter {
        wxString label;
        std::vector<std::string> extensions;
    };

    struct DeletePrompt {
        wxFileName path;
        bool isDirectory = false;
    };

    enum class DeleteMode { Trash, Permanent };

    struct CreateFileError {
        wxString name;
        std::error_code error;
    };

    struct CreateFolderError {
        wxString name;
        std::error_code error;
    };

    struct DeleteError {
        wxFileName path;
        bool isDirectory = false;
        std::error_code error;
    };

    struct MoveError {
        wxFileName path;
        std::error_code error;
    };

    struct CopyError {
        wxFileName path;
        std::error_code error;
    };

    struct DirectoryListError {
        wxFileName directory;
        std::error_code error;
    };

    struct RenameError {
        wxString oldName;
        wxString newName;
        std::error_code error;
    };

    struct OverwritePrompt {
        wxFileName source;
        wxFileName destination;
    };

    struct MovePrompt {
        wxFileName path;
        bool isDirectory = false;
        bool isRename = false;
    };

    struct Callbacks {
        std::function<void(const wxFileName&)> onFileOpened;
        std::function<void(const wxFileName&)> onDirectoryChanged;
        /** Reports a failed directory listing so the host can present the error. */
        std::function<void(const DirectoryListError&)> onDirectoryListError;
        std::function<void()> onHomeRequested;
        std::function<void()> onCloseRequested;
        /** Returning nullopt cancels creation. */
        std::function<std::optional<wxString>(const std::optional<wxString>& previousName)> selectNewFileName;
        /** Reports a failed async file creation so the host can present the error. */
        std::function<void(const CreateFileError&)> onCreateFileError;
        /** Returning nullopt cancels creation. */
        std::function<std::optional<wxString>(const std::optional<wxString>& previousName)> selectNewFolderName;
        /** Reports a failed async folder creation so the host can present the error. */
        std::function<void(const CreateFolderError&)> onCreateFolderError;
        /** Confirms moving items to Trash; false or omission cancels. */
        std::function<bool(const std::vector<DeletePrompt>&)> onConfirmMoveToTrash;
        /** Confirms permanent deletion; false or omission cancels. */
        std::function<bool(const std::vector<DeletePrompt>&)> onConfirmPermanentlyDelete;
        /** Called for each path deleted or moved to Trash. */
        std::function<void(const DeletePrompt&)> onPathDeleted;
        /** Reports failed deletions/trash moves together. */
        std::function<void(const std::vector<DeleteError>&, DeleteMode)> onDeleteError;
        /** Reports failed moves together. */
        std::function<void(const std::vector<MoveError>&)> onMoveError;
        /** Called synchronously before starting a rename or paste move; false cancels. */
        std::function<bool(const std::vector<MovePrompt>&)> onBeforeMove;
        /** Reports successful moves and renames with the destination path. */
        std::function<void(const MovePrompt&, const wxFileName& destination)> onPathMoved;
        /** Reports failed copies together. */
        std::function<void(const std::vector<CopyError>&)> onCopyError;
        /** Confirms overwriting an existing regular file when onPrompt is not set. */
        std::function<bool(const OverwritePrompt&)> onConfirmOverwrite;
        /** Reports a successful copy with its destination path. */
        std::function<void(const wxFileName& destination)> onPathCopied;
        /** Reports a failed rename. */
        std::function<void(const RenameError&)> onRenameError;

        /** Optional rich AsyncFileManager job lifecycle callbacks. */
        std::function<void(AsyncFileManager::JobId, AsyncFileManager::OperationKind)> onJobStarted;
        std::function<void(const AsyncFileManager::TransferProgress&)> onJobProgress;
        std::function<void(const AsyncFileManagerResultEvent&)> onJobCompleted;
        /**
         * Optional handler for AsyncFileManager interactive prompts (conflicts, trash unavailable,
         * item errors). Return a PromptDecision to resolve immediately, or std::nullopt if the host
         * will call Manager::ResolvePrompt() asynchronously later. When omitted, NameConflict bridges
         * to onConfirmOverwrite and TrashUnavailable resolves safely without deleting permanently.
         */
        std::function<std::optional<AsyncFileManager::PromptDecision>(const AsyncFileManager::PromptInfo&)> onPrompt;
    };

    struct ManagerOptions {
        ViewMode viewMode = ViewMode::FlatList;
        bool showMetadataColumns = false;
        bool allowViewModeSwitch = true;
        bool showHiddenFiles = false;
        int fileTypeSelection = 0;
    };

    /** @p fileManager must outlive this panel. */
    explicit FileManagerTreePanel(wxWindow* parent, AsyncFileManager::Manager& fileManager, Callbacks callbacks = {},
                                  std::vector<FileTypeFilter> fileTypeFilters = {});
    /** @p fileManager must outlive this panel. */
    explicit FileManagerTreePanel(wxWindow* parent, AsyncFileManager::Manager& fileManager, Callbacks callbacks,
                                  std::vector<FileTypeFilter> fileTypeFilters, ManagerOptions options);
    ~FileManagerTreePanel() override;

    [[nodiscard]] static wxString GetTrashName();

    void ListDir(const wxFileName& directory, ScrollBehavior scrollBehavior = ScrollBehavior::ResetToTop);
    void ShowFile(const wxFileName& fileName);
    [[nodiscard]] wxFileName GetCurrentDirectory() const;
    void ReloadCurrentDir();
    void RefreshFile(const wxFileName& filePath);
    [[nodiscard]] bool IsShowingDir(const wxFileName& dir) const;

    void SetViewMode(ViewMode mode);
    [[nodiscard]] ViewMode GetViewMode() const;
    [[nodiscard]] bool GetShowMetadataColumns() const;
    [[nodiscard]] bool HasActiveMutationJobs() const;
    [[nodiscard]] bool GetShowHiddenFiles() const;
    [[nodiscard]] int GetFileTypeSelection() const;

    /// Returns true if the browser handled Open or kept an inline edit active (macOS File -> Open hook).
    [[nodiscard]] bool HandleOpenMenuCommand();
    void HandleUpdateOpenMenuItem(wxUpdateUIEvent& event);

    [[nodiscard]] bool CanCut() const;
    [[nodiscard]] bool CanCopy() const;
    [[nodiscard]] bool CanPaste() const;
    void Cut();
    void Copy();
    void Paste();

   private:
    struct PendingListJob {
        wxString relDir;
        wxFileName directory;
        std::uint64_t generation = 0;
        bool reportNotFoundError = true;
    };

    struct PendingMutationJob {
        AsyncFileManager::OperationKind operation = AsyncFileManager::OperationKind::Copy;
        wxFileName targetDirectory;
        wxString createdName;
        wxString expandRelDir;
        std::vector<DeletePrompt> deletePrompts;
        DeleteMode deleteMode = DeleteMode::Trash;
        std::vector<MovePrompt> movePrompts;
        std::vector<wxFileName> sourcePaths;
        wxString renameRelDir;
        wxString renameOldName;
        wxString renameNewName;
    };

    struct ResolvedEntry {
        wxFileName path;
        bool isDirectory = false;
        bool isParentNav = false;
    };

    struct CachedItem {
        std::filesystem::path path;
        bool isDirectory = false;
    };

    struct BuildContext {
        std::vector<wxFileName> cutPaths;
        std::chrono::system_clock::time_point sysNow;
        std::filesystem::file_time_type fileNow;
    };

    AsyncFileManager::Manager& m_fileManager;
    ViewMode m_viewMode = ViewMode::FlatList;
    bool m_showMetadataColumns = false;
    bool m_allowViewModeSwitch = true;
    wxBitmapBundle m_folderIcon;
    wxBitmapBundle m_markdownIcon;

    std::uint64_t m_listingGeneration = 0;
    std::map<AsyncFileManager::JobId, PendingListJob> m_listJobs;
    std::map<AsyncFileManager::JobId, PendingMutationJob> m_mutationJobs;

    std::map<wxString, std::vector<AsyncFileManager::DirectoryItem>> m_scannedEntries;
    std::map<wxString, CachedItem> m_itemById;
    std::set<wxString> m_expandedRelDirs;

    AsyncFileManager::DirectoryListOptions m_listOptions;
    std::vector<FileTypeFilter> m_fileTypeFilters;
    int m_fileTypeSelection = 0;
    wxFileName m_currentPath;
    wxFileName m_listedDirectory;
    std::optional<wxString> m_pendingSelectId;
    ScrollBehavior m_scrollBehavior = ScrollBehavior::ResetToTop;
    Callbacks m_hostCallbacks;

    void StartDirectoryScan(const wxFileName& directory, ScrollBehavior scrollBehavior,
                            const std::optional<wxString>& selectId);
    void CancelActiveListJobs();
    void LaunchListDirectory(const wxString& relDir, std::uint64_t generation, bool reportNotFoundError = true);
    void PruneExpandedSubtree(const wxFileName& directory);
    void RemapExpandedSubtree(const wxString& oldRelDir, const wxString& newRelDir, const wxFileName& oldPath);
    void RebuildViewTree(const std::optional<wxString>& selectId, ScrollBehavior scrollBehavior);
    [[nodiscard]] std::vector<FileTreeViewNode> BuildChildNodes(const wxString& relDir, const BuildContext& context);
    [[nodiscard]] wxFileName ResolveRelativeDir(const wxString& relDir) const;
    [[nodiscard]] std::optional<ResolvedEntry> ResolveItem(const wxString& id) const;
    [[nodiscard]] wxFileName ResolveCreationDirectory(const wxString& clickedId) const;
    [[nodiscard]] wxFileName ResolvePasteDirectory(const wxString& clickedId) const;
    [[nodiscard]] std::optional<ResolvedEntry> GetFocusedEntry() const;
    [[nodiscard]] static wxString MakeRelativeId(const wxString& relDir, const wxString& entryName);

    void ApplySelectedFileType();
    void SetShowHiddenFiles(bool showHidden);
    void SetFileTypeSelection(int selection);
    void OpenEntry(const ResolvedEntry& entry);
    void OpenPath(const wxFileName& path, bool isDirectory);
    void CopyPathText(const wxFileName& path);
    void SetClipboardPaths(const std::vector<DeletePrompt>& paths, FileManagerClipboard::Operation op);
    void PastePaths(const wxFileName& destination);
    [[nodiscard]] std::vector<DeletePrompt> GetSelectedDeletePaths() const;
    void CreateFileIn(const wxFileName& targetDirectory);
    void CreateFolderIn(const wxFileName& targetDirectory, const wxString& expandRelDir = {});
    void MoveToTrash(const std::vector<DeletePrompt>& paths);
    void PermanentlyDelete(const std::vector<DeletePrompt>& paths);
    void HandleListCompleted(const PendingListJob& job, const AsyncFileManagerResultEvent& event);
    void HandleMutationCompleted(const PendingMutationJob& job, const AsyncFileManagerResultEvent& event);

    void HandleAsyncJobStarted(AsyncFileManagerJobEvent& event);
    void HandleAsyncJobProgress(AsyncFileManagerProgressEvent& event);
    void HandleAsyncPrompt(AsyncFileManagerPromptEvent& event);
    void HandleAsyncJobCompleted(AsyncFileManagerResultEvent& event);

    void HandleTreeItemActivated(const wxString& id);
    void HandleTreeItemExpanding(const wxString& id);
    void HandleTreeItemCollapsed(const wxString& id);
    void HandleTreeContextMenu(const wxString& clickedId, const std::vector<wxString>& selectedIds);
    [[nodiscard]] bool HandleCanRenameItem(const wxString& id) const;
    void HandleTreeItemRenamed(const wxString& id, const wxString& newName);
    void HandleEditingStateChanged(bool editing);

    void HandleKeyboardOpen(wxCommandEvent& event);
    void HandleOpenParentCommand(wxCommandEvent& event);
    void HandleRenameCommand(wxCommandEvent& event);
    void HandleTrashCommand(wxCommandEvent& event);
    void HandlePermanentDeleteCommand(wxCommandEvent& event);
    void HandleDeleteCommand(DeleteMode mode, wxCommandEvent& event);
    void HandleCutCommand(wxCommandEvent& event);
    void HandleCopyCommand(wxCommandEvent& event);
    void HandlePasteCommand(wxCommandEvent& event);
    void HandleCancelCommand(wxCommandEvent& event);
    void HandleUpdateCutCommand(wxUpdateUIEvent& event);
    void HandleUpdateCopyCommand(wxUpdateUIEvent& event);
    void HandleUpdatePasteCommand(wxUpdateUIEvent& event);
};
