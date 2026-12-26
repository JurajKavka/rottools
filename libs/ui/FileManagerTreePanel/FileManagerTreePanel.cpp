#include "FileManagerTreePanel.h"

#include <wx/accel.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/datetime.h>
#include <wx/menu.h>
#include <wx/stockitem.h>
#include <wx/utils.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <iterator>
#include <utility>

#include "Icons.h"

namespace {

constexpr auto kParentDirectoryEntry = "..";

std::vector<FileTreeViewPanel::ColumnSpec> BuildColumns(bool showMetadata) {
    if (!showMetadata) {
        return {};
    }
    return {
        {.title = _("Size"), .width = 88, .alignment = wxALIGN_RIGHT},
        {.title = _("Modified"), .width = 140, .alignment = wxALIGN_RIGHT},
    };
}

wxString FromFilesystemPath(const std::filesystem::path& path) {
    const std::u8string utf8 = path.u8string();
    return wxString::FromUTF8(reinterpret_cast<const char*>(utf8.data()), utf8.size());
}

wxFileName ToWxFileName(const std::filesystem::path& path, bool isDirectory) {
    const wxString fullPath = FromFilesystemPath(path);
    if (fullPath.IsEmpty()) {
        return {};
    }
    return isDirectory ? wxFileName::DirName(fullPath) : wxFileName(fullPath);
}

wxFileName ParentDirectoryOf(const wxFileName& path, bool isDirectory) {
    if (!path.IsOk()) {
        return {};
    }
    if (isDirectory) {
        wxFileName parent = wxFileName::DirName(path.GetFullPath());
        if (parent.GetDirCount() > 0) {
            parent.RemoveLastDir();
        }
        return parent;
    }
    return wxFileName::DirName(path.GetPath());
}

bool IsSameOrDescendantDirectory(const wxFileName& candidate, const wxFileName& ancestor) {
    if (!candidate.IsOk() || !ancestor.IsOk()) {
        return false;
    }
    wxFileName current = wxFileName::DirName(candidate.GetFullPath());
    const wxFileName ancestorDir = wxFileName::DirName(ancestor.GetFullPath());
    while (true) {
        if (IsSameFilePath(current, ancestorDir)) {
            return true;
        }
        if (current.GetDirCount() == 0) {
            return false;
        }
        current.RemoveLastDir();
    }
}

bool IsPathWithinDirectory(const wxFileName& path, bool isDirectory, const wxFileName& directory) {
    if (!path.IsOk() || !directory.IsOk()) {
        return false;
    }
    if (isDirectory) {
        return IsSameOrDescendantDirectory(path, directory);
    }
    return IsFileWithinDirectory(path, directory);
}

wxString ReplaceLastRelSegment(const wxString& relDir, const wxString& newName) {
    const int slashPos = relDir.Find('/', true);
    if (slashPos == wxNOT_FOUND) {
        return newName;
    }
    return relDir.Left(static_cast<std::size_t>(slashPos + 1)) + newName;
}

wxString FormatFileSize(std::uintmax_t bytes) {
    if (bytes < 1024) {
        return wxString::Format("%llu B", static_cast<unsigned long long>(bytes));
    }
    if (bytes < 1024ULL * 1024ULL) {
        return wxString::Format("%.1f KB", static_cast<double>(bytes) / 1024.0);
    }
    if (bytes < 1024ULL * 1024ULL * 1024ULL) {
        return wxString::Format("%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
    return wxString::Format("%.1f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
}

wxString FormatModifiedTime(std::filesystem::file_time_type modifiedTime, std::chrono::system_clock::time_point sysNow,
                            std::filesystem::file_time_type fileNow) {
    if (modifiedTime == std::filesystem::file_time_type{}) {
        return {};
    }
    const auto sysTime =
        std::chrono::time_point_cast<std::chrono::system_clock::duration>(modifiedTime - fileNow + sysNow);
    const std::time_t rawTime = std::chrono::system_clock::to_time_t(sysTime);
    const wxDateTime dt(rawTime);
    return dt.IsValid() ? dt.Format("%Y-%m-%d %H:%M") : wxString{};
}

bool IsPathInList(const wxFileName& path, const std::vector<wxFileName>& paths) {
    if (!path.IsOk() || paths.empty()) {
        return false;
    }
    return std::ranges::any_of(paths, [&path](const wxFileName& candidate) { return IsSameFilePath(path, candidate); });
}

std::error_code ResolveEventError(const AsyncFileManagerResultEvent& event) {
    if (event.error) {
        return event.error;
    }
    if (!event.itemResults.empty() && event.itemResults.front().error) {
        return event.itemResults.front().error;
    }
    if (event.errorKind == AsyncFileManager::FileErrorKind::AlreadyExists) {
        return std::make_error_code(std::errc::file_exists);
    }
    if (event.errorKind == AsyncFileManager::FileErrorKind::NotFound) {
        return std::make_error_code(std::errc::no_such_file_or_directory);
    }
    if (event.errorKind == AsyncFileManager::FileErrorKind::PermissionDenied) {
        return std::make_error_code(std::errc::permission_denied);
    }
    if (event.errorKind == AsyncFileManager::FileErrorKind::InvalidArgument ||
        event.errorKind == AsyncFileManager::FileErrorKind::InvalidNameForFilesystem) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    if (event.errorKind == AsyncFileManager::FileErrorKind::TrashUnavailable) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    return std::make_error_code(std::errc::io_error);
}

std::error_code ResolveItemError(const AsyncFileManager::ItemResult& item) {
    if (item.error) {
        return item.error;
    }
    if (item.errorKind == AsyncFileManager::FileErrorKind::AlreadyExists) {
        return std::make_error_code(std::errc::file_exists);
    }
    if (item.errorKind == AsyncFileManager::FileErrorKind::TrashUnavailable) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    if (item.errorKind == AsyncFileManager::FileErrorKind::PermissionDenied) {
        return std::make_error_code(std::errc::permission_denied);
    }
    if (item.errorKind == AsyncFileManager::FileErrorKind::NotFound) {
        return std::make_error_code(std::errc::no_such_file_or_directory);
    }
    return std::make_error_code(std::errc::io_error);
}

bool HasAllowedAction(const AsyncFileManager::PromptInfo& prompt, AsyncFileManager::PromptAction action) {
    return std::ranges::find(prompt.allowedActions, action) != prompt.allowedActions.end();
}

}  // namespace

FileManagerTreePanel::FileManagerTreePanel(wxWindow* parent, AsyncFileManager::Manager& fileManager,
                                           Callbacks callbacks, std::vector<FileTypeFilter> fileTypeFilters)
    : FileManagerTreePanel(parent, fileManager, std::move(callbacks), std::move(fileTypeFilters), {}) {}

FileManagerTreePanel::FileManagerTreePanel(wxWindow* parent, AsyncFileManager::Manager& fileManager,
                                           Callbacks callbacks, std::vector<FileTypeFilter> fileTypeFilters,
                                           ManagerOptions options)
    : FileTreeViewPanel(parent, {.showHeader = options.showMetadataColumns,
                                 .allowInlineRename = true,
                                 .allowMultipleSelection = true,
                                 .nameColumnTitle = _("Name"),
                                 .nameColumnWidth = options.showMetadataColumns ? 240 : wxCOL_WIDTH_DEFAULT,
                                 .extraColumns = BuildColumns(options.showMetadataColumns)}),
      m_fileManager(fileManager),
      m_viewMode(options.viewMode),
      m_showMetadataColumns(options.showMetadataColumns),
      m_allowViewModeSwitch(options.allowViewModeSwitch),
      m_folderIcon(rottools::ui::icons::Folder()),
      m_markdownIcon(rottools::ui::icons::MarkdownFile()),
      m_fileTypeFilters(std::move(fileTypeFilters)),
      m_hostCallbacks(std::move(callbacks)) {
    m_listOptions.showHidden = options.showHiddenFiles;
    m_listOptions.sortBy = AsyncFileManager::DirectorySortField::Name;
    m_listOptions.sortAscending = true;
    m_listOptions.directoriesFirst = true;
    if (options.fileTypeSelection >= 0 &&
        static_cast<std::size_t>(options.fileTypeSelection) < m_fileTypeFilters.size()) {
        m_fileTypeSelection = options.fileTypeSelection;
    }

    SetViewCallbacks({
        .onItemActivated = std::bind_front(&FileManagerTreePanel::HandleTreeItemActivated, this),
        .onContextMenu = std::bind_front(&FileManagerTreePanel::HandleTreeContextMenu, this),
        .onItemExpanding = std::bind_front(&FileManagerTreePanel::HandleTreeItemExpanding, this),
        .onItemCollapsed = std::bind_front(&FileManagerTreePanel::HandleTreeItemCollapsed, this),
        .canRenameItem = std::bind_front(&FileManagerTreePanel::HandleCanRenameItem, this),
        .onItemRenamed = std::bind_front(&FileManagerTreePanel::HandleTreeItemRenamed, this),
        .onEditingStateChanged = std::bind_front(&FileManagerTreePanel::HandleEditingStateChanged, this),
    });

    Bind(wxEVT_ASYNC_FM_STARTED, &FileManagerTreePanel::HandleAsyncJobStarted, this);
    Bind(wxEVT_ASYNC_FM_PROGRESS, &FileManagerTreePanel::HandleAsyncJobProgress, this);
    Bind(wxEVT_ASYNC_FM_PROMPT, &FileManagerTreePanel::HandleAsyncPrompt, this);
    Bind(wxEVT_ASYNC_FM_COMPLETED, &FileManagerTreePanel::HandleAsyncJobCompleted, this);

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
    CancelActiveListJobs();
    m_fileManager.DetachEventTarget(this);
    Unbind(wxEVT_ASYNC_FM_STARTED, &FileManagerTreePanel::HandleAsyncJobStarted, this);
    Unbind(wxEVT_ASYNC_FM_PROGRESS, &FileManagerTreePanel::HandleAsyncJobProgress, this);
    Unbind(wxEVT_ASYNC_FM_PROMPT, &FileManagerTreePanel::HandleAsyncPrompt, this);
    Unbind(wxEVT_ASYNC_FM_COMPLETED, &FileManagerTreePanel::HandleAsyncJobCompleted, this);
}

wxString FileManagerTreePanel::GetTrashName() {
#ifdef __WXMSW__
    return _("Recycle Bin");
#else
    return _("Trash");
#endif
}

void FileManagerTreePanel::ListDir(const wxFileName& directory, ScrollBehavior scrollBehavior) {
    StartDirectoryScan(wxFileName::DirName(directory.GetFullPath()), scrollBehavior, std::nullopt);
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

void FileManagerTreePanel::ReloadCurrentDir() {
    if (m_currentPath.IsOk() && m_currentPath.DirExists()) {
        StartDirectoryScan(m_currentPath, ScrollBehavior::KeepPosition, std::nullopt);
    }
}

void FileManagerTreePanel::RefreshFile(const wxFileName& filePath) {
    if (!m_showMetadataColumns || !filePath.IsOk() || !m_currentPath.IsOk()) {
        return;
    }
    wxFileName absoluteFile(filePath);
    absoluteFile.MakeAbsolute();
    const wxFileName parentDir = wxFileName::DirName(absoluteFile.GetPath());
    if (IsShowingDir(parentDir)) {
        ReloadCurrentDir();
        return;
    }
    if (m_viewMode == ViewMode::Tree) {
        const bool inExpandedDir = std::ranges::any_of(m_expandedRelDirs, [this, &parentDir](const wxString& relDir) {
            return IsSameFilePath(ResolveRelativeDir(relDir), parentDir);
        });
        if (inExpandedDir) {
            ReloadCurrentDir();
        }
    }
}

bool FileManagerTreePanel::IsShowingDir(const wxFileName& dir) const {
    return m_currentPath.IsOk() && m_currentPath.SameAs(wxFileName::DirName(dir.GetFullPath()));
}

void FileManagerTreePanel::SetViewMode(ViewMode mode) {
    if (m_viewMode == mode) {
        return;
    }
    m_viewMode = mode;
    if (m_viewMode == ViewMode::FlatList) {
        m_expandedRelDirs.clear();
    }
    if (m_currentPath.IsOk() && m_currentPath.DirExists()) {
        ReloadCurrentDir();
    }
}

FileManagerTreePanel::ViewMode FileManagerTreePanel::GetViewMode() const {
    return m_viewMode;
}

bool FileManagerTreePanel::GetShowMetadataColumns() const {
    return m_showMetadataColumns;
}

bool FileManagerTreePanel::HasActiveMutationJobs() const {
    return !m_mutationJobs.empty();
}

bool FileManagerTreePanel::GetShowHiddenFiles() const {
    return m_listOptions.showHidden;
}

int FileManagerTreePanel::GetFileTypeSelection() const {
    return m_fileTypeSelection;
}

bool FileManagerTreePanel::HandleOpenMenuCommand() {
    if (!IsMacOsPlatform()) {
        return false;
    }
    if (IsEditingName()) {
        return true;
    }
    const auto entry = GetFocusedEntry();
    if (!entry) {
        return false;
    }
    OpenEntry(*entry);
    return true;
}

void FileManagerTreePanel::HandleUpdateOpenMenuItem(wxUpdateUIEvent& event) {
    if (!IsMacOsPlatform()) {
        event.Skip();
        return;
    }
    const bool isEditing = IsEditingName();
    event.Enable(!isEditing);
    if (!isEditing && GetFocusedEntry().has_value()) {
        event.SetText(_("Open Selected Item") + wxS("\t") + wxGetStockAccelerator(wxID_OPEN).ToString());
    } else {
        event.SetText(wxGetStockLabel(wxID_OPEN, wxSTOCK_WITH_MNEMONIC | wxSTOCK_WITH_ACCELERATOR));
    }
}

void FileManagerTreePanel::CancelActiveListJobs() {
    for (const auto& [jobId, _] : m_listJobs) {
        m_fileManager.CancelJob(jobId);
    }
    m_listJobs.clear();
}

void FileManagerTreePanel::StartDirectoryScan(const wxFileName& directory, ScrollBehavior scrollBehavior,
                                              const std::optional<wxString>& selectId) {
    const bool sameDirectory = IsSameFilePath(m_currentPath, directory);
    if (!sameDirectory) {
        GetKeyboardBindings().ResetTypeAhead();
        m_expandedRelDirs.clear();
        m_scannedEntries.clear();
        m_itemById.clear();
    } else {
        std::erase_if(m_scannedEntries, [this](const auto& entry) {
            return !entry.first.IsEmpty() && !m_expandedRelDirs.contains(entry.first);
        });
    }
    m_currentPath = directory;
    m_scrollBehavior = selectId ? ScrollBehavior::ResetToTop : scrollBehavior;
    if (selectId || !sameDirectory) {
        m_pendingSelectId = selectId;
    }

    CancelActiveListJobs();
    ++m_listingGeneration;

    LaunchListDirectory(wxEmptyString, m_listingGeneration, true);
    if (m_viewMode == ViewMode::Tree) {
        for (const wxString& expandedDir : m_expandedRelDirs) {
            LaunchListDirectory(expandedDir, m_listingGeneration, false);
        }
    }
}

void FileManagerTreePanel::LaunchListDirectory(const wxString& relDir, std::uint64_t generation,
                                               bool reportNotFoundError) {
    const wxFileName dirToScan = ResolveRelativeDir(relDir);
    if (!dirToScan.IsOk()) {
        return;
    }
    const AsyncFileManager::JobId jobId =
        m_fileManager.ListDirectoryAsync(ToFilesystemPath(dirToScan.GetFullPath()), m_listOptions, this);
    m_listJobs.emplace(jobId, PendingListJob{.relDir = relDir,
                                             .directory = dirToScan,
                                             .generation = generation,
                                             .reportNotFoundError = reportNotFoundError});
}

void FileManagerTreePanel::PruneExpandedSubtree(const wxFileName& directory) {
    if (!directory.IsOk()) {
        return;
    }
    std::erase_if(m_expandedRelDirs, [this, &directory](const wxString& relDir) {
        return IsSameOrDescendantDirectory(ResolveRelativeDir(relDir), directory);
    });
    std::erase_if(m_scannedEntries, [this, &directory](const auto& entry) {
        return !entry.first.IsEmpty() && IsSameOrDescendantDirectory(ResolveRelativeDir(entry.first), directory);
    });
}

void FileManagerTreePanel::RemapExpandedSubtree(const wxString& oldRelDir, const wxString& newRelDir,
                                                const wxFileName& oldPath) {
    if (oldRelDir.IsEmpty() || newRelDir.IsEmpty() || !IsSameFilePath(ResolveRelativeDir(oldRelDir), oldPath)) {
        PruneExpandedSubtree(oldPath);
        return;
    }

    const wxString oldPrefix = oldRelDir + "/";
    const wxString newPrefix = newRelDir + "/";
    std::set<wxString> updatedExpanded;
    for (const wxString& relDir : m_expandedRelDirs) {
        if (relDir == oldRelDir) {
            updatedExpanded.insert(newRelDir);
        } else if (relDir.StartsWith(oldPrefix)) {
            updatedExpanded.insert(newPrefix + relDir.Mid(oldPrefix.length()));
        } else {
            updatedExpanded.insert(relDir);
        }
    }
    m_expandedRelDirs = std::move(updatedExpanded);

    std::erase_if(m_scannedEntries, [&oldRelDir, &oldPrefix](const auto& entry) {
        return entry.first == oldRelDir || entry.first.StartsWith(oldPrefix);
    });
}

void FileManagerTreePanel::RebuildViewTree(const std::optional<wxString>& selectId, ScrollBehavior scrollBehavior) {
    m_itemById.clear();

    BuildContext context;
    if (const auto clipboard = FileManagerClipboard::GetFiles();
        clipboard && clipboard->operation == FileManagerClipboard::Operation::Cut) {
        context.cutPaths = clipboard->files;
    }
    if (m_showMetadataColumns) {
        context.sysNow = std::chrono::system_clock::now();
        context.fileNow = std::filesystem::file_time_type::clock::now();
    }

    std::vector<FileTreeViewNode> rootNodes;
    FileTreeViewNode parentNode;
    parentNode.id = kParentDirectoryEntry;
    parentNode.label = kParentDirectoryEntry;
    parentNode.icon = m_folderIcon;
    parentNode.isContainer = false;
    parentNode.searchable = false;
    if (m_showMetadataColumns) {
        parentNode.extraColumns = {"--", wxEmptyString};
    }
    rootNodes.push_back(std::move(parentNode));

    std::vector<FileTreeViewNode> rootChildren = BuildChildNodes(wxEmptyString, context);
    rootNodes.reserve(rootNodes.size() + rootChildren.size());
    rootNodes.insert(rootNodes.end(), std::make_move_iterator(rootChildren.begin()),
                     std::make_move_iterator(rootChildren.end()));

    SetTree(std::move(rootNodes), selectId, scrollBehavior);

    if (m_viewMode == ViewMode::Tree) {
        for (const wxString& expandedDir : m_expandedRelDirs) {
            ExpandItemById(expandedDir);
        }
    }
}

std::vector<FileTreeViewNode> FileManagerTreePanel::BuildChildNodes(const wxString& relDir,
                                                                    const BuildContext& context) {
    std::vector<FileTreeViewNode> nodes;
    const auto it = m_scannedEntries.find(relDir);
    if (it == m_scannedEntries.end()) {
        return nodes;
    }

    nodes.reserve(it->second.size());
    for (const AsyncFileManager::DirectoryItem& entry : it->second) {
        const wxString entryName = FromFilesystemPath(entry.path.filename());
        const wxString entryId = MakeRelativeId(relDir, entryName);
        m_itemById.emplace(entryId, CachedItem{.path = entry.path, .isDirectory = entry.isDirectory});

        FileTreeViewNode node;
        node.id = entryId;
        node.label = entryName;
        node.isContainer = (m_viewMode == ViewMode::Tree) && entry.isDirectory;
        const bool isScannedContainer = node.isContainer && m_scannedEntries.contains(entryId);
        node.hasLazyChildren = node.isContainer && !isScannedContainer;
        node.disabled =
            !context.cutPaths.empty() && IsPathInList(ToWxFileName(entry.path, entry.isDirectory), context.cutPaths);
        node.searchable = true;

        if (entry.isDirectory) {
            node.icon = m_folderIcon;
        } else if (IsMarkdownFile(wxFileName(entryName))) {
            node.icon = m_markdownIcon;
        }

        if (m_showMetadataColumns) {
            const wxString sizeStr = entry.isDirectory ? wxString("--") : FormatFileSize(entry.size);
            node.extraColumns = {sizeStr, FormatModifiedTime(entry.modifiedTime, context.sysNow, context.fileNow)};
        }

        if (isScannedContainer) {
            node.children = BuildChildNodes(entryId, context);
        }
        nodes.push_back(std::move(node));
    }
    return nodes;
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

std::optional<FileManagerTreePanel::ResolvedEntry> FileManagerTreePanel::ResolveItem(const wxString& id) const {
    if (id.IsEmpty() || !m_currentPath.IsOk()) {
        return std::nullopt;
    }
    if (id == kParentDirectoryEntry) {
        wxFileName parent = m_currentPath;
        if (parent.GetDirCount() > 0) {
            parent.RemoveLastDir();
        }
        return ResolvedEntry{.path = parent, .isDirectory = true, .isParentNav = true};
    }

    const auto it = m_itemById.find(id);
    if (it == m_itemById.end()) {
        return std::nullopt;
    }
    const CachedItem& item = it->second;
    const wxFileName wxPath = ToWxFileName(item.path, item.isDirectory);
    if (!wxPath.IsOk()) {
        return std::nullopt;
    }
    return ResolvedEntry{.path = wxPath, .isDirectory = item.isDirectory, .isParentNav = false};
}

wxFileName FileManagerTreePanel::ResolveCreationDirectory(const wxString& clickedId) const {
    if (m_viewMode == ViewMode::FlatList || clickedId.IsEmpty() || clickedId == kParentDirectoryEntry) {
        return m_currentPath;
    }
    const auto resolved = ResolveItem(clickedId);
    if (!resolved || resolved->isParentNav) {
        return m_currentPath;
    }
    const wxFileName parent = ParentDirectoryOf(resolved->path, resolved->isDirectory);
    return parent.IsOk() ? parent : m_currentPath;
}

wxFileName FileManagerTreePanel::ResolvePasteDirectory(const wxString& clickedId) const {
    if (clickedId.IsEmpty() || clickedId == kParentDirectoryEntry) {
        return m_currentPath;
    }
    const auto resolved = ResolveItem(clickedId);
    if (!resolved || resolved->isParentNav) {
        return m_currentPath;
    }
    if (resolved->isDirectory) {
        return resolved->path;
    }
    const wxFileName parent = ParentDirectoryOf(resolved->path, false);
    return parent.IsOk() ? parent : m_currentPath;
}

std::optional<FileManagerTreePanel::ResolvedEntry> FileManagerTreePanel::GetFocusedEntry() const {
    if (!IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return std::nullopt;
    }
    const auto focusedId = GetFocusedId();
    if (!focusedId) {
        return std::nullopt;
    }
    return ResolveItem(*focusedId);
}

wxString FileManagerTreePanel::MakeRelativeId(const wxString& relDir, const wxString& entryName) {
    return relDir.IsEmpty() ? entryName : (relDir + "/" + entryName);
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

void FileManagerTreePanel::SetShowHiddenFiles(bool showHidden) {
    m_listOptions.showHidden = showHidden;
    if (m_currentPath.IsOk()) {
        ListDir(m_currentPath);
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

void FileManagerTreePanel::OpenEntry(const ResolvedEntry& entry) {
    OpenPath(entry.path, entry.isDirectory);
}

void FileManagerTreePanel::OpenPath(const wxFileName& path, bool isDirectory) {
    if (!path.IsOk()) {
        return;
    }
    if (!isDirectory) {
        if (m_hostCallbacks.onFileOpened) {
            m_hostCallbacks.onFileOpened(path);
        }
        return;
    }

    std::optional<wxString> parentSelection;
    if (m_listedDirectory.IsOk() && m_listedDirectory.GetDirCount() > 0) {
        wxFileName parent = m_listedDirectory;
        parent.RemoveLastDir();
        if (IsSameFilePath(parent, path)) {
            parentSelection = GetLastDirectoryName(m_listedDirectory);
        }
    }
    StartDirectoryScan(wxFileName::DirName(path.GetFullPath()), ScrollBehavior::ResetToTop,
                       parentSelection.value_or(wxString(kParentDirectoryEntry)));
}

void FileManagerTreePanel::CopyPathText(const wxFileName& path) {
    wxClipboardLocker clipboard;
    if (!clipboard) {
        return;
    }
    wxTheClipboard->SetData(new wxTextDataObject(path.GetFullPath()));
}

void FileManagerTreePanel::SetClipboardPaths(const std::vector<DeletePrompt>& paths,
                                             FileManagerClipboard::Operation op) {
    std::vector<wxFileName> files;
    files.reserve(paths.size());
    std::ranges::transform(paths, std::back_inserter(files), [](const DeletePrompt& item) { return item.path; });
    if (FileManagerClipboard::Set(files, op)) {
        RebuildViewTree(std::nullopt, ScrollBehavior::KeepPosition);
    }
}

bool FileManagerTreePanel::CanCut() const {
    return !GetSelectedDeletePaths().empty();
}

bool FileManagerTreePanel::CanCopy() const {
    return !GetSelectedDeletePaths().empty();
}

bool FileManagerTreePanel::CanPaste() const {
    return m_currentPath.IsOk() && m_currentPath.DirExists() && FileManagerClipboard::HasFiles();
}

void FileManagerTreePanel::Cut() {
    SetClipboardPaths(GetSelectedDeletePaths(), FileManagerClipboard::Operation::Cut);
}

void FileManagerTreePanel::Copy() {
    SetClipboardPaths(GetSelectedDeletePaths(), FileManagerClipboard::Operation::Copy);
}

void FileManagerTreePanel::Paste() {
    PastePaths(m_currentPath);
}

void FileManagerTreePanel::PastePaths(const wxFileName& destination) {
    if (!destination.IsOk() || !destination.DirExists()) {
        return;
    }
    const auto clipboard = FileManagerClipboard::GetFiles();
    if (!clipboard || clipboard->files.empty()) {
        return;
    }
    const bool move = (clipboard->operation == FileManagerClipboard::Operation::Cut);

    std::vector<MovePrompt> prompts;
    std::vector<std::filesystem::path> sources;
    prompts.reserve(clipboard->files.size());
    sources.reserve(clipboard->files.size());
    for (const wxFileName& path : clipboard->files) {
        const bool isDir = path.IsDir() || (!path.FileExists() && path.DirExists());
        prompts.push_back({.path = path, .isDirectory = isDir, .isRename = false});
        sources.push_back(ToFilesystemPath(path.GetFullPath()));
    }
    if (move && m_hostCallbacks.onBeforeMove && !m_hostCallbacks.onBeforeMove(prompts)) {
        return;
    }

    AsyncFileManager::TransferOptions options;
    if (m_hostCallbacks.onPrompt) {
        options.conflictPolicy = AsyncFileManager::ConflictPolicy::Ask;
        options.errorPolicy = AsyncFileManager::ErrorPolicy::Ask;
    } else {
        options.conflictPolicy = m_hostCallbacks.onConfirmOverwrite ? AsyncFileManager::ConflictPolicy::Ask
                                                                    : AsyncFileManager::ConflictPolicy::Refuse;
        options.errorPolicy = AsyncFileManager::ErrorPolicy::SkipFailedItems;
    }

    const std::filesystem::path destFs = ToFilesystemPath(destination.GetFullPath());
    const AsyncFileManager::JobId jobId = move ? m_fileManager.MoveAsync(sources, destFs, options, this)
                                               : m_fileManager.CopyAsync(sources, destFs, options, this);
    m_mutationJobs.emplace(jobId, PendingMutationJob{.operation = move ? AsyncFileManager::OperationKind::Move
                                                                       : AsyncFileManager::OperationKind::Copy,
                                                     .targetDirectory = destination,
                                                     .movePrompts = std::move(prompts),
                                                     .sourcePaths = clipboard->files});
}

std::vector<FileManagerTreePanel::DeletePrompt> FileManagerTreePanel::GetSelectedDeletePaths() const {
    const auto ids = GetSelectedIds();
    std::vector<DeletePrompt> paths;
    paths.reserve(ids.size());
    for (const wxString& id : ids) {
        if (id == kParentDirectoryEntry) {
            continue;
        }
        const auto resolved = ResolveItem(id);
        if (resolved && !resolved->isParentNav && resolved->path.IsOk()) {
            paths.push_back({.path = resolved->path, .isDirectory = resolved->isDirectory});
        }
    }

    std::vector<DeletePrompt> topLevel;
    topLevel.reserve(paths.size());
    std::ranges::copy_if(paths, std::back_inserter(topLevel), [&paths](const DeletePrompt& item) {
        return std::ranges::none_of(paths, [&item](const DeletePrompt& other) {
            return other.isDirectory && !IsSameFilePath(item.path, other.path) &&
                   IsPathWithinDirectory(item.path, item.isDirectory, other.path);
        });
    });
    return topLevel;
}

void FileManagerTreePanel::CreateFileIn(const wxFileName& targetDirectory) {
    if (!m_hostCallbacks.selectNewFileName || !targetDirectory.IsOk() || !targetDirectory.DirExists()) {
        return;
    }
    const std::optional<wxString> name = m_hostCallbacks.selectNewFileName(std::nullopt);
    if (!name) {
        return;
    }
    const AsyncFileManager::JobId jobId = m_fileManager.CreateEmptyFileAsync(
        ToFilesystemPath(targetDirectory.GetFullPath()), ToFilesystemPath(*name), this);
    m_mutationJobs.emplace(jobId, PendingMutationJob{.operation = AsyncFileManager::OperationKind::CreateFile,
                                                     .targetDirectory = targetDirectory,
                                                     .createdName = *name});
}

void FileManagerTreePanel::CreateFolderIn(const wxFileName& targetDirectory, const wxString& expandRelDir) {
    if (!m_hostCallbacks.selectNewFolderName || !targetDirectory.IsOk() || !targetDirectory.DirExists()) {
        return;
    }
    const std::optional<wxString> name = m_hostCallbacks.selectNewFolderName(std::nullopt);
    if (!name) {
        return;
    }
    const AsyncFileManager::JobId jobId = m_fileManager.CreateDirectoryAsync(
        ToFilesystemPath(targetDirectory.GetFullPath()), ToFilesystemPath(*name), this);
    m_mutationJobs.emplace(jobId, PendingMutationJob{.operation = AsyncFileManager::OperationKind::CreateDirectory,
                                                     .targetDirectory = targetDirectory,
                                                     .createdName = *name,
                                                     .expandRelDir = expandRelDir});
}

void FileManagerTreePanel::MoveToTrash(const std::vector<DeletePrompt>& paths) {
    if (paths.empty() || !m_hostCallbacks.onConfirmMoveToTrash || !m_hostCallbacks.onConfirmMoveToTrash(paths)) {
        return;
    }
    std::vector<std::filesystem::path> sources;
    sources.reserve(paths.size());
    std::ranges::transform(paths, std::back_inserter(sources),
                           [](const DeletePrompt& item) { return ToFilesystemPath(item.path.GetFullPath()); });

    AsyncFileManager::TransferOptions options;
    options.errorPolicy =
        m_hostCallbacks.onPrompt ? AsyncFileManager::ErrorPolicy::Ask : AsyncFileManager::ErrorPolicy::SkipFailedItems;

    const AsyncFileManager::JobId jobId = m_fileManager.TrashAsync(sources, options, this);
    m_mutationJobs.emplace(jobId, PendingMutationJob{.operation = AsyncFileManager::OperationKind::Trash,
                                                     .deletePrompts = paths,
                                                     .deleteMode = DeleteMode::Trash});
}

void FileManagerTreePanel::PermanentlyDelete(const std::vector<DeletePrompt>& paths) {
    if (paths.empty() || !m_hostCallbacks.onConfirmPermanentlyDelete ||
        !m_hostCallbacks.onConfirmPermanentlyDelete(paths)) {
        return;
    }
    std::vector<std::filesystem::path> sources;
    sources.reserve(paths.size());
    std::ranges::transform(paths, std::back_inserter(sources),
                           [](const DeletePrompt& item) { return ToFilesystemPath(item.path.GetFullPath()); });

    AsyncFileManager::TransferOptions options;
    options.errorPolicy =
        m_hostCallbacks.onPrompt ? AsyncFileManager::ErrorPolicy::Ask : AsyncFileManager::ErrorPolicy::SkipFailedItems;

    const AsyncFileManager::JobId jobId = m_fileManager.DeleteAsync(sources, options, this);
    m_mutationJobs.emplace(jobId, PendingMutationJob{.operation = AsyncFileManager::OperationKind::DeletePermanent,
                                                     .deletePrompts = paths,
                                                     .deleteMode = DeleteMode::Permanent});
}

void FileManagerTreePanel::HandleAsyncJobStarted(AsyncFileManagerJobEvent& event) {
    if (m_hostCallbacks.onJobStarted) {
        m_hostCallbacks.onJobStarted(event.jobId, event.operation);
    }
}

void FileManagerTreePanel::HandleAsyncJobProgress(AsyncFileManagerProgressEvent& event) {
    if (m_hostCallbacks.onJobProgress) {
        m_hostCallbacks.onJobProgress(event.progress);
    }
}

void FileManagerTreePanel::HandleAsyncPrompt(AsyncFileManagerPromptEvent& event) {
    const AsyncFileManager::PromptInfo& prompt = event.prompt;
    if (m_hostCallbacks.onPrompt) {
        const std::optional<AsyncFileManager::PromptDecision> decision = m_hostCallbacks.onPrompt(prompt);
        if (decision) {
            m_fileManager.ResolvePrompt(prompt.jobId, prompt.promptId, *decision);
        }
        return;
    }

    AsyncFileManager::PromptDecision fallback;
    if (prompt.kind == AsyncFileManager::PromptKind::NameConflict && m_hostCallbacks.onConfirmOverwrite &&
        !prompt.sourceIsDirectory && !prompt.destinationIsDirectory &&
        HasAllowedAction(prompt, AsyncFileManager::PromptAction::Overwrite)) {
        const bool overwrite = m_hostCallbacks.onConfirmOverwrite(
            {.source = ToWxFileName(prompt.source, false), .destination = ToWxFileName(prompt.destination, false)});
        fallback.action = overwrite ? AsyncFileManager::PromptAction::Overwrite : AsyncFileManager::PromptAction::Skip;
    } else if (HasAllowedAction(prompt, AsyncFileManager::PromptAction::Skip)) {
        fallback.action = AsyncFileManager::PromptAction::Skip;
    } else {
        fallback.action = AsyncFileManager::PromptAction::Abort;
    }
    m_fileManager.ResolvePrompt(prompt.jobId, prompt.promptId, fallback);
}

void FileManagerTreePanel::HandleAsyncJobCompleted(AsyncFileManagerResultEvent& event) {
    if (const auto listIt = m_listJobs.find(event.jobId); listIt != m_listJobs.end()) {
        const PendingListJob job = listIt->second;
        m_listJobs.erase(listIt);
        HandleListCompleted(job, event);
        if (m_hostCallbacks.onJobCompleted) {
            m_hostCallbacks.onJobCompleted(event);
        }
        return;
    }

    if (const auto mutIt = m_mutationJobs.find(event.jobId); mutIt != m_mutationJobs.end()) {
        const PendingMutationJob job = mutIt->second;
        m_mutationJobs.erase(mutIt);
        HandleMutationCompleted(job, event);
        if (m_hostCallbacks.onJobCompleted) {
            m_hostCallbacks.onJobCompleted(event);
        }
        return;
    }

    if (m_hostCallbacks.onJobCompleted) {
        m_hostCallbacks.onJobCompleted(event);
    }
}

void FileManagerTreePanel::HandleListCompleted(const PendingListJob& job, const AsyncFileManagerResultEvent& event) {
    if (job.generation != m_listingGeneration) {
        return;
    }
    if (!IsSameFilePath(job.directory, ResolveRelativeDir(job.relDir))) {
        return;
    }

    const bool isMissingDirectory = event.errorKind == AsyncFileManager::FileErrorKind::NotFound ||
                                    event.errorKind == AsyncFileManager::FileErrorKind::NotADirectory ||
                                    event.error == std::errc::no_such_file_or_directory;
    const bool reportError = !event.Succeeded() && event.outcome != AsyncFileManager::JobOutcome::Cancelled &&
                             (job.reportNotFoundError || !isMissingDirectory) &&
                             static_cast<bool>(m_hostCallbacks.onDirectoryListError);

    if (event.Succeeded()) {
        m_scannedEntries[job.relDir] = event.directoryItems;
        if (job.relDir.IsEmpty()) {
            m_listedDirectory = m_currentPath;
            if (m_hostCallbacks.onDirectoryChanged) {
                m_hostCallbacks.onDirectoryChanged(m_currentPath);
            }
        }
    } else if (!job.relDir.IsEmpty()) {
        const wxString prefix = job.relDir + "/";
        std::erase_if(m_expandedRelDirs, [&job, &prefix](const wxString& relDir) {
            return relDir == job.relDir || relDir.StartsWith(prefix);
        });
        std::erase_if(m_scannedEntries, [&job, &prefix](const auto& entry) {
            return entry.first == job.relDir || entry.first.StartsWith(prefix);
        });
    }

    const bool hasPendingForGeneration = std::ranges::any_of(
        m_listJobs, [&job](const auto& entry) { return entry.second.generation == job.generation; });
    if (!hasPendingForGeneration) {
        RebuildViewTree(m_pendingSelectId, m_scrollBehavior);
        m_pendingSelectId.reset();
    }

    if (reportError) {
        m_hostCallbacks.onDirectoryListError({.directory = job.directory, .error = ResolveEventError(event)});
    }
}

void FileManagerTreePanel::HandleMutationCompleted(const PendingMutationJob& job,
                                                   const AsyncFileManagerResultEvent& event) {
    if (job.operation == AsyncFileManager::OperationKind::CreateFile) {
        if (event.Succeeded()) {
            if (IsShowingDir(job.targetDirectory)) {
                StartDirectoryScan(m_currentPath, ScrollBehavior::ResetToTop, job.createdName);
            } else {
                ReloadCurrentDir();
            }
        } else if (m_hostCallbacks.onCreateFileError) {
            m_hostCallbacks.onCreateFileError({.name = job.createdName, .error = ResolveEventError(event)});
        }
        return;
    }

    if (job.operation == AsyncFileManager::OperationKind::CreateDirectory) {
        if (event.Succeeded()) {
            if (IsShowingDir(job.targetDirectory)) {
                StartDirectoryScan(m_currentPath, ScrollBehavior::ResetToTop, job.createdName);
            } else {
                if (m_viewMode == ViewMode::Tree && !job.expandRelDir.IsEmpty() &&
                    IsSameFilePath(ResolveRelativeDir(job.expandRelDir), job.targetDirectory)) {
                    m_expandedRelDirs.insert(job.expandRelDir);
                }
                ReloadCurrentDir();
            }
        } else if (m_hostCallbacks.onCreateFolderError) {
            m_hostCallbacks.onCreateFolderError({.name = job.createdName, .error = ResolveEventError(event)});
        }
        return;
    }

    if (job.operation == AsyncFileManager::OperationKind::Rename) {
        if (event.Succeeded()) {
            if (!job.movePrompts.empty() && job.movePrompts.front().isDirectory) {
                RemapExpandedSubtree(job.renameRelDir, ReplaceLastRelSegment(job.renameRelDir, job.renameNewName),
                                     job.movePrompts.front().path);
            }
            ReloadCurrentDir();
            if (!job.movePrompts.empty() && m_hostCallbacks.onPathMoved) {
                const MovePrompt& source = job.movePrompts.front();
                wxFileName dest = job.targetDirectory;
                if (source.isDirectory) {
                    dest.AppendDir(job.renameNewName);
                } else {
                    dest.SetFullName(job.renameNewName);
                }
                m_hostCallbacks.onPathMoved(source, dest);
            }
        } else if (m_hostCallbacks.onRenameError) {
            m_hostCallbacks.onRenameError(
                {.oldName = job.renameOldName, .newName = job.renameNewName, .error = ResolveEventError(event)});
        }
        return;
    }

    if (job.operation == AsyncFileManager::OperationKind::Trash ||
        job.operation == AsyncFileManager::OperationKind::DeletePermanent) {
        std::vector<DeleteError> errors;
        for (std::size_t index = 0; index < job.deletePrompts.size(); ++index) {
            const DeletePrompt& prompt = job.deletePrompts[index];
            if (index >= event.itemResults.size()) {
                errors.push_back(
                    {.path = prompt.path, .isDirectory = prompt.isDirectory, .error = ResolveEventError(event)});
                continue;
            }
            const AsyncFileManager::ItemResult& result = event.itemResults[index];
            if (result.Succeeded()) {
                if (prompt.isDirectory) {
                    PruneExpandedSubtree(prompt.path);
                }
                if (m_hostCallbacks.onPathDeleted) {
                    m_hostCallbacks.onPathDeleted(prompt);
                }
            } else if (result.outcome == AsyncFileManager::ItemOutcome::Failed ||
                       (result.outcome == AsyncFileManager::ItemOutcome::Skipped &&
                        result.errorKind == AsyncFileManager::FileErrorKind::TrashUnavailable)) {
                errors.push_back(
                    {.path = prompt.path, .isDirectory = prompt.isDirectory, .error = ResolveItemError(result)});
            }
        }
        ReloadCurrentDir();
        if (!errors.empty() && m_hostCallbacks.onDeleteError) {
            m_hostCallbacks.onDeleteError(errors, job.deleteMode);
        }
        return;
    }

    if (job.operation == AsyncFileManager::OperationKind::Copy ||
        job.operation == AsyncFileManager::OperationKind::Move) {
        const bool isMove = (job.operation == AsyncFileManager::OperationKind::Move);
        std::vector<wxFileName> remaining;
        std::vector<MoveError> moveErrors;
        std::vector<CopyError> copyErrors;

        for (std::size_t index = 0; index < job.movePrompts.size(); ++index) {
            const MovePrompt& prompt = job.movePrompts[index];
            const wxFileName& sourcePath = job.sourcePaths[index];
            if (index >= event.itemResults.size()) {
                if (isMove) {
                    remaining.push_back(sourcePath);
                    moveErrors.push_back({.path = sourcePath, .error = ResolveEventError(event)});
                } else {
                    copyErrors.push_back({.path = sourcePath, .error = ResolveEventError(event)});
                }
                continue;
            }
            const AsyncFileManager::ItemResult& result = event.itemResults[index];
            if (result.Succeeded()) {
                if (isMove && prompt.isDirectory) {
                    PruneExpandedSubtree(prompt.path);
                }
                wxFileName target = ToWxFileName(result.destination, prompt.isDirectory);
                if (!target.IsOk()) {
                    target = job.targetDirectory;
                    if (prompt.isDirectory) {
                        target.AppendDir(GetLastDirectoryName(prompt.path));
                    } else {
                        target.SetFullName(prompt.path.GetFullName());
                    }
                }
                if (isMove && m_hostCallbacks.onPathMoved) {
                    m_hostCallbacks.onPathMoved(prompt, target);
                } else if (!isMove && m_hostCallbacks.onPathCopied) {
                    m_hostCallbacks.onPathCopied(target);
                }
            } else if (result.outcome == AsyncFileManager::ItemOutcome::Skipped ||
                       result.outcome == AsyncFileManager::ItemOutcome::Cancelled) {
                if (isMove) {
                    remaining.push_back(sourcePath);
                }
            } else {
                if (isMove) {
                    remaining.push_back(sourcePath);
                    moveErrors.push_back({.path = sourcePath, .error = ResolveItemError(result)});
                } else {
                    copyErrors.push_back({.path = sourcePath, .error = ResolveItemError(result)});
                }
            }
        }

        if (isMove) {
            FileManagerClipboard::KeepFiles(std::move(remaining));
        }
        ReloadCurrentDir();
        if (!moveErrors.empty() && m_hostCallbacks.onMoveError) {
            m_hostCallbacks.onMoveError(moveErrors);
        }
        if (!copyErrors.empty() && m_hostCallbacks.onCopyError) {
            m_hostCallbacks.onCopyError(copyErrors);
        }
    }
}

void FileManagerTreePanel::HandleTreeItemActivated(const wxString& id) {
    if (!IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return;
    }
    const auto entry = ResolveItem(id);
    if (entry) {
        OpenEntry(*entry);
    }
}

void FileManagerTreePanel::HandleTreeItemExpanding(const wxString& id) {
    if (m_viewMode != ViewMode::Tree || id == kParentDirectoryEntry) {
        return;
    }
    m_expandedRelDirs.insert(id);
    if (!m_scannedEntries.contains(id)) {
        m_scrollBehavior = ScrollBehavior::KeepPosition;
        LaunchListDirectory(id, m_listingGeneration);
    }
}

void FileManagerTreePanel::HandleTreeItemCollapsed(const wxString& id) {
    const wxString prefix = id + "/";
    std::erase_if(m_expandedRelDirs,
                  [&id, &prefix](const wxString& relDir) { return relDir == id || relDir.StartsWith(prefix); });
}

bool FileManagerTreePanel::HandleCanRenameItem(const wxString& id) const {
    return id != kParentDirectoryEntry && IsSameFilePath(m_listedDirectory, m_currentPath);
}

void FileManagerTreePanel::HandleTreeItemRenamed(const wxString& id, const wxString& newName) {
    const auto resolved = ResolveItem(id);
    if (!resolved || resolved->isParentNav || !resolved->path.IsOk()) {
        return;
    }
    const MovePrompt source{.path = resolved->path, .isDirectory = resolved->isDirectory, .isRename = true};
    if (m_hostCallbacks.onBeforeMove && !m_hostCallbacks.onBeforeMove({source})) {
        return;
    }
    const wxString oldName =
        resolved->isDirectory ? GetLastDirectoryName(resolved->path) : resolved->path.GetFullName();
    const wxFileName parentDir = ParentDirectoryOf(resolved->path, resolved->isDirectory);

    const AsyncFileManager::JobId jobId =
        m_fileManager.RenameAsync(ToFilesystemPath(resolved->path.GetFullPath()), ToFilesystemPath(newName), this);
    m_mutationJobs.emplace(jobId, PendingMutationJob{.operation = AsyncFileManager::OperationKind::Rename,
                                                     .targetDirectory = parentDir,
                                                     .movePrompts = {source},
                                                     .renameRelDir = id,
                                                     .renameOldName = oldName,
                                                     .renameNewName = newName});
}

void FileManagerTreePanel::HandleEditingStateChanged(bool editing) {
    GetKeyboardBindings().SetEnabled({KeyboardOperation::OpenItem, KeyboardOperation::RenameFile,
                                      KeyboardOperation::MoveToTrash, KeyboardOperation::PermanentlyDelete},
                                     !editing);
}

void FileManagerTreePanel::HandleTreeContextMenu(const wxString& clickedId, const std::vector<wxString>& selectedIds) {
    std::vector<wxString> effectiveSelectedIds = selectedIds;
    if (clickedId == kParentDirectoryEntry) {
        SelectItemById(kParentDirectoryEntry, false);
        effectiveSelectedIds = {kParentDirectoryEntry};
    }

    wxMenu menu;
    wxMenuItem* closeItem = rottools::ui::PrependCloseMenuItem(menu);
    closeItem->SetItemLabel(_("Close Browser"));
    const int closeId = closeItem->GetId();
    menu.AppendSeparator();

    const bool listingCurrent = IsSameFilePath(m_listedDirectory, m_currentPath);
    const wxFileName directorySnapshot = m_listedDirectory;
    std::optional<ResolvedEntry> singleEntry;
    wxString singleId;
    if (listingCurrent && effectiveSelectedIds.size() == 1) {
        singleId = effectiveSelectedIds.front();
        singleEntry = ResolveItem(singleId);
    }

    KeyboardBindings& kb = GetKeyboardBindings();
    const long stockLabelFlags = wxSTOCK_WITH_MNEMONIC | wxSTOCK_WITH_ACCELERATOR;

    int openId = wxID_NONE;
    int openWithDefaultId = wxID_NONE;
    int copyPathId = wxID_NONE;
    if (singleEntry) {
        wxString openLabel = _("Open");
        if (IsMacOsPlatform()) {
            wxString shortcut = kb.GetShortcutText(KeyboardOperation::OpenItem);
            if (shortcut.empty()) {
                shortcut = wxGetStockAccelerator(wxID_OPEN).ToString();
            }
            openLabel += wxS("\t") + shortcut;
        }
        openId = menu.Append(wxID_ANY, openLabel)->GetId();
        if (!singleEntry->isDirectory && singleEntry->path.FileExists()) {
            openWithDefaultId = menu.Append(wxID_ANY, _("Open with Default App"))->GetId();
        }
        copyPathId = menu.Append(wxID_ANY, _("Copy Path"))->GetId();
    }

    wxFileName currentFolder = m_currentPath;
    const bool canCopyCurrentFolderPath = currentFolder.IsOk() && currentFolder.MakeAbsolute();
    const int copyCurrentFolderPathId = menu.Append(wxID_ANY, _("Copy Current Folder Path"))->GetId();
    menu.Enable(copyCurrentFolderPathId, canCopyCurrentFolderPath);

    const wxFileName creationDir = ResolveCreationDirectory(clickedId);
    const bool creationDirExists = creationDir.IsOk() && creationDir.DirExists();

    const int newFileId = menu.Append(wxID_ANY, _("New File"))->GetId();
    menu.Enable(newFileId, static_cast<bool>(m_hostCallbacks.selectNewFileName) && creationDirExists);
    const int newFolderId = menu.Append(wxID_ANY, _("New Folder"))->GetId();
    menu.Enable(newFolderId, static_cast<bool>(m_hostCallbacks.selectNewFolderName) && creationDirExists);
    int newSubfolderId = wxID_NONE;
    if (singleEntry && singleEntry->isDirectory && !singleEntry->isParentNav) {
        newSubfolderId = menu.Append(wxID_ANY, _("New Subfolder"))->GetId();
        menu.Enable(newSubfolderId, static_cast<bool>(m_hostCallbacks.selectNewFolderName) &&
                                        singleEntry->path.IsOk() && singleEntry->path.DirExists());
    }
    menu.AppendSeparator();

    int renameId = wxID_NONE;
    int trashId = wxID_NONE;
    int deleteId = wxID_NONE;
    int cutId = wxID_NONE;
    int copyId = wxID_NONE;
    const auto deletePaths = listingCurrent ? GetSelectedDeletePaths() : std::vector<DeletePrompt>{};
    if (singleEntry && HandleCanRenameItem(singleId)) {
        const wxString label = _("Rename") + wxS("\t") + kb.GetShortcutText(KeyboardOperation::RenameFile);
        renameId = menu.Append(wxID_ANY, label)->GetId();
    }
    if (!deletePaths.empty()) {
        if (m_hostCallbacks.onConfirmMoveToTrash) {
            const wxString trashName = GetTrashName();
            wxString label = wxString::Format(_("Move to %s"), trashName.c_str());
            if (deletePaths.size() > 1) {
                label = wxString::Format(_("Move %zu Items to %s"), deletePaths.size(), trashName.c_str());
            }
            label += wxS("\t") + kb.GetShortcutText(KeyboardOperation::MoveToTrash);
            trashId = menu.Append(wxID_ANY, label)->GetId();
        }
        if (m_hostCallbacks.onConfirmPermanentlyDelete) {
            const wxString label =
                _("Delete Permanently") + wxS("\t") + kb.GetShortcutText(KeyboardOperation::PermanentlyDelete);
            deleteId = menu.Append(wxID_ANY, label)->GetId();
        }
        copyId = menu.Append(wxID_ANY, wxGetStockLabel(wxID_COPY, stockLabelFlags))->GetId();
        cutId = menu.Append(wxID_ANY, wxGetStockLabel(wxID_CUT, stockLabelFlags))->GetId();
    }

    const wxFileName pasteDir = ResolvePasteDirectory(clickedId);
    const bool pasteDirExists = pasteDir.IsOk() && pasteDir.DirExists();
    const int pasteId = menu.Append(wxID_ANY, wxGetStockLabel(wxID_PASTE, stockLabelFlags))->GetId();
    menu.Enable(pasteId, pasteDirExists && FileManagerClipboard::HasFiles());
    menu.AppendSeparator();

    int listModeId = wxID_NONE;
    int treeModeId = wxID_NONE;
    if (m_allowViewModeSwitch) {
        listModeId = menu.AppendRadioItem(wxID_ANY, _("View as List"))->GetId();
        treeModeId = menu.AppendRadioItem(wxID_ANY, _("View as Tree"))->GetId();
        menu.Check(listModeId, m_viewMode == ViewMode::FlatList);
        menu.Check(treeModeId, m_viewMode == ViewMode::Tree);
    }
    const int homeId = menu.Append(wxID_ANY, _("Home"))->GetId();
    menu.AppendSeparator();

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

    const int showHiddenId = menu.AppendCheckItem(wxID_ANY, _("Show hidden files"))->GetId();
    menu.Check(showHiddenId, m_listOptions.showHidden);

    const int choice = ShowPopupMenu(menu);
    if (choice == wxID_NONE) {
        return;
    }
    if (choice == closeId && m_hostCallbacks.onCloseRequested) {
        m_hostCallbacks.onCloseRequested();
    } else if (singleEntry && choice == openId && IsSameFilePath(m_listedDirectory, directorySnapshot) &&
               IsSameFilePath(m_currentPath, directorySnapshot)) {
        OpenEntry(*singleEntry);
    } else if (singleEntry && openWithDefaultId != wxID_NONE && choice == openWithDefaultId &&
               !singleEntry->isDirectory && singleEntry->path.FileExists()) {
        wxLaunchDefaultApplication(singleEntry->path.GetFullPath());
    } else if (singleEntry && choice == copyPathId) {
        CopyPathText(singleEntry->path);
    } else if (choice == copyCurrentFolderPathId && canCopyCurrentFolderPath) {
        CopyPathText(currentFolder);
    } else if (choice == newFileId) {
        CreateFileIn(creationDir);
    } else if (choice == newFolderId) {
        CreateFolderIn(creationDir);
    } else if (newSubfolderId != wxID_NONE && choice == newSubfolderId && singleEntry) {
        CreateFolderIn(singleEntry->path, singleId);
    } else if (renameId != wxID_NONE && choice == renameId && IsSameFilePath(m_listedDirectory, directorySnapshot)) {
        BeginRenameById(singleId);
    } else if (choice == cutId) {
        SetClipboardPaths(deletePaths, FileManagerClipboard::Operation::Cut);
    } else if (choice == copyId) {
        SetClipboardPaths(deletePaths, FileManagerClipboard::Operation::Copy);
    } else if (choice == pasteId) {
        PastePaths(pasteDir);
    } else if (choice == trashId) {
        MoveToTrash(deletePaths);
    } else if (choice == deleteId) {
        PermanentlyDelete(deletePaths);
    } else if (listModeId != wxID_NONE && choice == listModeId) {
        SetViewMode(ViewMode::FlatList);
    } else if (treeModeId != wxID_NONE && choice == treeModeId) {
        SetViewMode(ViewMode::Tree);
    } else if (choice == homeId && m_hostCallbacks.onHomeRequested) {
        m_hostCallbacks.onHomeRequested();
    } else if (choice == showHiddenId) {
        SetShowHiddenFiles(!m_listOptions.showHidden);
    } else if (const auto it = std::ranges::find(fileTypeIds, choice); it != fileTypeIds.end()) {
        SetFileTypeSelection(static_cast<int>(it - fileTypeIds.begin()));
    }
}

void FileManagerTreePanel::HandleKeyboardOpen(wxCommandEvent&) {
    if (IsEditingName()) {
        return;
    }
    const auto entry = GetFocusedEntry();
    if (entry) {
        OpenEntry(*entry);
    }
}

void FileManagerTreePanel::HandleOpenParentCommand(wxCommandEvent&) {
    if (!HasFindFocus() || !IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return;
    }
    if (m_currentPath.IsOk() && m_currentPath.GetDirCount() > 0) {
        wxFileName parentPath = m_currentPath;
        parentPath.RemoveLastDir();
        OpenPath(parentPath, true);
    }
}

void FileManagerTreePanel::HandleRenameCommand(wxCommandEvent& event) {
    if (IsEditingName() || !ContainsFocus(GetDataViewCtrl())) {
        event.Skip();
        return;
    }
    const auto ids = GetSelectedIds();
    if (ids.size() == 1) {
        BeginRenameById(ids.front());
    }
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
    const auto clipboard = FileManagerClipboard::GetFiles();
    if (clipboard && clipboard->operation == FileManagerClipboard::Operation::Cut) {
        FileManagerClipboard::KeepFiles({});
        RebuildViewTree(std::nullopt, ScrollBehavior::KeepPosition);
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
