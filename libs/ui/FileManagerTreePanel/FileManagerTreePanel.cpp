#include "FileManagerTreePanel.h"

#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/datetime.h>
#include <wx/menu.h>
#include <wx/stockitem.h>
#include <wx/utils.h>

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <utility>

#include "FileManagerBackend.h"

#if defined(__WXGTK__) && !defined(wxHAS_MOVE_TO_TRASH)
#include <gio/gio.h>
#endif

namespace {

std::vector<FileTreeViewPanel::ColumnSpec> BuildColumns(bool showMetadata) {
    if (!showMetadata) {
        return {};
    }
    return {
        {.title = _("Size"), .width = 88, .alignment = wxALIGN_RIGHT},
        {.title = _("Modified"), .width = 140, .alignment = wxALIGN_RIGHT},
    };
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

wxString FormatModifiedTime(const wxFileName& path) {
    const wxDateTime dt = path.GetModificationTime();
    return dt.IsValid() ? dt.Format("%Y-%m-%d %H:%M") : wxString{};
}

bool CanReplaceFile(const std::filesystem::path& source, const std::filesystem::path& destination) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(source, error)) || error) {
        return false;
    }
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(destination, error)) || error) {
        return false;
    }
    const bool sameFile = std::filesystem::equivalent(source, destination, error);
    return !error && !sameFile;
}

std::error_code MovePathToTrash(const wxFileName& path) {
#ifdef wxHAS_MOVE_TO_TRASH
    return wxMoveToTrash(path.GetFullPath()) ? std::error_code{} : std::make_error_code(std::errc::io_error);
#elif defined(__WXGTK__)
    const std::filesystem::path nativePath = ToFilesystemPath(path.GetFullPath());
    GFile* file = g_file_new_for_path(nativePath.c_str());
    GError* nativeError = nullptr;
    const bool moved = g_file_trash(file, nullptr, &nativeError);
    g_object_unref(file);
    if (moved) {
        return {};
    }
    std::error_code error = std::make_error_code(std::errc::io_error);
    if (g_error_matches(nativeError, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED)) {
        error = std::make_error_code(std::errc::operation_not_supported);
    } else if (g_error_matches(nativeError, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED)) {
        error = std::make_error_code(std::errc::permission_denied);
    } else if (g_error_matches(nativeError, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
        error = std::make_error_code(std::errc::no_such_file_or_directory);
    }
    g_clear_error(&nativeError);
    return error;
#else
    (void)path;
    return std::make_error_code(std::errc::operation_not_supported);
#endif
}

}  // namespace

FileManagerTreePanel::FileManagerTreePanel(wxWindow* parent, Callbacks callbacks,
                                           std::vector<FileTypeFilter> fileTypeFilters)
    : FileManagerTreePanel(parent, std::move(callbacks), std::move(fileTypeFilters), {}) {}

