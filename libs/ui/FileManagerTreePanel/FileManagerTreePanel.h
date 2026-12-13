#pragma once

#include <wx/filename.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "AsyncFileManager.h"
#include "FileTreeViewPanel.h"

/**
 * Filesystem browser and file-management panel built on FileTreeViewPanel and AsyncFileManager.
 * Supports both FlatList and hierarchical Tree layouts with configurable detail columns
 * (Size, Modified, Created, Attributes), column-header sorting, and non-blocking operations.
 */
class FileManagerTreePanel final : public FileTreeViewPanel {
   public:
    static constexpr char kFilterAllFiles[] = "*";

    struct SharedClipboard {
        enum class Operation { Cut, Copy };
        std::vector<wxFileName> files;
        std::optional<Operation> operation;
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

    struct DirectoryStats {
        std::size_t fileCount = 0;
        std::size_t directoryCount = 0;
        std::uintmax_t totalFileBytes = 0;
        std::size_t selectedCount = 0;
        std::uintmax_t selectedBytes = 0;
    };

    struct Callbacks {
        std::function<void(const wxFileName&)> onFileOpened;
        std::function<void(const wxFileName&)> onDirectoryChanged;
        std::function<void()> onHomeRequested;
        std::function<void()> onCloseRequested;
        std::function<void()> onPaneFocused;
        std::function<void()> onSwitchPaneRequested;
        std::function<void()> onSelectionSummaryChanged;
        std::function<void()> onClipboardChanged;
        std::function<void(LayoutMode)> onLayoutModeChanged;
        std::function<void(const wxFileName&)> onPreviewFileRequested;
        std::function<void(const std::vector<wxFileName>&)> onCalculateSizeRequested;
        std::function<void(const wxFileName&)> onPropertiesRequested;
        std::function<void(AsyncFileManager::JobId, AsyncFileManager::OperationKind, const wxString& selectNameOnDone)>
            onAsyncJobSubmitted;
        std::function<void(const CreateFileError&)> onCreateFileError;
        std::function<std::optional<wxString>(const std::optional<wxString>& previousName)> selectNewFolderName;
        std::function<void(const CreateFolderError&)> onCreateFolderError;
        std::function<bool(const std::vector<DeletePrompt>&)> onConfirmMoveToTrash;
        std::function<bool(const std::vector<DeletePrompt>&)> onConfirmPermanentlyDelete;
        std::function<void(const DeletePrompt&)> onPathDeleted;
        std::function<void(const std::vector<DeleteError>&, DeleteMode)> onDeleteError;
        std::function<void(const std::vector<MoveError>&)> onMoveError;
        std::function<bool(const std::vector<MovePrompt>&)> onBeforeMove;
        std::function<void(const MovePrompt&, const wxFileName& destination)> onPathMoved;
        std::function<void(const std::vector<CopyError>&)> onCopyError;
        std::function<bool(const OverwritePrompt&)> onConfirmOverwrite;
        std::function<void(const wxFileName& destination)> onPathCopied;
        std::function<void(const RenameError&)> onRenameError;
    };

    struct ManagerOptions {
        LayoutMode layout = LayoutMode::Tree;
        bool showMetadataColumns = true;
        bool showCreatedColumn = true;
        bool showAttributesColumn = false;
        bool showCloseInContextMenu = true;
        AsyncFileManager::Manager* sharedManager = nullptr;
        wxEvtHandler* operationEventTarget = nullptr;
        std::shared_ptr<SharedClipboard> sharedClipboard;
    };

    explicit FileManagerTreePanel(wxWindow* parent, Callbacks callbacks = {},
                                  std::vector<FileTypeFilter> fileTypeFilters = {});
    explicit FileManagerTreePanel(wxWindow* parent, Callbacks callbacks, std::vector<FileTypeFilter> fileTypeFilters,
                                  ManagerOptions options);
    ~FileManagerTreePanel() override;

    [[nodiscard]] static wxString GetTrashName();
    [[nodiscard]] static wxString FormatByteSize(std::uintmax_t bytes);
    [[nodiscard]] static wxString FormatUnixTime(const std::optional<std::int64_t>& unixSeconds);
    [[nodiscard]] static wxString FormatAttributes(const AsyncFileManager::DirectoryItem& item);

    void ListDir(const wxFileName& directory, ScrollBehavior scrollBehavior = ScrollBehavior::ResetToTop,
                 const std::optional<wxString>& selectName = std::nullopt);
    void ShowFile(const wxFileName& fileName);
    [[nodiscard]] wxFileName GetCurrentDirectory() const;
    void ReloadCurrentDir(const std::optional<wxString>& selectName = std::nullopt);
    [[nodiscard]] bool IsShowingDir(const wxFileName& dir) const;

    void NavigateUp();
    void NavigateHome();

    void SetShowHiddenFiles(bool showHidden);
    [[nodiscard]] bool IsShowingHiddenFiles() const;

    void SetDetailColumns(bool showMetadata, bool showCreated, bool showAttributes);
    [[nodiscard]] bool IsShowingMetadataColumns() const;
    [[nodiscard]] bool IsShowingCreatedColumn() const;
    [[nodiscard]] bool IsShowingAttributesColumn() const;

    void SetSortOrder(AsyncFileManager::DirectorySortField field, bool ascending);
    [[nodiscard]] AsyncFileManager::DirectorySortField GetSortField() const;
    [[nodiscard]] bool IsSortAscending() const;

    void SetCalculatedDirectorySize(const std::filesystem::path& dirPath, std::uintmax_t bytes);
    void ClearCalculatedDirectorySizes();

