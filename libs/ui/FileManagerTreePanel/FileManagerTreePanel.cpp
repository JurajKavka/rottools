#include "FileManagerTreePanel.h"

#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/datetime.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/stockitem.h>
#include <wx/utils.h>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <iterator>
#include <utility>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {

std::filesystem::path StripTrailingPathSeparators(std::filesystem::path path) {
    while (!path.has_filename() && path != path.parent_path()) {
        path = path.parent_path();
    }
    return path;
}

wxFileName FsPathToWxFileName(const std::filesystem::path& path, bool isDirectory) {
    const wxString wxPath = FromFilesystemPath(path);
    if (isDirectory) {
        return wxFileName::DirName(wxPath);
    }
    return wxFileName(wxPath);
}

}  // namespace

FileManagerTreePanel::FileManagerTreePanel(wxWindow* parent, Callbacks callbacks,
                                           std::vector<FileTypeFilter> fileTypeFilters)
    : FileManagerTreePanel(parent, std::move(callbacks), std::move(fileTypeFilters), {}) {}

FileManagerTreePanel::FileManagerTreePanel(wxWindow* parent, Callbacks callbacks,
                                           std::vector<FileTypeFilter> fileTypeFilters, ManagerOptions options)
    : FileTreeViewPanel(parent, {.layout = options.layout,
                                 .showHeader = true,
                                 .compactFolders = false,
                                 .autoExpandAll = false,
                                 .sortItems = false,
                                 .allowInlineRename = true,
                                 .allowMultipleSelection = true,
                                 .nameColumnTitle = _("Name"),
                                 .nameColumnWidth = options.showMetadataColumns ? 220 : wxCOL_WIDTH_DEFAULT,
                                 .extraColumns = {}}),
      m_managerOptions(std::move(options)),
      m_fileTypeFilters(std::move(fileTypeFilters)),
      m_hostCallbacks(std::move(callbacks)) {
    if (m_managerOptions.sharedManager != nullptr) {
        m_manager = m_managerOptions.sharedManager;
    } else {
        m_ownedManager = std::make_unique<AsyncFileManager::Manager>(this);
        m_manager = m_ownedManager.get();
    }

    if (m_managerOptions.sharedClipboard) {
        m_clipboard = m_managerOptions.sharedClipboard;
    } else {
        m_clipboard = std::make_shared<SharedClipboard>();
    }

    m_listOptions.sortBy = AsyncFileManager::DirectorySortField::Name;
    m_listOptions.sortAscending = true;
    m_listOptions.directoriesFirst = true;
    m_listOptions.includeSymlinks = true;
    m_listOptions.resolveSymlinkTargets = true;

    UpdateColumnLayout();

    SetViewCallbacks({
        .onMultiSelectionChanged = std::bind_front(&FileManagerTreePanel::HandleTreeSelectionChanged, this),
        .onItemActivated = std::bind_front(&FileManagerTreePanel::HandleTreeItemActivated, this),
        .onContextMenu = std::bind_front(&FileManagerTreePanel::HandleTreeContextMenu, this),
        .onItemExpanding = std::bind_front(&FileManagerTreePanel::HandleTreeItemExpanding, this),
        .onItemCollapsed = std::bind_front(&FileManagerTreePanel::HandleTreeItemCollapsed, this),
        .onColumnHeaderClick = std::bind_front(&FileManagerTreePanel::HandleTreeColumnHeaderClick, this),
        .onFocused = std::bind_front(&FileManagerTreePanel::HandleTreeFocused, this),
        .onTabSwitchPaneRequested = std::bind_front(&FileManagerTreePanel::HandleTreeTabSwitch, this),
        .canRenameItem = std::bind_front(&FileManagerTreePanel::HandleCanRenameItem, this),
        .onItemRenamed = std::bind_front(&FileManagerTreePanel::HandleTreeItemRenamed, this),
        .onPendingItemCommitted = std::bind_front(&FileManagerTreePanel::HandlePendingCreateCommitted, this),
    });

    Bind(wxEVT_ASYNC_FM_PROMPT, &FileManagerTreePanel::HandleAsyncPrompt, this);
    Bind(wxEVT_ASYNC_FM_COMPLETED, &FileManagerTreePanel::HandleAsyncCompleted, this);

    KeyboardBindings& kb = GetKeyboardBindings();
    wxDataViewCtrl* ctrl = GetDataViewCtrl();
    const int openId = kb.RegisterEvent(KeyboardOperation::OpenItem);
    const int openParentId = kb.RegisterEvent(KeyboardOperation::OpenParent);
    const int renameId = kb.RegisterEvent(KeyboardOperation::RenameFile);
    const int trashId = kb.RegisterEvent(KeyboardOperation::MoveToTrash);
    const int permanentDeleteId = kb.RegisterEvent(KeyboardOperation::PermanentlyDelete);
    kb.RegisterEvent(KeyboardOperation::Cut);
    kb.RegisterEvent(KeyboardOperation::Copy);
    kb.RegisterEvent(KeyboardOperation::Paste);
    kb.RegisterEvent(KeyboardOperation::Cancel);

    ctrl->Bind(wxEVT_MENU, &FileManagerTreePanel::HandleKeyboardOpen, this, openId);
    ctrl->Bind(wxEVT_MENU, &FileManagerTreePanel::HandleOpenParentCommand, this, openParentId);
    ctrl->Bind(wxEVT_MENU, &FileManagerTreePanel::HandleRenameCommand, this, renameId);
    ctrl->Bind(wxEVT_MENU, &FileManagerTreePanel::HandleTrashCommand, this, trashId);
    ctrl->Bind(wxEVT_MENU, &FileManagerTreePanel::HandlePermanentDeleteCommand, this, permanentDeleteId);
    ctrl->Bind(wxEVT_MENU, &FileManagerTreePanel::HandleCutCommand, this, wxID_CUT);
    ctrl->Bind(wxEVT_MENU, &FileManagerTreePanel::HandleCopyCommand, this, wxID_COPY);
    ctrl->Bind(wxEVT_MENU, &FileManagerTreePanel::HandlePasteCommand, this, wxID_PASTE);
    ctrl->Bind(wxEVT_MENU, &FileManagerTreePanel::HandleCancelCommand, this, wxID_CANCEL);
    ctrl->Bind(wxEVT_UPDATE_UI, &FileManagerTreePanel::HandleUpdateCutCommand, this, wxID_CUT);
    ctrl->Bind(wxEVT_UPDATE_UI, &FileManagerTreePanel::HandleUpdateCopyCommand, this, wxID_COPY);
    ctrl->Bind(wxEVT_UPDATE_UI, &FileManagerTreePanel::HandleUpdatePasteCommand, this, wxID_PASTE);

    ApplySelectedFileType();
}

FileManagerTreePanel::~FileManagerTreePanel() {
    if (m_manager != nullptr) {
        m_manager->DetachEventTarget(this);
    }
    Unbind(wxEVT_ASYNC_FM_PROMPT, &FileManagerTreePanel::HandleAsyncPrompt, this);
    Unbind(wxEVT_ASYNC_FM_COMPLETED, &FileManagerTreePanel::HandleAsyncCompleted, this);
}

wxString FileManagerTreePanel::GetTrashName() {
#ifdef __WXMSW__
    return _("Recycle Bin");
#else
    return _("Trash");
#endif
}