FileManagerTreePanel::FileManagerTreePanel(wxWindow* parent, Callbacks callbacks,
                                           std::vector<FileTypeFilter> fileTypeFilters, ManagerOptions options)
    : FileTreeViewPanel(parent, {.layout = options.layout,
                                 .showHeader = options.showMetadataColumns,
                                 .compactFolders = false,
                                 .autoExpandAll = false,
                                 .allowInlineRename = true,
                                 .allowMultipleSelection = true,
                                 .nameColumnTitle = _("Name"),
                                 .nameColumnWidth = options.showMetadataColumns ? 240 : wxCOL_WIDTH_DEFAULT,
                                 .extraColumns = BuildColumns(options.showMetadataColumns)}),
      m_fileTypeFilters(std::move(fileTypeFilters)),
      m_hostCallbacks(std::move(callbacks)) {
    SetViewCallbacks({
        .onItemActivated = std::bind_front(&FileManagerTreePanel::HandleTreeItemActivated, this),
        .onContextMenu = std::bind_front(&FileManagerTreePanel::HandleTreeContextMenu, this),
        .onItemExpanding = std::bind_front(&FileManagerTreePanel::HandleTreeItemExpanding, this),
        .onItemCollapsed = std::bind_front(&FileManagerTreePanel::HandleTreeItemCollapsed, this),
        .canRenameItem = std::bind_front(&FileManagerTreePanel::HandleCanRenameItem, this),
        .onItemRenamed = std::bind_front(&FileManagerTreePanel::HandleTreeItemRenamed, this),
        .onPendingItemCommitted = std::bind_front(&FileManagerTreePanel::HandlePendingCreateCommitted, this),
    });

    Bind(wxEVT_DIRECTORY_SCAN_COMPLETE, &FileManagerTreePanel::HandleDirectoryScanComplete, this);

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
    Unbind(wxEVT_DIRECTORY_SCAN_COMPLETE, &FileManagerTreePanel::HandleDirectoryScanComplete, this);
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

bool FileManagerTreePanel::IsShowingDir(const wxFileName& dir) const {
    return m_currentPath.IsOk() && m_currentPath.SameAs(wxFileName::DirName(dir.GetFullPath()));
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

    m_directoryScanner.CancelScan();
    m_pendingScanRelDirs.clear();
    m_scanRelDirById.clear();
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
    if (m_pendingScanRelDirs.empty()) {
        return;
    }
    const wxString relDir = m_pendingScanRelDirs.front();
    m_pendingScanRelDirs.pop_front();
    const wxFileName dirToScan = ResolveRelativeDir(relDir);
    if (!dirToScan.IsOk() || !dirToScan.DirExists()) {
        StartNextQueuedScan();
        return;
    }
    m_activeScanId = m_directoryScanner.StartScan(dirToScan, m_scanOptions, this);
    m_scanRelDirById[m_activeScanId] = relDir;
}

void FileManagerTreePanel::HandleDirectoryScanComplete(DirectoryScannerEvent& event) {
    const auto it = m_scanRelDirById.find(event.requestId);
    if (it == m_scanRelDirById.end() || event.requestId != m_activeScanId) {
        return;
    }
    const wxString relDir = it->second;
    m_scanRelDirById.erase(it);

    if (!IsSameFilePath(event.currentDirectory, ResolveRelativeDir(relDir))) {
        return;
    }

    m_scannedEntries[relDir] = DirectoryScanner::SortEntries(event.files);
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
}

void FileManagerTreePanel::RebuildViewItems(const std::optional<wxString>& selectId, ScrollBehavior scrollBehavior) {
    std::vector<Item> items;
    Item parentItem;
    parentItem.id = "..";
    parentItem.relativePath = "..";
    parentItem.label = "..";
    parentItem.icon = ItemIcon::Folder;
    parentItem.isDirectory = false;
    if (!GetViewOptions().extraColumns.empty()) {
        parentItem.extraColumns = {"--", wxEmptyString};
    }
    items.push_back(std::move(parentItem));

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
    const bool showMetadata = !GetViewOptions().extraColumns.empty();
    for (const FileEntry& entry : it->second) {
        const wxString entryName = wxString::FromUTF8(entry.name);
        const wxString entryId = MakeRelativeId(relDir, entryName, entry.isDirectory);
        const wxFileName absPath = ResolveItemId(entryId);

        Item item;
        item.id = entryId;
        item.relativePath = entryId;
        item.label = entryName;
        item.isDirectory = entry.isDirectory;
        item.hasLazyChildren =
            GetLayoutMode() == LayoutMode::Tree && entry.isDirectory && !m_scannedEntries.contains(entryId);
        item.dimRow = IsPathCut(absPath);

        if (entry.isDirectory) {
            item.icon = ItemIcon::Folder;
        } else if (IsMarkdownFile(wxFileName(entryName))) {
            item.icon = ItemIcon::MarkdownFile;
        } else {
            item.icon = ItemIcon::DefaultFile;
        }

        if (showMetadata) {
            const wxString sizeStr = entry.isDirectory ? wxString("--") : FormatFileSize(entry.size);
            item.extraColumns = {sizeStr, FormatModifiedTime(absPath)};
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

    const std::filesystem::path fullPath = ToFilesystemPath(m_currentPath.GetFullPath()) / ToFilesystemPath(id);
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(fullPath, ec);
    const auto u8 = fullPath.u8string();
    const wxString fullWx = wxString::FromUTF8(reinterpret_cast<const char*>(u8.data()), u8.size());
    if (!ec && std::filesystem::is_directory(status)) {
        return wxFileName::DirName(fullWx);
    }
    return wxFileName(fullWx);
}

wxString FileManagerTreePanel::MakeRelativeId(const wxString& relDir, const wxString& entryName, bool /*isDirectory*/) {
    return relDir.IsEmpty() ? entryName : (relDir + "/" + entryName);
}

bool FileManagerTreePanel::IsPathCut(const wxFileName& path) const {
    if (!m_clipboardOp || *m_clipboardOp != ClipboardOp::Cut || !path.IsOk()) {
        return false;
    }
    return std::ranges::any_of(m_clipboardFiles,
                               [&path](const wxFileName& cutPath) { return IsSameFilePath(path, cutPath); });
}

void FileManagerTreePanel::ApplySelectedFileType() {
    m_scanOptions.extensions.clear();
    if (m_fileTypeFilters.empty()) {
        return;
    }
    const auto& extensions = m_fileTypeFilters[static_cast<std::size_t>(m_fileTypeSelection)].extensions;
    if (std::ranges::find(extensions, kFilterAllFiles) != extensions.end()) {
        return;
    }
    for (const std::string& extension : extensions) {
        if (!extension.empty()) {
            m_scanOptions.extensions.push_back(extension.front() == '.' ? extension : "." + extension);
        }
    }
}

void FileManagerTreePanel::SetShowHiddenFiles(bool showHidden) {
    m_scanOptions.showHiddenFiles = showHidden;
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

void FileManagerTreePanel::SetClipboardPaths(const std::vector<DeletePrompt>& paths, ClipboardOp op) {
    m_clipboardFiles.clear();
    m_clipboardFiles.reserve(paths.size());
    std::ranges::transform(paths, std::back_inserter(m_clipboardFiles),
                           [](const DeletePrompt& item) { return item.path; });
    m_clipboardOp = op;
    RebuildViewItems(std::nullopt, ScrollBehavior::KeepPosition);
}

bool FileManagerTreePanel::CanCut() const {
    return !GetSelectedDeletePaths().empty();
}

bool FileManagerTreePanel::CanCopy() const {
    return !GetSelectedDeletePaths().empty();
}

bool FileManagerTreePanel::CanPaste() const {
    return m_currentPath.IsOk() && m_currentPath.DirExists() && !m_clipboardFiles.empty();
}

void FileManagerTreePanel::Cut() {
    SetClipboardPaths(GetSelectedDeletePaths(), ClipboardOp::Cut);
}

void FileManagerTreePanel::Copy() {
    SetClipboardPaths(GetSelectedDeletePaths(), ClipboardOp::Copy);
}

void FileManagerTreePanel::Paste() {
    const auto ids = GetSelectedIds();
    const wxFileName path = ids.size() == 1 ? ResolveItemId(ids.front()) : wxFileName{};
    PastePaths(PasteDestination(path));
}

wxFileName FileManagerTreePanel::PasteDestination(const wxFileName& path) const {
    if (path.IsOk() && !path.FileExists() && path.DirExists()) {
        return path;
    }
    return m_currentPath;
}

void FileManagerTreePanel::PastePaths(const wxFileName& destination) {
    if (!destination.IsOk() || !destination.DirExists() || m_clipboardFiles.empty() || !m_clipboardOp) {
        return;
    }
    const bool move = (*m_clipboardOp == ClipboardOp::Cut);
    std::vector<MovePrompt> prompts;
    std::vector<std::filesystem::path> sources;
    prompts.reserve(m_clipboardFiles.size());
    sources.reserve(m_clipboardFiles.size());
    for (const auto& path : m_clipboardFiles) {
        prompts.push_back({path, !path.FileExists() && path.DirExists(), false});
        sources.push_back(ToFilesystemPath(path.GetFullPath()));
    }
    if (move && m_hostCallbacks.onBeforeMove && !m_hostCallbacks.onBeforeMove(prompts)) {
        return;
    }

    const auto destinationPath = ToFilesystemPath(destination.GetFullPath());
    auto results = move ? FileManagerBackend::MoveMany(sources, destinationPath)
                        : FileManagerBackend::CopyMany(sources, destinationPath);
    std::vector<wxFileName> remaining;
    std::vector<MoveError> moveErrors;
    std::vector<CopyError> copyErrors;

    for (std::size_t index = 0; index < results.size(); ++index) {
        auto& result = results[index];
        wxFileName target = destination;
        if (prompts[index].isDirectory) {
            target.AppendDir(GetLastDirectoryName(prompts[index].path));
        } else {
            target.SetFullName(prompts[index].path.GetFullName());
        }
        if (result.error == std::errc::file_exists && m_hostCallbacks.onConfirmOverwrite &&
            CanReplaceFile(result.source, result.destination)) {
            if (!m_hostCallbacks.onConfirmOverwrite({m_clipboardFiles[index], target})) {
                if (move) {
                    remaining.push_back(m_clipboardFiles[index]);
                }
                continue;
            }
            result = move ? FileManagerBackend::Move(result.source, result.destination,
                                                     FileManagerBackend::ExistingFile::Replace)
                          : FileManagerBackend::Copy(result.source, result.destination,
                                                     FileManagerBackend::ExistingFile::Replace);
        }
        if (!result.Succeeded()) {
            if (move) {
                remaining.push_back(m_clipboardFiles[index]);
                moveErrors.push_back({m_clipboardFiles[index], result.error});
            } else {
                copyErrors.push_back({m_clipboardFiles[index], result.error});
            }
        } else if (move && m_hostCallbacks.onPathMoved) {
            m_hostCallbacks.onPathMoved(prompts[index], target);
        } else if (!move && m_hostCallbacks.onPathCopied) {
            m_hostCallbacks.onPathCopied(target);
        }
    }

    if (move) {
        m_clipboardFiles = std::move(remaining);
        if (m_clipboardFiles.empty()) {
            m_clipboardOp.reset();
        }
    }
    ReloadCurrentDir();
    if (!moveErrors.empty() && m_hostCallbacks.onMoveError) {
        m_hostCallbacks.onMoveError(moveErrors);
    }
    if (!copyErrors.empty() && m_hostCallbacks.onCopyError) {
        m_hostCallbacks.onCopyError(copyErrors);
    }
}

std::vector<FileManagerTreePanel::DeletePrompt> FileManagerTreePanel::GetSelectedDeletePaths() const {
    const auto ids = GetSelectedIds();
    std::vector<DeletePrompt> paths;
    paths.reserve(ids.size());
    for (const wxString& id : ids) {
        if (id == "..") {
            continue;
        }
        const wxFileName resolved = ResolveItemId(id);
        if (resolved.IsOk()) {
            paths.push_back({resolved, !resolved.FileExists() && resolved.DirExists()});
        }
    }
    return paths;
}

void FileManagerTreePanel::BeginCreateFile() {
    if (!m_currentPath.IsOk() || !m_currentPath.DirExists() || !IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return;
    }
    BeginInlineCreate();
}

void FileManagerTreePanel::CreateFolder() {
    if (!m_hostCallbacks.selectNewFolderName) {
        return;
    }
    const wxFileName parent = m_currentPath;
    std::optional<wxString> previousName;
    while (true) {
        const std::optional<wxString> name = m_hostCallbacks.selectNewFolderName(previousName);
        if (!name) {
            return;
        }
        previousName = name;
        const auto result =
            FileManagerBackend::CreateNewDirectory(ToFilesystemPath(parent.GetFullPath()), ToFilesystemPath(*name));
        if (result.Succeeded()) {
            if (IsShowingDir(parent)) {
                ReloadCurrentDir();
            }
            return;
        }
        if (!m_hostCallbacks.onCreateFolderError) {
            return;
        }
        m_hostCallbacks.onCreateFolderError({*name, result.error});
    }
}

void FileManagerTreePanel::MoveToTrash(const std::vector<DeletePrompt>& paths) {
    if (paths.empty() || !m_hostCallbacks.onConfirmMoveToTrash || !m_hostCallbacks.onConfirmMoveToTrash(paths)) {
        return;
    }
    std::vector<DeleteError> errors;
    for (const DeletePrompt& path : paths) {
        const std::error_code error = MovePathToTrash(path.path);
        if (!error) {
            if (m_hostCallbacks.onPathDeleted) {
                m_hostCallbacks.onPathDeleted(path);
            }
        } else {
            errors.push_back({path.path, path.isDirectory, error});
        }
    }
    if (!errors.empty() && m_hostCallbacks.onDeleteError) {
        m_hostCallbacks.onDeleteError(errors, DeleteMode::Trash);
    }
    ReloadCurrentDir();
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
    const std::vector<FileManagerBackend::Result> results = FileManagerBackend::DeleteMany(sources);

    std::vector<DeleteError> errors;
    for (std::size_t index = 0; index < paths.size(); ++index) {
        const std::error_code error = results[index].error;
        if (!error) {
            if (m_hostCallbacks.onPathDeleted) {
                m_hostCallbacks.onPathDeleted(paths[index]);
            }
        } else {
            errors.push_back({paths[index].path, paths[index].isDirectory, error});
        }
    }
    if (!errors.empty() && m_hostCallbacks.onDeleteError) {
        m_hostCallbacks.onDeleteError(errors, DeleteMode::Permanent);
    }
    ReloadCurrentDir();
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

bool FileManagerTreePanel::HandleCanRenameItem(const wxString& id) const {
    return id != ".." && IsSameFilePath(m_listedDirectory, m_currentPath);
}

void FileManagerTreePanel::HandleTreeItemRenamed(const wxString& id, const wxString& newName) {
    const wxFileName path = ResolveItemId(id);
    if (!path.IsOk()) {
        return;
    }
    const bool isDir = !path.FileExists() && path.DirExists();
    const MovePrompt source{path, isDir, true};
    if (m_hostCallbacks.onBeforeMove && !m_hostCallbacks.onBeforeMove({source})) {
        return;
    }
    const wxString oldName = isDir ? GetLastDirectoryName(path) : path.GetFullName();
    const auto result = FileManagerBackend::Rename(ToFilesystemPath(path.GetFullPath()), ToFilesystemPath(newName));
    if (!result.Succeeded()) {
        if (m_hostCallbacks.onRenameError) {
            m_hostCallbacks.onRenameError({oldName, newName, result.error});
        }
        return;
    }
    ReloadCurrentDir();
    if (m_hostCallbacks.onPathMoved) {
        wxFileName dest = m_currentPath;
        if (isDir) {
            dest.AppendDir(newName);
        } else {
            dest.SetFullName(newName);
        }
        m_hostCallbacks.onPathMoved(source, dest);
    }
}

void FileManagerTreePanel::HandlePendingCreateCommitted(const wxString& newName) {
    if (newName.IsEmpty() || !m_currentPath.IsOk()) {
        return;
    }
    const auto result =
        FileManagerBackend::CreateTextFile(ToFilesystemPath(m_currentPath.GetFullPath()), ToFilesystemPath(newName));
    if (!result.Succeeded()) {
        if (m_hostCallbacks.onCreateFileError) {
            m_hostCallbacks.onCreateFileError({newName, result.error});
        }
        return;
    }
    StartDirectoryScan(m_currentPath, ScrollBehavior::ResetToTop, newName);
}

void FileManagerTreePanel::HandleTreeContextMenu(const std::vector<wxString>& selectedIds) {
    wxMenu menu;
    wxMenuItem* closeItem = rottools::ui::PrependCloseMenuItem(menu);
    closeItem->SetItemLabel(_("Close Browser"));
    const int closeId = closeItem->GetId();
    menu.AppendSeparator();

    int openId = wxID_NONE;
    int copyPathId = wxID_NONE;
    wxFileName singlePath;
    if (selectedIds.size() == 1 && IsSameFilePath(m_listedDirectory, m_currentPath)) {
        singlePath = ResolveItemId(selectedIds.front());
        if (singlePath.IsOk()) {
            openId = menu.Append(wxID_ANY, _("Open"))->GetId();
            copyPathId = menu.Append(wxID_ANY, _("Copy Path"))->GetId();
        }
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
    const auto deletePaths = GetSelectedDeletePaths();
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

    const int showHiddenId = menu.AppendCheckItem(wxID_ANY, _("Show hidden files"))->GetId();
    menu.Check(showHiddenId, m_scanOptions.showHiddenFiles);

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
    if (choice == closeId && m_hostCallbacks.onCloseRequested) {
        m_hostCallbacks.onCloseRequested();
    } else if (choice == openId && singlePath.IsOk()) {
        OpenPath(singlePath);
    } else if (choice == copyPathId && singlePath.IsOk()) {
        CopyPathText(singlePath);
    } else if (choice == newFileId) {
        BeginCreateFile();
    } else if (choice == newFolderId) {
        CreateFolder();
    } else if (choice == renameId && selectedIds.size() == 1) {
        BeginRenameById(selectedIds.front());
    } else if (choice == cutId) {
        SetClipboardPaths(deletePaths, ClipboardOp::Cut);
    } else if (choice == copyId) {
        SetClipboardPaths(deletePaths, ClipboardOp::Copy);
    } else if (choice == pasteId) {
        PastePaths(PasteDestination(singlePath));
    } else if (choice == trashId) {
        MoveToTrash(deletePaths);
    } else if (choice == deleteId) {
        PermanentlyDelete(deletePaths);
    } else if (choice == treeModeId) {
        SetLayoutMode(LayoutMode::Tree);
        ReloadCurrentDir();
    } else if (choice == listModeId) {
        SetLayoutMode(LayoutMode::FlatList);
        ReloadCurrentDir();
    } else if (choice == showHiddenId) {
        SetShowHiddenFiles(!m_scanOptions.showHiddenFiles);
    } else if (const auto it = std::ranges::find(fileTypeIds, choice); it != fileTypeIds.end()) {
        SetFileTypeSelection(static_cast<int>(it - fileTypeIds.begin()));
    } else if (choice == homeId && m_hostCallbacks.onHomeRequested) {
        m_hostCallbacks.onHomeRequested();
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
    if (m_currentPath.IsOk() && m_currentPath.GetDirCount() > 0) {
        wxFileName parentPath = m_currentPath;
        parentPath.RemoveLastDir();
        OpenPath(parentPath);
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
    if (m_clipboardOp && *m_clipboardOp == ClipboardOp::Cut) {
        m_clipboardFiles.clear();
        m_clipboardOp.reset();
        RebuildViewItems(std::nullopt, ScrollBehavior::KeepPosition);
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