    [[nodiscard]] std::vector<wxFileName> GetSelectedPaths() const;
    [[nodiscard]] std::vector<DeletePrompt> GetSelectedDeletePaths() const;
    [[nodiscard]] std::optional<wxFileName> GetActiveItemPath(bool allowParentEntry = false) const;
    [[nodiscard]] std::optional<AsyncFileManager::DirectoryItem> GetActiveItemMetadata() const;
    [[nodiscard]] std::optional<AsyncFileManager::DirectoryItem> GetItemMetadata(const wxFileName& path) const;
    [[nodiscard]] DirectoryStats GetDirectoryStats() const;

    void BeginCreateFile();
    void CreateFolder();
    void BeginRenameSelected();
    void TrashSelected();
    void PermanentlyDeleteSelected();

    [[nodiscard]] bool CanCut() const;
    [[nodiscard]] bool CanCopy() const;
    [[nodiscard]] bool CanPaste() const;
    void Cut();
    void Copy();
    void Paste();
    void RefreshClipboardDimming();

   private:
    enum class ExtraColumnKind {
        Size,
        Modified,
        Created,
        Attributes,
    };

    ManagerOptions m_managerOptions;
    std::unique_ptr<AsyncFileManager::Manager> m_ownedManager;
    AsyncFileManager::Manager* m_manager = nullptr;
    std::shared_ptr<SharedClipboard> m_clipboard;

    AsyncFileManager::JobId m_activeListJobId = 0;
    std::deque<wxString> m_pendingScanRelDirs;
    std::map<AsyncFileManager::JobId, wxString> m_listRelDirByJobId;
    std::map<wxString, std::vector<AsyncFileManager::DirectoryItem>> m_scannedEntries;
    std::map<std::string, std::uintmax_t> m_calculatedDirSizes;
    std::set<wxString> m_expandedRelDirs;
    std::vector<ExtraColumnKind> m_activeExtraColumns;

    AsyncFileManager::DirectoryListOptions m_listOptions;
    std::vector<FileTypeFilter> m_fileTypeFilters;
    int m_fileTypeSelection = 0;
    wxFileName m_currentPath;
    wxFileName m_listedDirectory;
    std::optional<wxString> m_pendingSelectId;
    ScrollBehavior m_scrollBehavior = ScrollBehavior::ResetToTop;
    Callbacks m_hostCallbacks;

    [[nodiscard]] wxEvtHandler* GetMutationEventTarget();
    void NotifySubmittedJob(AsyncFileManager::JobId jobId, AsyncFileManager::OperationKind kind,
                            const wxString& selectName = wxEmptyString);

    void UpdateColumnLayout();
    void UpdateColumnSortTitles();
    [[nodiscard]] wxString BuildColumnTitle(const wxString& baseTitle,
                                            AsyncFileManager::DirectorySortField columnField) const;
    void ResortCachedEntries();
    [[nodiscard]] std::vector<AsyncFileManager::DirectoryItem> SortItemsWithCalculatedSizes(
        const std::vector<AsyncFileManager::DirectoryItem>& items) const;
    [[nodiscard]] static std::string MakeNormalizedPathKey(const std::filesystem::path& path);

    void StartDirectoryScan(const wxFileName& directory, ScrollBehavior scrollBehavior,
                            const std::optional<wxString>& selectId);
    void QueueRelativeDirScan(const wxString& relDir);
    void StartNextQueuedScan();
    void RebuildViewItems(const std::optional<wxString>& selectId, ScrollBehavior scrollBehavior);
    void AppendEntriesForDir(const wxString& relDir, std::vector<Item>& outItems) const;
    [[nodiscard]] wxFileName ResolveRelativeDir(const wxString& relDir) const;
    [[nodiscard]] wxFileName ResolveItemId(const wxString& id) const;
    [[nodiscard]] const AsyncFileManager::DirectoryItem* FindMetadataById(const wxString& id) const;
    [[nodiscard]] static std::pair<wxString, wxString> SplitRelativeId(const wxString& id);
    [[nodiscard]] static wxString MakeRelativeId(const wxString& relDir, const wxString& entryName);
    [[nodiscard]] bool IsPathCut(const wxFileName& path) const;

    void ApplySelectedFileType();
    void SetFileTypeSelection(int selection);
    void OpenPath(const wxFileName& path);
    void CopyPathText(const wxFileName& path);
    void SetClipboardPaths(const std::vector<DeletePrompt>& paths, SharedClipboard::Operation op);
    void PastePaths(const wxFileName& destination);
    [[nodiscard]] wxFileName PasteDestination(const wxFileName& path) const;
    void MoveToTrash(const std::vector<DeletePrompt>& paths);
    void PermanentlyDelete(const std::vector<DeletePrompt>& paths);

    void HandleAsyncPrompt(AsyncFileManagerPromptEvent& event);
    void HandleAsyncCompleted(AsyncFileManagerResultEvent& event);
    void HandleTreeSelectionChanged(const std::vector<wxString>& selectedIds);
    void HandleTreeItemActivated(const wxString& id);
    void HandleTreeItemExpanding(const wxString& id);
    void HandleTreeItemCollapsed(const wxString& id);
    void HandleTreeColumnHeaderClick(unsigned int columnIndex);
    void HandleTreeFocused();
    void HandleTreeTabSwitch();
    void HandleTreeContextMenu(const std::vector<wxString>& selectedIds);
    bool HandleCanRenameItem(const wxString& id) const;
    void HandleTreeItemRenamed(const wxString& id, const wxString& newName);
    void HandlePendingCreateCommitted(const wxString& newName);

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