wxString FileManagerTreePanel::FormatByteSize(std::uintmax_t bytes) {
    if (bytes < 1024ULL) {
        return wxString::Format("%llu B", static_cast<unsigned long long>(bytes));
    }
    if (bytes < 1024ULL * 1024ULL) {
        return wxString::Format("%.1f KB", static_cast<double>(bytes) / 1024.0);
    }
    if (bytes < 1024ULL * 1024ULL * 1024ULL) {
        return wxString::Format("%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
    if (bytes < 1024ULL * 1024ULL * 1024ULL * 1024ULL) {
        return wxString::Format("%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    }
    return wxString::Format("%.2f TB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0 * 1024.0));
}

wxString FileManagerTreePanel::FormatUnixTime(const std::optional<std::int64_t>& unixSeconds) {
    if (!unixSeconds.has_value()) {
        return "--";
    }
    const auto rawTime = static_cast<std::time_t>(*unixSeconds);
    const wxDateTime dt(rawTime);
    if (!dt.IsValid()) {
        return "--";
    }
    return dt.Format("%Y-%m-%d %H:%M");
}

wxString FileManagerTreePanel::FormatAttributes(const AsyncFileManager::DirectoryItem& item) {
#ifndef _WIN32
    if (item.posixMode != 0) {
        wxString modeStr;
        if (item.isSymlink) {
            modeStr += 'l';
        } else if (item.isDirectory) {
            modeStr += 'd';
        } else {
            modeStr += '-';
        }
        modeStr += (item.posixMode & S_IRUSR) != 0 ? 'r' : '-';
        modeStr += (item.posixMode & S_IWUSR) != 0 ? 'w' : '-';
        modeStr += (item.posixMode & S_IXUSR) != 0 ? 'x' : '-';
        modeStr += (item.posixMode & S_IRGRP) != 0 ? 'r' : '-';
        modeStr += (item.posixMode & S_IWGRP) != 0 ? 'w' : '-';
        modeStr += (item.posixMode & S_IXGRP) != 0 ? 'x' : '-';
        modeStr += (item.posixMode & S_IROTH) != 0 ? 'r' : '-';
        modeStr += (item.posixMode & S_IWOTH) != 0 ? 'w' : '-';
        modeStr += (item.posixMode & S_IXOTH) != 0 ? 'x' : '-';
        return modeStr;
    }
#endif
    wxString flags;
    flags += item.isDirectory ? 'd' : '-';
    flags += item.isSymlink ? 'l' : '-';
    flags += item.isReadOnly ? 'r' : 'w';
    flags += item.isHidden ? 'h' : '-';
    return flags;
}

wxEvtHandler* FileManagerTreePanel::GetMutationEventTarget() {
    if (m_managerOptions.operationEventTarget != nullptr) {
        return m_managerOptions.operationEventTarget;
    }
    return this;
}

void FileManagerTreePanel::NotifySubmittedJob(AsyncFileManager::JobId jobId, AsyncFileManager::OperationKind kind,
                                              const wxString& selectName) {
    if (m_hostCallbacks.onAsyncJobSubmitted) {
        m_hostCallbacks.onAsyncJobSubmitted(jobId, kind, selectName);
    }
}

wxString FileManagerTreePanel::BuildColumnTitle(const wxString& baseTitle,
                                                AsyncFileManager::DirectorySortField columnField) const {
    if (m_listOptions.sortBy != columnField) {
        return baseTitle;
    }
    return baseTitle + (m_listOptions.sortAscending ? wxString::FromUTF8(" ▲") : wxString::FromUTF8(" ▼"));
}

void FileManagerTreePanel::UpdateColumnLayout() {
    SetNameColumnTitle(BuildColumnTitle(_("Name"), AsyncFileManager::DirectorySortField::Name));

    m_activeExtraColumns.clear();
    std::vector<ColumnSpec> cols;
    if (m_managerOptions.showMetadataColumns) {
        m_activeExtraColumns.push_back(ExtraColumnKind::Size);
        cols.push_back({.title = BuildColumnTitle(_("Size"), AsyncFileManager::DirectorySortField::Size),
                        .width = 88,
                        .alignment = wxALIGN_RIGHT});

        m_activeExtraColumns.push_back(ExtraColumnKind::Modified);
        cols.push_back({.title = BuildColumnTitle(_("Modified"), AsyncFileManager::DirectorySortField::ModifiedTime),
                        .width = 132,
                        .alignment = wxALIGN_RIGHT});

        if (m_managerOptions.showCreatedColumn) {
            m_activeExtraColumns.push_back(ExtraColumnKind::Created);
            cols.push_back({.title = BuildColumnTitle(_("Created"), AsyncFileManager::DirectorySortField::CreatedTime),
                            .width = 132,
                            .alignment = wxALIGN_RIGHT});
        }

        if (m_managerOptions.showAttributesColumn) {
            m_activeExtraColumns.push_back(ExtraColumnKind::Attributes);
            cols.push_back({.title = _("Attributes"), .width = 92, .alignment = wxALIGN_LEFT});
        }
    }
    SetExtraColumns(std::move(cols));
}

void FileManagerTreePanel::UpdateColumnSortTitles() {
    SetNameColumnTitle(BuildColumnTitle(_("Name"), AsyncFileManager::DirectorySortField::Name));
    for (std::size_t i = 0; i < m_activeExtraColumns.size(); ++i) {
        switch (m_activeExtraColumns[i]) {
            case ExtraColumnKind::Size:
                SetExtraColumnTitle(i, BuildColumnTitle(_("Size"), AsyncFileManager::DirectorySortField::Size));
                break;
            case ExtraColumnKind::Modified:
                SetExtraColumnTitle(
                    i, BuildColumnTitle(_("Modified"), AsyncFileManager::DirectorySortField::ModifiedTime));
                break;
            case ExtraColumnKind::Created:
                SetExtraColumnTitle(i,
                                    BuildColumnTitle(_("Created"), AsyncFileManager::DirectorySortField::CreatedTime));
                break;
            case ExtraColumnKind::Attributes:
                SetExtraColumnTitle(i, _("Attributes"));
                break;
        }
    }
}

std::string FileManagerTreePanel::MakeNormalizedPathKey(const std::filesystem::path& path) {
    const std::filesystem::path normalized = StripTrailingPathSeparators(path).lexically_normal();
    const auto u8 = normalized.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::vector<AsyncFileManager::DirectoryItem> FileManagerTreePanel::SortItemsWithCalculatedSizes(
    const std::vector<AsyncFileManager::DirectoryItem>& items) const {
    if (m_listOptions.sortBy != AsyncFileManager::DirectorySortField::Size || m_calculatedDirSizes.empty()) {
        return AsyncFileManager::Manager::SortDirectoryItems(items, m_listOptions);
    }

    std::vector<AsyncFileManager::DirectoryItem> enriched = items;
    for (AsyncFileManager::DirectoryItem& entry : enriched) {
        if (entry.isDirectory) {
            const auto it = m_calculatedDirSizes.find(MakeNormalizedPathKey(entry.path));
            if (it != m_calculatedDirSizes.end()) {
                entry.size = it->second;
            }
        }
    }
    return AsyncFileManager::Manager::SortDirectoryItems(enriched, m_listOptions);
}

void FileManagerTreePanel::ResortCachedEntries() {
    for (auto& [relDir, entries] : m_scannedEntries) {
        (void)relDir;
        entries = SortItemsWithCalculatedSizes(entries);
    }
}

void FileManagerTreePanel::ListDir(const wxFileName& directory, ScrollBehavior scrollBehavior,
                                   const std::optional<wxString>& selectName) {
    StartDirectoryScan(wxFileName::DirName(directory.GetFullPath()), scrollBehavior, selectName);
}

void FileManagerTreePanel::ShowFile(const wxFileName& fileName) {
    wxFileName absoluteFile(fileName);
    absoluteFile.MakeAbsolute();
    StartDirectoryScan(wxFileName::DirName(absoluteFile.GetPath()), ScrollBehavior::ResetToTop,
                       absoluteFile.GetFullName());
}

wxFileName FileManagerTreePanel::GetCurrentDirectory() const {
    return m_currentPath;
}

void FileManagerTreePanel::ReloadCurrentDir(const std::optional<wxString>& selectName) {
    if (m_currentPath.IsOk() && m_currentPath.DirExists()) {
        StartDirectoryScan(m_currentPath, selectName ? ScrollBehavior::ResetToTop : ScrollBehavior::KeepPosition,
                           selectName);
    }
}

bool FileManagerTreePanel::IsShowingDir(const wxFileName& dir) const {
    return m_currentPath.IsOk() && m_currentPath.SameAs(wxFileName::DirName(dir.GetFullPath()));
}

void FileManagerTreePanel::NavigateUp() {
    if (!m_currentPath.IsOk() || m_currentPath.GetDirCount() == 0) {
        return;
    }
    wxFileName parentPath = m_currentPath;
    parentPath.RemoveLastDir();
    OpenPath(parentPath);
}

void FileManagerTreePanel::NavigateHome() {
    wxFileName homeDir = wxFileName::DirName(wxFileName::GetHomeDir());
    if (homeDir.IsOk() && homeDir.DirExists()) {
        ListDir(homeDir);
    }
}

void FileManagerTreePanel::SetShowHiddenFiles(bool showHidden) {
    if (m_listOptions.showHidden == showHidden) {
        return;
    }
    m_listOptions.showHidden = showHidden;
    if (m_currentPath.IsOk()) {
        ReloadCurrentDir();
    }
}

bool FileManagerTreePanel::IsShowingHiddenFiles() const {
    return m_listOptions.showHidden;
}

void FileManagerTreePanel::SetDetailColumns(bool showMetadata, bool showCreated, bool showAttributes) {
    if (m_managerOptions.showMetadataColumns == showMetadata && m_managerOptions.showCreatedColumn == showCreated &&
        m_managerOptions.showAttributesColumn == showAttributes) {
        return;
    }
    m_managerOptions.showMetadataColumns = showMetadata;
    m_managerOptions.showCreatedColumn = showCreated;
    m_managerOptions.showAttributesColumn = showAttributes;
    UpdateColumnLayout();
    RebuildViewItems(std::nullopt, ScrollBehavior::KeepPosition);
}

bool FileManagerTreePanel::IsShowingMetadataColumns() const {
    return m_managerOptions.showMetadataColumns;
}

bool FileManagerTreePanel::IsShowingCreatedColumn() const {
    return m_managerOptions.showCreatedColumn;
}

bool FileManagerTreePanel::IsShowingAttributesColumn() const {
    return m_managerOptions.showAttributesColumn;
}

void FileManagerTreePanel::SetSortOrder(AsyncFileManager::DirectorySortField field, bool ascending) {
    if (m_listOptions.sortBy == field && m_listOptions.sortAscending == ascending) {
        return;
    }
    m_listOptions.sortBy = field;
    m_listOptions.sortAscending = ascending;
    UpdateColumnSortTitles();
    ResortCachedEntries();
    RebuildViewItems(std::nullopt, ScrollBehavior::KeepPosition);
}

AsyncFileManager::DirectorySortField FileManagerTreePanel::GetSortField() const {
    return m_listOptions.sortBy;
}

bool FileManagerTreePanel::IsSortAscending() const {
    return m_listOptions.sortAscending;
}

void FileManagerTreePanel::SetCalculatedDirectorySize(const std::filesystem::path& dirPath, std::uintmax_t bytes) {
    m_calculatedDirSizes[MakeNormalizedPathKey(dirPath)] = bytes;
    if (m_listOptions.sortBy == AsyncFileManager::DirectorySortField::Size) {
        ResortCachedEntries();
    }
    RebuildViewItems(std::nullopt, ScrollBehavior::KeepPosition);
}

void FileManagerTreePanel::ClearCalculatedDirectorySizes() {
    if (m_calculatedDirSizes.empty()) {
        return;
    }
    m_calculatedDirSizes.clear();
    RebuildViewItems(std::nullopt, ScrollBehavior::KeepPosition);
}

void FileManagerTreePanel::StartDirectoryScan(const wxFileName& directory, ScrollBehavior scrollBehavior,
                                              const std::optional<wxString>& selectId) {
    const bool sameDirectory = IsSameFilePath(m_currentPath, directory);
    if (!sameDirectory) {
        GetKeyboardBindings().ResetTypeAhead();
        m_expandedRelDirs.clear();
    }
    m_currentPath = directory;
    m_scrollBehavior = selectId ? ScrollBehavior::ResetToTop : scrollBehavior;
    m_pendingSelectId = selectId;

    if (m_activeListJobId != 0 && m_manager != nullptr) {
        (void)m_manager->CancelJob(m_activeListJobId);
        m_activeListJobId = 0;
    }
    m_pendingScanRelDirs.clear();
    m_listRelDirByJobId.clear();
    if (!sameDirectory) {
        m_scannedEntries.clear();
    }

    QueueRelativeDirScan(wxEmptyString);
    if (GetLayoutMode() == LayoutMode::Tree) {
        for (const wxString& expandedDir : m_expandedRelDirs) {
            QueueRelativeDirScan(expandedDir);
        }
    }
    StartNextQueuedScan();
}

void FileManagerTreePanel::QueueRelativeDirScan(const wxString& relDir) {
    if (std::ranges::find(m_pendingScanRelDirs, relDir) == m_pendingScanRelDirs.end()) {
        m_pendingScanRelDirs.push_back(relDir);
    }
}

void FileManagerTreePanel::StartNextQueuedScan() {
    if (m_activeListJobId != 0 || m_pendingScanRelDirs.empty() || m_manager == nullptr) {
        return;
    }
    const wxString relDir = m_pendingScanRelDirs.front();
    m_pendingScanRelDirs.pop_front();
    const wxFileName dirToScan = ResolveRelativeDir(relDir);
    if (!dirToScan.IsOk() || !dirToScan.DirExists()) {
        StartNextQueuedScan();
        return;
    }
    m_activeListJobId = m_manager->ListDirectoryAsync(ToFilesystemPath(dirToScan.GetFullPath()), m_listOptions, this);
    m_listRelDirByJobId[m_activeListJobId] = relDir;
}

void FileManagerTreePanel::HandleAsyncPrompt(AsyncFileManagerPromptEvent& event) {
    const AsyncFileManager::PromptInfo& prompt = event.prompt;
    AsyncFileManager::PromptDecision decision;
    decision.action = AsyncFileManager::PromptAction::Abort;

    if (prompt.kind == AsyncFileManager::PromptKind::NameConflict) {
        if (m_hostCallbacks.onConfirmOverwrite) {
            const bool replace = m_hostCallbacks.onConfirmOverwrite(
                {FsPathToWxFileName(prompt.source, prompt.sourceIsDirectory),
                 FsPathToWxFileName(prompt.destination, prompt.destinationIsDirectory)});
            decision.action =
                replace ? AsyncFileManager::PromptAction::Overwrite : AsyncFileManager::PromptAction::Skip;
        } else {
            wxMessageDialog dlg(this,
                                wxString::Format(_("Overwrite existing \"%s\"?"),
                                                 FromFilesystemPath(prompt.destination.filename()).c_str()),
                                _("File Conflict"), wxYES_NO | wxCANCEL | wxICON_QUESTION);
            const int rc = dlg.ShowModal();
            if (rc == wxID_YES) {
                decision.action = AsyncFileManager::PromptAction::Overwrite;
            } else if (rc == wxID_NO) {
                decision.action = AsyncFileManager::PromptAction::Skip;
            } else {
                decision.action = AsyncFileManager::PromptAction::Abort;
            }
        }
    } else if (prompt.kind == AsyncFileManager::PromptKind::TypeMismatchConflict) {
        wxMessageDialog dlg(
            this,
            wxString::Format(_("Cannot replace \"%s\" because a different item type exists.\n\nSkip this item?"),
                             FromFilesystemPath(prompt.destination.filename()).c_str()),
            _("Type Conflict"), wxYES_NO | wxICON_WARNING);
        decision.action = (dlg.ShowModal() == wxID_YES) ? AsyncFileManager::PromptAction::Skip
                                                        : AsyncFileManager::PromptAction::Abort;
    } else if (prompt.kind == AsyncFileManager::PromptKind::TrashUnavailable) {
        wxMessageDialog dlg(
            this,
            wxString::Format(_("%s is unavailable for \"%s\". Delete permanently instead?"), GetTrashName().c_str(),
                             FromFilesystemPath(prompt.source.filename()).c_str()),
            GetTrashName(), wxYES_NO | wxCANCEL | wxICON_WARNING);
        const int rc = dlg.ShowModal();
        if (rc == wxID_YES) {
            decision.action = AsyncFileManager::PromptAction::DeletePermanently;
        } else if (rc == wxID_NO) {
            decision.action = AsyncFileManager::PromptAction::Skip;
        } else {
            decision.action = AsyncFileManager::PromptAction::Abort;
        }
    } else if (prompt.kind == AsyncFileManager::PromptKind::SymlinkUnsupported) {
        wxMessageDialog dlg(
            this,
            wxString::Format(
                _("Symbolic links are not supported at destination for \"%s\".\n\nCopy link target instead?"),
                FromFilesystemPath(prompt.source.filename()).c_str()),
            _("Symbolic Link Unsupported"), wxYES_NO | wxCANCEL | wxICON_QUESTION);
        const int rc = dlg.ShowModal();
        if (rc == wxID_YES) {
            decision.action = AsyncFileManager::PromptAction::CopySymlinkTarget;
        } else if (rc == wxID_NO) {
            decision.action = AsyncFileManager::PromptAction::Skip;
        } else {
            decision.action = AsyncFileManager::PromptAction::Abort;
        }
    } else if (prompt.kind == AsyncFileManager::PromptKind::ItemError) {
        const wxString detail = !prompt.diagnostic.empty() ? wxString::FromUTF8(prompt.diagnostic)
                                                           : wxString::FromUTF8(prompt.error.message());
        wxMessageDialog dlg(this,
                            wxString::Format(_("Error processing \"%s\":\n%s\n\nRetry this item? (Choose No to skip)"),
                                             FromFilesystemPath(prompt.source.filename()).c_str(), detail.c_str()),
                            _("File Operation Error"), wxYES_NO | wxCANCEL | wxICON_ERROR);
        const int rc = dlg.ShowModal();
        if (rc == wxID_YES) {
            decision.action = AsyncFileManager::PromptAction::Retry;
        } else if (rc == wxID_NO) {
            decision.action = AsyncFileManager::PromptAction::Skip;
        } else {
            decision.action = AsyncFileManager::PromptAction::Abort;
        }
    }

    if (m_manager != nullptr) {
        (void)m_manager->ResolvePrompt(prompt.jobId, prompt.promptId, decision);
    }
}

void FileManagerTreePanel::HandleAsyncCompleted(AsyncFileManagerResultEvent& event) {
    if (event.operation == AsyncFileManager::OperationKind::ListDirectory) {
        const auto listIt = m_listRelDirByJobId.find(event.jobId);
        if (listIt == m_listRelDirByJobId.end()) {
            return;
        }
        const wxString relDir = listIt->second;
        m_listRelDirByJobId.erase(listIt);
        if (event.jobId != m_activeListJobId) {
            return;
        }
        m_activeListJobId = 0;

        const wxFileName expectedDir = ResolveRelativeDir(relDir);
        const wxFileName actualDir = wxFileName::DirName(FromFilesystemPath(event.listedDirectory));
        if (!IsSameFilePath(actualDir, expectedDir)) {
            return;
        }

        if (event.Succeeded()) {
            m_scannedEntries[relDir] = SortItemsWithCalculatedSizes(event.directoryItems);
        } else {
            m_scannedEntries[relDir].clear();
        }

        if (relDir.IsEmpty()) {
            m_listedDirectory = m_currentPath;
            if (m_hostCallbacks.onDirectoryChanged) {
                m_hostCallbacks.onDirectoryChanged(m_currentPath);
            }
        }

        if (!m_pendingScanRelDirs.empty()) {
            StartNextQueuedScan();
            return;
        }

        RebuildViewItems(m_pendingSelectId, m_scrollBehavior);
        m_pendingSelectId.reset();
        if (m_hostCallbacks.onSelectionSummaryChanged) {
            m_hostCallbacks.onSelectionSummaryChanged();
        }
        return;
    }

    // Standalone mutation completion handling (used when operationEventTarget == nullptr).
    std::optional<wxString> selectAfterReload;
    switch (event.operation) {
        case AsyncFileManager::OperationKind::CreateFile:
            if (event.Succeeded() && !event.itemResults.empty()) {
                selectAfterReload = FromFilesystemPath(event.itemResults.front().source.filename());
            } else if (!event.Succeeded() && m_hostCallbacks.onCreateFileError && !event.itemResults.empty()) {
                m_hostCallbacks.onCreateFileError(
                    {FromFilesystemPath(event.itemResults.front().source.filename()), event.error});
            }
            break;
        case AsyncFileManager::OperationKind::CreateDirectory:
            if (event.Succeeded() && !event.itemResults.empty()) {
                selectAfterReload = FromFilesystemPath(event.itemResults.front().source.filename());
            } else if (!event.Succeeded() && m_hostCallbacks.onCreateFolderError && !event.itemResults.empty()) {
                m_hostCallbacks.onCreateFolderError(
                    {FromFilesystemPath(event.itemResults.front().source.filename()), event.error});
            }
            break;
        case AsyncFileManager::OperationKind::Rename:
            if (event.Succeeded() && !event.itemResults.empty()) {
                std::error_code relEc;
                const std::filesystem::path relDest = std::filesystem::relative(
                    event.itemResults.front().destination, ToFilesystemPath(m_currentPath.GetFullPath()), relEc);
                if (!relEc && !relDest.empty()) {
                    const auto genericU8 = relDest.generic_u8string();
                    selectAfterReload =
                        wxString::FromUTF8(reinterpret_cast<const char*>(genericU8.data()), genericU8.size());
                } else {
                    selectAfterReload = FromFilesystemPath(event.itemResults.front().destination.filename());
                }
            } else if (!event.Succeeded() && m_hostCallbacks.onRenameError && !event.itemResults.empty()) {
                m_hostCallbacks.onRenameError({FromFilesystemPath(event.itemResults.front().source.filename()),
                                               FromFilesystemPath(event.itemResults.front().destination.filename()),
                                               event.error});
            }
            break;
        case AsyncFileManager::OperationKind::Trash:
        case AsyncFileManager::OperationKind::DeletePermanent: {
            std::vector<DeleteError> errors;
            for (const AsyncFileManager::ItemResult& res : event.itemResults) {
                const wxFileName itemWx(FromFilesystemPath(res.source));
                if (res.Succeeded()) {
                    if (m_hostCallbacks.onPathDeleted) {
                        m_hostCallbacks.onPathDeleted({itemWx, false});
                    }
                } else if (res.outcome == AsyncFileManager::ItemOutcome::Failed) {
                    errors.push_back({itemWx, false, res.error});
                }
            }
            if (!errors.empty() && m_hostCallbacks.onDeleteError) {
                const DeleteMode mode = (event.operation == AsyncFileManager::OperationKind::Trash)
                                            ? DeleteMode::Trash
                                            : DeleteMode::Permanent;
                m_hostCallbacks.onDeleteError(errors, mode);
            }
            break;
        }
        case AsyncFileManager::OperationKind::Move: {
            if (m_clipboard && m_clipboard->operation == SharedClipboard::Operation::Cut && event.Succeeded()) {
                m_clipboard->files.clear();
                m_clipboard->operation.reset();
                if (m_hostCallbacks.onClipboardChanged) {
                    m_hostCallbacks.onClipboardChanged();
                }
            }
            std::vector<MoveError> errors;
            for (const AsyncFileManager::ItemResult& res : event.itemResults) {
                if (res.outcome == AsyncFileManager::ItemOutcome::Failed) {
                    errors.push_back({wxFileName(FromFilesystemPath(res.source)), res.error});
                }
            }
            if (!errors.empty() && m_hostCallbacks.onMoveError) {
                m_hostCallbacks.onMoveError(errors);
            }
            break;
        }
        case AsyncFileManager::OperationKind::Copy: {
            std::vector<CopyError> errors;
            for (const AsyncFileManager::ItemResult& res : event.itemResults) {
                if (res.Succeeded()) {
                    if (m_hostCallbacks.onPathCopied) {
                        m_hostCallbacks.onPathCopied(wxFileName(FromFilesystemPath(res.destination)));
                    }
                } else if (res.outcome == AsyncFileManager::ItemOutcome::Failed) {
                    errors.push_back({wxFileName(FromFilesystemPath(res.source)), res.error});
                }
            }
            if (!errors.empty() && m_hostCallbacks.onCopyError) {
                m_hostCallbacks.onCopyError(errors);
            }
            break;
        }
        default:
            break;
    }

    ReloadCurrentDir(selectAfterReload);
}

void FileManagerTreePanel::RebuildViewItems(const std::optional<wxString>& selectId, ScrollBehavior scrollBehavior) {
    std::vector<Item> items;
    if (m_currentPath.IsOk() && m_currentPath.GetDirCount() > 0) {
        Item parentItem;
        parentItem.id = "..";
        parentItem.relativePath = "..";
        parentItem.label = "..";
        parentItem.icon = ItemIcon::Folder;
        parentItem.isDirectory = false;
        if (!m_activeExtraColumns.empty()) {
            parentItem.extraColumns.assign(m_activeExtraColumns.size(), wxString{});
            parentItem.extraColumns[0] = "<UP>";
        }
        items.push_back(std::move(parentItem));
    }

    AppendEntriesForDir(wxEmptyString, items);
    SetItems(std::move(items), selectId, scrollBehavior);

    if (GetLayoutMode() == LayoutMode::Tree) {
        for (const wxString& expandedDir : m_expandedRelDirs) {
            ExpandItemById(expandedDir);
        }
    }
}

void FileManagerTreePanel::AppendEntriesForDir(const wxString& relDir, std::vector<Item>& outItems) const {
    const auto it = m_scannedEntries.find(relDir);
    if (it == m_scannedEntries.end()) {
        return;
    }

    for (const AsyncFileManager::DirectoryItem& entry : it->second) {
        const wxString entryName = FromFilesystemPath(entry.path.filename());
        const wxString entryId = MakeRelativeId(relDir, entryName);
        const wxFileName absPath = FsPathToWxFileName(entry.path, entry.isDirectory && !entry.isSymlink);

        Item item;
        item.id = entryId;
        item.relativePath = entryId;
        item.label = entryName;
        if (entry.isSymlink) {
            item.primaryStyle.italic = true;
        }
        item.isDirectory = entry.isDirectory;
        item.hasLazyChildren =
            GetLayoutMode() == LayoutMode::Tree && entry.isDirectory && !m_scannedEntries.contains(entryId);
        item.dimRow = IsPathCut(absPath) || entry.isBrokenSymlink;

        if (entry.isDirectory) {
            item.icon = ItemIcon::Folder;
        } else if (IsMarkdownFile(wxFileName(entryName))) {
            item.icon = ItemIcon::MarkdownFile;
        } else {
            item.icon = ItemIcon::DefaultFile;
        }

        if (!m_activeExtraColumns.empty()) {
            item.extraColumns.reserve(m_activeExtraColumns.size());
            for (const ExtraColumnKind colKind : m_activeExtraColumns) {
                switch (colKind) {
                    case ExtraColumnKind::Size: {
                        if (entry.isDirectory) {
                            const auto calcIt = m_calculatedDirSizes.find(MakeNormalizedPathKey(entry.path));
                            if (calcIt != m_calculatedDirSizes.end()) {
                                item.extraColumns.push_back(FormatByteSize(calcIt->second));
                            } else {
                                item.extraColumns.push_back("<DIR>");
                            }
                        } else if (entry.isBrokenSymlink) {
                            item.extraColumns.push_back("<LINK>");
                        } else if (entry.isRegularFile) {
                            item.extraColumns.push_back(FormatByteSize(entry.size));
                        } else {
                            item.extraColumns.push_back("--");
                        }
                        break;
                    }
                    case ExtraColumnKind::Modified:
                        item.extraColumns.push_back(FormatUnixTime(entry.modifiedUnixTime));
                        break;
                    case ExtraColumnKind::Created:
                        item.extraColumns.push_back(FormatUnixTime(entry.createdUnixTime));
                        break;
                    case ExtraColumnKind::Attributes:
                        item.extraColumns.push_back(FormatAttributes(entry));
                        break;
                }
            }
        }
        outItems.push_back(std::move(item));

        if (GetLayoutMode() == LayoutMode::Tree && entry.isDirectory && m_expandedRelDirs.contains(entryId)) {
            AppendEntriesForDir(entryId, outItems);
        }
    }
}

wxFileName FileManagerTreePanel::ResolveRelativeDir(const wxString& relDir) const {
    if (!m_currentPath.IsOk()) {
        return {};
    }
    if (relDir.IsEmpty()) {
        return m_currentPath;
    }
    wxFileName resolved = m_currentPath;
    wxString segment;
    for (const wxUniChar ch : relDir) {
        if (ch == '/' || ch == '\\') {
            if (!segment.IsEmpty()) {
                resolved.AppendDir(segment);
                segment.clear();
            }
        } else {
            segment += ch;
        }
    }
    if (!segment.IsEmpty()) {
        resolved.AppendDir(segment);
    }
    return resolved;
}

wxFileName FileManagerTreePanel::ResolveItemId(const wxString& id) const {
    if (id.IsEmpty() || !m_currentPath.IsOk()) {
        return {};
    }
    if (id == "..") {
        wxFileName parent = m_currentPath;
        if (parent.GetDirCount() > 0) {
            parent.RemoveLastDir();
        }
        return parent;
    }

    if (const AsyncFileManager::DirectoryItem* meta = FindMetadataById(id)) {
        return FsPathToWxFileName(meta->path, meta->isDirectory && !meta->isSymlink);
    }

    const std::filesystem::path fullPath = ToFilesystemPath(m_currentPath.GetFullPath()) / ToFilesystemPath(id);
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(fullPath, ec);
    const wxString fullWx = FromFilesystemPath(fullPath);
    if (!ec && std::filesystem::is_directory(status)) {
        return wxFileName::DirName(fullWx);
    }
    return wxFileName(fullWx);
}

std::pair<wxString, wxString> FileManagerTreePanel::SplitRelativeId(const wxString& id) {
    const int slashPos = id.Find('/', true);
    if (slashPos == wxNOT_FOUND) {
        return {wxEmptyString, id};
    }
    return {id.Left(static_cast<std::size_t>(slashPos)), id.Mid(static_cast<std::size_t>(slashPos) + 1)};
}

const AsyncFileManager::DirectoryItem* FileManagerTreePanel::FindMetadataById(const wxString& id) const {
    if (id.IsEmpty() || id == "..") {
        return nullptr;
    }
    const auto [relDir, entryName] = SplitRelativeId(id);
    const auto dirIt = m_scannedEntries.find(relDir);
    if (dirIt == m_scannedEntries.end()) {
        return nullptr;
    }
    const auto itemIt = std::ranges::find_if(dirIt->second, [&entryName](const AsyncFileManager::DirectoryItem& item) {
        return FromFilesystemPath(item.path.filename()) == entryName;
    });
    return itemIt != dirIt->second.end() ? &(*itemIt) : nullptr;
}

wxString FileManagerTreePanel::MakeRelativeId(const wxString& relDir, const wxString& entryName) {
    return relDir.IsEmpty() ? entryName : (relDir + "/" + entryName);
}

bool FileManagerTreePanel::IsPathCut(const wxFileName& path) const {
    if (!m_clipboard || !m_clipboard->operation || *m_clipboard->operation != SharedClipboard::Operation::Cut ||
        !path.IsOk()) {
        return false;
    }
    return std::ranges::any_of(m_clipboard->files,
                               [&path](const wxFileName& cutPath) { return IsSameFilePath(path, cutPath); });
}

void FileManagerTreePanel::ApplySelectedFileType() {
    m_listOptions.extensions.clear();
    if (m_fileTypeFilters.empty()) {
        return;
    }
    const auto& extensions = m_fileTypeFilters[static_cast<std::size_t>(m_fileTypeSelection)].extensions;
    if (std::ranges::find(extensions, kFilterAllFiles) != extensions.end()) {
        return;
    }
    for (const std::string& extension : extensions) {
        if (!extension.empty()) {
            m_listOptions.extensions.push_back(extension.front() == '.' ? extension : "." + extension);
        }
    }
}

void FileManagerTreePanel::SetFileTypeSelection(int selection) {
    if (selection < 0 || static_cast<std::size_t>(selection) >= m_fileTypeFilters.size()) {
        return;
    }
    m_fileTypeSelection = selection;
    ApplySelectedFileType();
    if (m_currentPath.IsOk()) {
        ListDir(m_currentPath);
    }
}

void FileManagerTreePanel::OpenPath(const wxFileName& path) {
    if (!path.IsOk()) {
        return;
    }
    if (path.FileExists()) {
        if (m_hostCallbacks.onFileOpened) {
            m_hostCallbacks.onFileOpened(path);
        }
    } else if (path.DirExists()) {
        std::optional<wxString> parentSelection;
        if (m_listedDirectory.IsOk() && m_listedDirectory.GetDirCount() > 0) {
            wxFileName parent = m_listedDirectory;
            parent.RemoveLastDir();
            if (IsSameFilePath(parent, path)) {
                parentSelection = GetLastDirectoryName(m_listedDirectory);
            }
        }
        StartDirectoryScan(path, ScrollBehavior::ResetToTop, parentSelection.value_or(wxString("..")));
    }
}

void FileManagerTreePanel::CopyPathText(const wxFileName& path) {
    wxClipboardLocker clipboard;
    if (!clipboard) {
        return;
    }
    wxTheClipboard->SetData(new wxTextDataObject(path.GetFullPath()));
}

void FileManagerTreePanel::SetClipboardPaths(const std::vector<DeletePrompt>& paths, SharedClipboard::Operation op) {
    if (!m_clipboard) {
        return;
    }
    m_clipboard->files.clear();
    m_clipboard->files.reserve(paths.size());
    std::ranges::transform(paths, std::back_inserter(m_clipboard->files),
                           [](const DeletePrompt& item) { return item.path; });
    m_clipboard->operation = op;
    RefreshClipboardDimming();
    if (m_hostCallbacks.onClipboardChanged) {
        m_hostCallbacks.onClipboardChanged();
    }
}

void FileManagerTreePanel::RefreshClipboardDimming() {
    RebuildViewItems(std::nullopt, ScrollBehavior::KeepPosition);
}

bool FileManagerTreePanel::CanCut() const {
    return !GetSelectedDeletePaths().empty();
}

bool FileManagerTreePanel::CanCopy() const {
    return !GetSelectedDeletePaths().empty();
}

bool FileManagerTreePanel::CanPaste() const {
    return m_currentPath.IsOk() && m_currentPath.DirExists() && m_clipboard && !m_clipboard->files.empty() &&
           m_clipboard->operation.has_value();
}

void FileManagerTreePanel::Cut() {
    SetClipboardPaths(GetSelectedDeletePaths(), SharedClipboard::Operation::Cut);
}

void FileManagerTreePanel::Copy() {
    SetClipboardPaths(GetSelectedDeletePaths(), SharedClipboard::Operation::Copy);
}

void FileManagerTreePanel::Paste() {
    const auto ids = GetSelectedIds();
    const wxFileName path = ids.size() == 1 ? ResolveItemId(ids.front()) : wxFileName{};
    PastePaths(PasteDestination(path));
}

wxFileName FileManagerTreePanel::PasteDestination(const wxFileName& path) const {
    if (GetLayoutMode() == LayoutMode::Tree && path.IsOk() && !path.FileExists() && path.DirExists()) {
        return path;
    }
    return m_currentPath;
}

void FileManagerTreePanel::PastePaths(const wxFileName& destination) {
    if (m_manager == nullptr || !destination.IsOk() || !destination.DirExists() || !m_clipboard ||
        m_clipboard->files.empty() || !m_clipboard->operation) {
        return;
    }

    const bool move = (*m_clipboard->operation == SharedClipboard::Operation::Cut);
    std::vector<MovePrompt> prompts;
    std::vector<std::filesystem::path> sources;
    prompts.reserve(m_clipboard->files.size());
    sources.reserve(m_clipboard->files.size());
    for (const auto& path : m_clipboard->files) {
        prompts.push_back({path, !path.FileExists() && path.DirExists(), false});
        sources.push_back(ToFilesystemPath(path.GetFullPath()));
    }
    if (move && m_hostCallbacks.onBeforeMove && !m_hostCallbacks.onBeforeMove(prompts)) {
        return;
    }

    AsyncFileManager::TransferOptions opts;
    opts.conflictPolicy = AsyncFileManager::ConflictPolicy::Ask;
    opts.errorPolicy = AsyncFileManager::ErrorPolicy::Ask;
    opts.symlinkPolicy = AsyncFileManager::SymlinkPolicy::CopyTargetOnUnsupportedFs;

    const std::filesystem::path destinationPath = ToFilesystemPath(destination.GetFullPath());
    wxEvtHandler* target = GetMutationEventTarget();
    if (move) {
        const AsyncFileManager::JobId jobId = m_manager->MoveAsync(sources, destinationPath, opts, target);
        NotifySubmittedJob(jobId, AsyncFileManager::OperationKind::Move);
    } else {
        const AsyncFileManager::JobId jobId = m_manager->CopyAsync(sources, destinationPath, opts, target);
        NotifySubmittedJob(jobId, AsyncFileManager::OperationKind::Copy);
    }
}

std::vector<wxFileName> FileManagerTreePanel::GetSelectedPaths() const {
    const auto deletePrompts = GetSelectedDeletePaths();
    std::vector<wxFileName> result;
    result.reserve(deletePrompts.size());
    std::ranges::transform(deletePrompts, std::back_inserter(result),
                           [](const DeletePrompt& item) { return item.path; });
    return result;
}

std::vector<FileManagerTreePanel::DeletePrompt> FileManagerTreePanel::GetSelectedDeletePaths() const {
    const auto ids = GetSelectedIds();
    std::vector<DeletePrompt> paths;
    paths.reserve(ids.size());
    for (const wxString& id : ids) {
        if (id == "..") {
            continue;
        }
        if (const AsyncFileManager::DirectoryItem* meta = FindMetadataById(id)) {
            const bool isRealDir = meta->isDirectory && !meta->isSymlink;
            paths.push_back({FsPathToWxFileName(meta->path, isRealDir), isRealDir});
            continue;
        }
        const wxFileName resolved = ResolveItemId(id);
        if (resolved.IsOk()) {
            paths.push_back({resolved, !resolved.FileExists() && resolved.DirExists()});
        }
    }
    return paths;
}

std::optional<wxFileName> FileManagerTreePanel::GetActiveItemPath(bool allowParentEntry) const {
    if (const auto current = GetCurrentItemId()) {
        if (allowParentEntry || *current != "..") {
            const wxFileName resolved = ResolveItemId(*current);
            if (resolved.IsOk()) {
                return resolved;
            }
        }
    }
    for (const wxString& id : GetSelectedIds()) {
        if (allowParentEntry || id != "..") {
            const wxFileName resolved = ResolveItemId(id);
            if (resolved.IsOk()) {
                return resolved;
            }
        }
    }
    return std::nullopt;
}

std::optional<AsyncFileManager::DirectoryItem> FileManagerTreePanel::GetActiveItemMetadata() const {
    if (const auto current = GetCurrentItemId()) {
        if (const AsyncFileManager::DirectoryItem* meta = FindMetadataById(*current)) {
            return *meta;
        }
    }
    const std::vector<wxString> selectedIds = GetSelectedIds();
    const auto it =
        std::ranges::find_if(selectedIds, [this](const wxString& id) { return FindMetadataById(id) != nullptr; });
    if (it != selectedIds.end()) {
        if (const AsyncFileManager::DirectoryItem* meta = FindMetadataById(*it)) {
            return *meta;
        }
    }
    return std::nullopt;
}

std::optional<AsyncFileManager::DirectoryItem> FileManagerTreePanel::GetItemMetadata(const wxFileName& path) const {
    if (!path.IsOk()) {
        return std::nullopt;
    }
    const std::string targetKey = MakeNormalizedPathKey(ToFilesystemPath(path.GetFullPath()));
    for (const auto& [relDir, items] : m_scannedEntries) {
        (void)relDir;
        const auto it = std::ranges::find_if(items, [&targetKey](const AsyncFileManager::DirectoryItem& item) {
            return MakeNormalizedPathKey(item.path) == targetKey;
        });
        if (it != items.end()) {
            return *it;
        }
    }
    return std::nullopt;
}

FileManagerTreePanel::DirectoryStats FileManagerTreePanel::GetDirectoryStats() const {
    DirectoryStats stats;
    const auto rootIt = m_scannedEntries.find(wxEmptyString);
    if (rootIt != m_scannedEntries.end()) {
        for (const AsyncFileManager::DirectoryItem& item : rootIt->second) {
            if (item.isDirectory) {
                ++stats.directoryCount;
                const auto calcIt = m_calculatedDirSizes.find(MakeNormalizedPathKey(item.path));
                if (calcIt != m_calculatedDirSizes.end()) {
                    stats.totalFileBytes += calcIt->second;
                }
            } else {
                ++stats.fileCount;
                stats.totalFileBytes += item.size;
            }
        }
    }

    const std::vector<wxString> selectedIds = GetSelectedIds();
    for (const wxString& id : selectedIds) {
        if (id == "..") {
            continue;
        }
        ++stats.selectedCount;
        if (const AsyncFileManager::DirectoryItem* meta = FindMetadataById(id)) {
            if (meta->isDirectory) {
                const auto calcIt = m_calculatedDirSizes.find(MakeNormalizedPathKey(meta->path));
                if (calcIt != m_calculatedDirSizes.end()) {
                    stats.selectedBytes += calcIt->second;
                }
            } else {
                stats.selectedBytes += meta->size;
            }
        }
    }
    return stats;
}

void FileManagerTreePanel::BeginCreateFile() {
    if (!m_currentPath.IsOk() || !m_currentPath.DirExists() || !IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return;
    }
    BeginInlineCreate();
}

void FileManagerTreePanel::CreateFolder() {
    if (m_manager == nullptr || !m_hostCallbacks.selectNewFolderName || !m_currentPath.IsOk() ||
        !m_currentPath.DirExists()) {
        return;
    }
    const std::optional<wxString> name = m_hostCallbacks.selectNewFolderName(std::nullopt);
    if (!name || name->IsEmpty()) {
        return;
    }
    const AsyncFileManager::JobId jobId = m_manager->CreateDirectoryAsync(
        ToFilesystemPath(m_currentPath.GetFullPath()), ToFilesystemPath(*name), GetMutationEventTarget());
    NotifySubmittedJob(jobId, AsyncFileManager::OperationKind::CreateDirectory, *name);
}

void FileManagerTreePanel::BeginRenameSelected() {
    const auto ids = GetSelectedIds();
    if (ids.size() == 1 && HandleCanRenameItem(ids.front())) {
        BeginRenameById(ids.front());
    }
}

void FileManagerTreePanel::TrashSelected() {
    const auto paths = GetSelectedDeletePaths();
    if (!paths.empty()) {
        MoveToTrash(paths);
    }
}

void FileManagerTreePanel::PermanentlyDeleteSelected() {
    const auto paths = GetSelectedDeletePaths();
    if (!paths.empty()) {
        PermanentlyDelete(paths);
    }
}

void FileManagerTreePanel::MoveToTrash(const std::vector<DeletePrompt>& paths) {
    if (m_manager == nullptr || paths.empty() || !m_hostCallbacks.onConfirmMoveToTrash ||
        !m_hostCallbacks.onConfirmMoveToTrash(paths)) {
        return;
    }
    std::vector<std::filesystem::path> sources;
    sources.reserve(paths.size());
    std::ranges::transform(paths, std::back_inserter(sources),
                           [](const DeletePrompt& item) { return ToFilesystemPath(item.path.GetFullPath()); });

    AsyncFileManager::TransferOptions opts;
    opts.errorPolicy = AsyncFileManager::ErrorPolicy::Ask;
    const AsyncFileManager::JobId jobId = m_manager->TrashAsync(sources, opts, GetMutationEventTarget());
    NotifySubmittedJob(jobId, AsyncFileManager::OperationKind::Trash);
}

void FileManagerTreePanel::PermanentlyDelete(const std::vector<DeletePrompt>& paths) {
    if (m_manager == nullptr || paths.empty() || !m_hostCallbacks.onConfirmPermanentlyDelete ||
        !m_hostCallbacks.onConfirmPermanentlyDelete(paths)) {
        return;
    }
    std::vector<std::filesystem::path> sources;
    sources.reserve(paths.size());
    std::ranges::transform(paths, std::back_inserter(sources),
                           [](const DeletePrompt& item) { return ToFilesystemPath(item.path.GetFullPath()); });

    AsyncFileManager::TransferOptions opts;
    opts.errorPolicy = AsyncFileManager::ErrorPolicy::Ask;
    opts.clearReadOnlyOnDelete = true;
    const AsyncFileManager::JobId jobId = m_manager->DeleteAsync(sources, opts, GetMutationEventTarget());
    NotifySubmittedJob(jobId, AsyncFileManager::OperationKind::DeletePermanent);
}

void FileManagerTreePanel::HandleTreeSelectionChanged(const std::vector<wxString>& /*selectedIds*/) {
    if (m_hostCallbacks.onSelectionSummaryChanged) {
        m_hostCallbacks.onSelectionSummaryChanged();
    }
}

void FileManagerTreePanel::HandleTreeItemActivated(const wxString& id) {
    if (!IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return;
    }
    OpenPath(ResolveItemId(id));
}

void FileManagerTreePanel::HandleTreeItemExpanding(const wxString& id) {
    if (GetLayoutMode() != LayoutMode::Tree || id == "..") {
        return;
    }
    m_expandedRelDirs.insert(id);
    if (!m_scannedEntries.contains(id)) {
        QueueRelativeDirScan(id);
        StartNextQueuedScan();
    }
}

void FileManagerTreePanel::HandleTreeItemCollapsed(const wxString& id) {
    m_expandedRelDirs.erase(id);
}

void FileManagerTreePanel::HandleTreeColumnHeaderClick(unsigned int columnIndex) {
    std::optional<AsyncFileManager::DirectorySortField> targetField;
    if (columnIndex == 0) {
        targetField = AsyncFileManager::DirectorySortField::Name;
    } else {
        const std::size_t extraIdx = static_cast<std::size_t>(columnIndex - 1);
        if (extraIdx < m_activeExtraColumns.size()) {
            switch (m_activeExtraColumns[extraIdx]) {
                case ExtraColumnKind::Size:
                    targetField = AsyncFileManager::DirectorySortField::Size;
                    break;
                case ExtraColumnKind::Modified:
                    targetField = AsyncFileManager::DirectorySortField::ModifiedTime;
                    break;
                case ExtraColumnKind::Created:
                    targetField = AsyncFileManager::DirectorySortField::CreatedTime;
                    break;
                case ExtraColumnKind::Attributes:
                    break;
            }
        }
    }

    if (!targetField.has_value()) {
        return;
    }

    bool ascending = true;
    if (m_listOptions.sortBy == *targetField) {
        ascending = !m_listOptions.sortAscending;
    } else if (*targetField != AsyncFileManager::DirectorySortField::Name) {
        ascending = false;
    }
    SetSortOrder(*targetField, ascending);
}

void FileManagerTreePanel::HandleTreeFocused() {
    if (m_hostCallbacks.onPaneFocused) {
        m_hostCallbacks.onPaneFocused();
    }
}

void FileManagerTreePanel::HandleTreeTabSwitch() {
    if (m_hostCallbacks.onSwitchPaneRequested) {
        m_hostCallbacks.onSwitchPaneRequested();
    }
}

bool FileManagerTreePanel::HandleCanRenameItem(const wxString& id) const {
    return id != ".." && IsSameFilePath(m_listedDirectory, m_currentPath);
}

void FileManagerTreePanel::HandleTreeItemRenamed(const wxString& id, const wxString& newName) {
    if (m_manager == nullptr || newName.IsEmpty()) {
        return;
    }
    const wxFileName path = ResolveItemId(id);
    if (!path.IsOk()) {
        return;
    }
    const AsyncFileManager::DirectoryItem* meta = FindMetadataById(id);
    const bool isDir =
        meta != nullptr ? (meta->isDirectory && !meta->isSymlink) : (!path.FileExists() && path.DirExists());
    const MovePrompt source{path, isDir, true};
    if (m_hostCallbacks.onBeforeMove && !m_hostCallbacks.onBeforeMove({source})) {
        return;
    }

    const auto [parentRelDir, oldLeaf] = SplitRelativeId(id);
    (void)oldLeaf;
    const wxString newRelId = MakeRelativeId(parentRelDir, newName);
    if (!m_expandedRelDirs.empty() && id != newRelId) {
        std::set<wxString> updatedExpanded;
        const wxString prefix = id + "/";
        for (const wxString& exp : m_expandedRelDirs) {
            if (exp == id) {
                updatedExpanded.insert(newRelId);
            } else if (exp.StartsWith(prefix)) {
                updatedExpanded.insert(newRelId + "/" + exp.Mid(prefix.length()));
            } else {
                updatedExpanded.insert(exp);
            }
        }
        m_expandedRelDirs = std::move(updatedExpanded);
    }

    const AsyncFileManager::JobId jobId = m_manager->RenameAsync(ToFilesystemPath(path.GetFullPath()),
                                                                 ToFilesystemPath(newName), GetMutationEventTarget());
    NotifySubmittedJob(jobId, AsyncFileManager::OperationKind::Rename, newRelId);
}

void FileManagerTreePanel::HandlePendingCreateCommitted(const wxString& newName) {
    if (m_manager == nullptr || newName.IsEmpty() || !m_currentPath.IsOk()) {
        return;
    }
    const AsyncFileManager::JobId jobId = m_manager->CreateEmptyFileAsync(
        ToFilesystemPath(m_currentPath.GetFullPath()), ToFilesystemPath(newName), GetMutationEventTarget());
    NotifySubmittedJob(jobId, AsyncFileManager::OperationKind::CreateFile, newName);
}

void FileManagerTreePanel::HandleTreeContextMenu(const std::vector<wxString>& selectedIds) {
    wxMenu menu;
    int closeId = wxID_NONE;
    if (m_managerOptions.showCloseInContextMenu && m_hostCallbacks.onCloseRequested) {
        wxMenuItem* closeItem = rottools::ui::PrependCloseMenuItem(menu);
        closeItem->SetItemLabel(_("Close Browser"));
        closeId = closeItem->GetId();
        menu.AppendSeparator();
    }

    int openId = wxID_NONE;
    int previewId = wxID_NONE;
    int propertiesId = wxID_NONE;
    int copyPathId = wxID_NONE;
    wxFileName singlePath;
    if (selectedIds.size() == 1 && IsSameFilePath(m_listedDirectory, m_currentPath)) {
        singlePath = ResolveItemId(selectedIds.front());
        if (singlePath.IsOk()) {
            openId = menu.Append(wxID_ANY, _("Open"))->GetId();
            if (singlePath.FileExists() && m_hostCallbacks.onPreviewFileRequested) {
                previewId = menu.Append(wxID_ANY, _("Quick Preview (F3)"))->GetId();
            }
            if (selectedIds.front() != ".." && m_hostCallbacks.onPropertiesRequested) {
                propertiesId = menu.Append(wxID_ANY, _("Properties / Details..."))->GetId();
            }
            copyPathId = menu.Append(wxID_ANY, _("Copy Path"))->GetId();
        }
    }

    int calcSizeId = wxID_NONE;
    const auto deletePaths = GetSelectedDeletePaths();
    std::vector<wxFileName> selectedDirs;
    for (const DeletePrompt& dp : deletePaths) {
        if (dp.isDirectory) {
            selectedDirs.push_back(dp.path);
        }
    }
    if (!selectedDirs.empty() && m_hostCallbacks.onCalculateSizeRequested) {
        calcSizeId = menu.Append(wxID_ANY, _("Calculate Folder Size"))->GetId();
    }

    if (openId != wxID_NONE || calcSizeId != wxID_NONE) {
        menu.AppendSeparator();
    }

    const int newFileId = menu.Append(wxID_ANY, _("New File"))->GetId();
    const int newFolderId = menu.Append(wxID_ANY, _("New Folder"))->GetId();
    menu.Enable(newFolderId, static_cast<bool>(m_hostCallbacks.selectNewFolderName));
    menu.AppendSeparator();

    int renameId = wxID_NONE;
    int trashId = wxID_NONE;
    int deleteId = wxID_NONE;
    int cutId = wxID_NONE;
    int copyId = wxID_NONE;
    if (selectedIds.size() == 1 && HandleCanRenameItem(selectedIds.front())) {
        renameId = menu.Append(wxID_ANY, _("Rename"))->GetId();
    }
    if (!deletePaths.empty()) {
        if (m_hostCallbacks.onConfirmMoveToTrash) {
            trashId = menu.Append(wxID_ANY, wxString::Format(_("Move to %s"), GetTrashName().c_str()))->GetId();
        }
        if (m_hostCallbacks.onConfirmPermanentlyDelete) {
            deleteId = menu.Append(wxID_ANY, _("Delete Permanently"))->GetId();
        }
        const long stockLabelFlags = wxSTOCK_WITH_MNEMONIC | wxSTOCK_WITH_ACCELERATOR;
        copyId = menu.Append(wxID_ANY, wxGetStockLabel(wxID_COPY, stockLabelFlags))->GetId();
        cutId = menu.Append(wxID_ANY, wxGetStockLabel(wxID_CUT, stockLabelFlags))->GetId();
    }
    const int pasteId = menu.Append(wxID_ANY, _("Paste"))->GetId();
    menu.Enable(pasteId, CanPaste());
    menu.AppendSeparator();

    const int treeModeId = menu.AppendRadioItem(wxID_ANY, _("View as Tree"))->GetId();
    const int listModeId = menu.AppendRadioItem(wxID_ANY, _("View as List"))->GetId();
    menu.Check(treeModeId, GetLayoutMode() == LayoutMode::Tree);
    menu.Check(listModeId, GetLayoutMode() == LayoutMode::FlatList);

    const int showCreatedId = menu.AppendCheckItem(wxID_ANY, _("Show Created Date"))->GetId();
    menu.Check(showCreatedId, m_managerOptions.showCreatedColumn);
    menu.Enable(showCreatedId, m_managerOptions.showMetadataColumns);

    const int showAttrsId = menu.AppendCheckItem(wxID_ANY, _("Show Attributes"))->GetId();
    menu.Check(showAttrsId, m_managerOptions.showAttributesColumn);
    menu.Enable(showAttrsId, m_managerOptions.showMetadataColumns);

    const int showHiddenId = menu.AppendCheckItem(wxID_ANY, _("Show Hidden Files"))->GetId();
    menu.Check(showHiddenId, m_listOptions.showHidden);

    std::vector<int> fileTypeIds;
    if (!m_fileTypeFilters.empty()) {
        auto* fileTypeMenu = new wxMenu();
        for (std::size_t index = 0; index < m_fileTypeFilters.size(); ++index) {
            wxMenuItem* item = fileTypeMenu->AppendRadioItem(wxID_ANY, m_fileTypeFilters[index].label);
            fileTypeIds.push_back(item->GetId());
            if (static_cast<int>(index) == m_fileTypeSelection) {
                item->Check(true);
            }
        }
        menu.AppendSubMenu(fileTypeMenu, _("File type"));
    }

    const int homeId = menu.Append(wxID_ANY, _("Home"))->GetId();

    const int choice = ShowPopupMenu(menu);
    if (closeId != wxID_NONE && choice == closeId && m_hostCallbacks.onCloseRequested) {
        m_hostCallbacks.onCloseRequested();
    } else if (openId != wxID_NONE && choice == openId && singlePath.IsOk()) {
        OpenPath(singlePath);
    } else if (previewId != wxID_NONE && choice == previewId && singlePath.IsOk() &&
               m_hostCallbacks.onPreviewFileRequested) {
        m_hostCallbacks.onPreviewFileRequested(singlePath);
    } else if (propertiesId != wxID_NONE && choice == propertiesId && singlePath.IsOk() &&
               m_hostCallbacks.onPropertiesRequested) {
        m_hostCallbacks.onPropertiesRequested(singlePath);
    } else if (calcSizeId != wxID_NONE && choice == calcSizeId && m_hostCallbacks.onCalculateSizeRequested) {
        m_hostCallbacks.onCalculateSizeRequested(selectedDirs);
    } else if (copyPathId != wxID_NONE && choice == copyPathId && singlePath.IsOk()) {
        CopyPathText(singlePath);
    } else if (choice == newFileId) {
        BeginCreateFile();
    } else if (choice == newFolderId) {
        CreateFolder();
    } else if (renameId != wxID_NONE && choice == renameId && selectedIds.size() == 1) {
        BeginRenameById(selectedIds.front());
    } else if (cutId != wxID_NONE && choice == cutId) {
        SetClipboardPaths(deletePaths, SharedClipboard::Operation::Cut);
    } else if (copyId != wxID_NONE && choice == copyId) {
        SetClipboardPaths(deletePaths, SharedClipboard::Operation::Copy);
    } else if (choice == pasteId) {
        PastePaths(PasteDestination(singlePath));
    } else if (trashId != wxID_NONE && choice == trashId) {
        MoveToTrash(deletePaths);
    } else if (deleteId != wxID_NONE && choice == deleteId) {
        PermanentlyDelete(deletePaths);
    } else if (choice == treeModeId) {
        if (GetLayoutMode() != LayoutMode::Tree) {
            SetLayoutMode(LayoutMode::Tree);
            ReloadCurrentDir();
            if (m_hostCallbacks.onLayoutModeChanged) {
                m_hostCallbacks.onLayoutModeChanged(LayoutMode::Tree);
            }
        }
    } else if (choice == listModeId) {
        if (GetLayoutMode() != LayoutMode::FlatList) {
            SetLayoutMode(LayoutMode::FlatList);
            ReloadCurrentDir();
            if (m_hostCallbacks.onLayoutModeChanged) {
                m_hostCallbacks.onLayoutModeChanged(LayoutMode::FlatList);
            }
        }
    } else if (choice == showCreatedId) {
        SetDetailColumns(m_managerOptions.showMetadataColumns, !m_managerOptions.showCreatedColumn,
                         m_managerOptions.showAttributesColumn);
    } else if (choice == showAttrsId) {
        SetDetailColumns(m_managerOptions.showMetadataColumns, m_managerOptions.showCreatedColumn,
                         !m_managerOptions.showAttributesColumn);
    } else if (choice == showHiddenId) {
        SetShowHiddenFiles(!m_listOptions.showHidden);
    } else if (const auto it = std::ranges::find(fileTypeIds, choice); it != fileTypeIds.end()) {
        SetFileTypeSelection(static_cast<int>(it - fileTypeIds.begin()));
    } else if (choice == homeId) {
        if (m_hostCallbacks.onHomeRequested) {
            m_hostCallbacks.onHomeRequested();
        } else {
            NavigateHome();
        }
    }
}

void FileManagerTreePanel::HandleKeyboardOpen(wxCommandEvent&) {
    if (IsEditingName()) {
        return;
    }
    const auto focused = GetFocusedId();
    if (focused) {
        OpenPath(ResolveItemId(*focused));
    }
}

void FileManagerTreePanel::HandleOpenParentCommand(wxCommandEvent&) {
    if (!HasFindFocus() || !IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return;
    }
    NavigateUp();
}

void FileManagerTreePanel::HandleRenameCommand(wxCommandEvent& event) {
    if (IsEditingName() || !ContainsFocus(GetDataViewCtrl())) {
        event.Skip();
        return;
    }
    BeginRenameSelected();
}

void FileManagerTreePanel::HandleTrashCommand(wxCommandEvent& event) {
    HandleDeleteCommand(DeleteMode::Trash, event);
}

void FileManagerTreePanel::HandlePermanentDeleteCommand(wxCommandEvent& event) {
    HandleDeleteCommand(DeleteMode::Permanent, event);
}

void FileManagerTreePanel::HandleDeleteCommand(DeleteMode mode, wxCommandEvent& event) {
    const bool canConfirm = (mode == DeleteMode::Trash && m_hostCallbacks.onConfirmMoveToTrash) ||
                            (mode == DeleteMode::Permanent && m_hostCallbacks.onConfirmPermanentlyDelete);
    if (!IsEditingName() && ContainsFocus(GetDataViewCtrl()) && canConfirm &&
        IsSameFilePath(m_listedDirectory, m_currentPath)) {
        const auto paths = GetSelectedDeletePaths();
        if (!paths.empty()) {
            if (mode == DeleteMode::Trash) {
                MoveToTrash(paths);
            } else {
                PermanentlyDelete(paths);
            }
            return;
        }
    }
    event.Skip();
}

void FileManagerTreePanel::HandleCutCommand(wxCommandEvent&) {
    Cut();
}

void FileManagerTreePanel::HandleCopyCommand(wxCommandEvent&) {
    Copy();
}

void FileManagerTreePanel::HandlePasteCommand(wxCommandEvent&) {
    Paste();
}

void FileManagerTreePanel::HandleCancelCommand(wxCommandEvent& event) {
    if (m_clipboard && m_clipboard->operation && *m_clipboard->operation == SharedClipboard::Operation::Cut) {
        m_clipboard->files.clear();
        m_clipboard->operation.reset();
        RefreshClipboardDimming();
        if (m_hostCallbacks.onClipboardChanged) {
            m_hostCallbacks.onClipboardChanged();
        }
        return;
    }
    event.Skip();
}

void FileManagerTreePanel::HandleUpdateCutCommand(wxUpdateUIEvent& event) {
    event.Enable(CanCut());
}

void FileManagerTreePanel::HandleUpdateCopyCommand(wxUpdateUIEvent& event) {
    event.Enable(CanCopy());
}

void FileManagerTreePanel::HandleUpdatePasteCommand(wxUpdateUIEvent& event) {
    event.Enable(CanPaste());
}
