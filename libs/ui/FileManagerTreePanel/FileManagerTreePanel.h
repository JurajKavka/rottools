#pragma once

#include <wx/filename.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "DirectoryScanner.h"
#include "FileTreeViewPanel.h"

/**
 * Filesystem browser and file-management panel built on FileTreeViewPanel.
 * Combines DirectoryScanner, FileManagerBackend, metadata columns (size, modified),
 * and Tree/List layout support without coupling those backends into FileTreeViewPanel.
 */
class FileManagerTreePanel final : public FileTreeViewPanel {
   public:
    static constexpr char kFilterAllFiles[] = "*";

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

    struct Callbacks {
        std::function<void(const wxFileName&)> onFileOpened;
        std::function<void(const wxFileName&)> onDirectoryChanged;
        std::function<void()> onHomeRequested;
        std::function<void()> onCloseRequested;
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
    };

    explicit FileManagerTreePanel(wxWindow* parent, Callbacks callbacks = {},
                                  std::vector<FileTypeFilter> fileTypeFilters = {});
    explicit FileManagerTreePanel(wxWindow* parent, Callbacks callbacks, std::vector<FileTypeFilter> fileTypeFilters,
                                  ManagerOptions options);
    ~FileManagerTreePanel() override;

    [[nodiscard]] static wxString GetTrashName();

    void ListDir(const wxFileName& directory, ScrollBehavior scrollBehavior = ScrollBehavior::ResetToTop);
    void ShowFile(const wxFileName& fileName);
    [[nodiscard]] wxFileName GetCurrentDirectory() const;
    void ReloadCurrentDir();
    [[nodiscard]] bool IsShowingDir(const wxFileName& dir) const;

    [[nodiscard]] bool CanCut() const;
    [[nodiscard]] bool CanCopy() const;
    [[nodiscard]] bool CanPaste() const;
    void Cut();
    void Copy();
    void Paste();

   private:
    enum class ClipboardOp { Cut, Copy };

    DirectoryScanner m_directoryScanner;
    std::uint64_t m_activeScanId = 0;
    std::deque<wxString> m_pendingScanRelDirs;
    std::map<std::uint64_t, wxString> m_scanRelDirById;
    std::map<wxString, std::vector<FileEntry>> m_scannedEntries;
    std::set<wxString> m_expandedRelDirs;

    ScanOptions m_scanOptions;
    std::vector<FileTypeFilter> m_fileTypeFilters;
    int m_fileTypeSelection = 0;
    wxFileName m_currentPath;
    wxFileName m_listedDirectory;
    std::optional<wxString> m_pendingSelectId;
    ScrollBehavior m_scrollBehavior = ScrollBehavior::ResetToTop;
    Callbacks m_hostCallbacks;

    std::vector<wxFileName> m_clipboardFiles;
    std::optional<ClipboardOp> m_clipboardOp;

    void StartDirectoryScan(const wxFileName& directory, ScrollBehavior scrollBehavior,
                            const std::optional<wxString>& selectId);
    void QueueRelativeDirScan(const wxString& relDir);
    void StartNextQueuedScan();
    void RebuildViewItems(const std::optional<wxString>& selectId, ScrollBehavior scrollBehavior);
    void AppendEntriesForDir(const wxString& relDir, std::vector<Item>& outItems) const;
    [[nodiscard]] wxFileName ResolveRelativeDir(const wxString& relDir) const;
    [[nodiscard]] wxFileName ResolveItemId(const wxString& id) const;
    [[nodiscard]] static wxString MakeRelativeId(const wxString& relDir, const wxString& entryName, bool isDirectory);
    [[nodiscard]] bool IsPathCut(const wxFileName& path) const;

    void ApplySelectedFileType();
    void SetShowHiddenFiles(bool showHidden);
    void SetFileTypeSelection(int selection);
    void OpenPath(const wxFileName& path);
    void CopyPathText(const wxFileName& path);
    void SetClipboardPaths(const std::vector<DeletePrompt>& paths, ClipboardOp op);
    void PastePaths(const wxFileName& destination);
    [[nodiscard]] wxFileName PasteDestination(const wxFileName& path) const;
    [[nodiscard]] std::vector<DeletePrompt> GetSelectedDeletePaths() const;
    void BeginCreateFile();
    void CreateFolder();
    void MoveToTrash(const std::vector<DeletePrompt>& paths);
    void PermanentlyDelete(const std::vector<DeletePrompt>& paths);

    void HandleDirectoryScanComplete(DirectoryScannerEvent& event);
    void HandleTreeItemActivated(const wxString& id);
    void HandleTreeItemExpanding(const wxString& id);
    void HandleTreeItemCollapsed(const wxString& id);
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
