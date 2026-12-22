#include "FileBrowserTreePanel.h"

#include <wx/accel.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/filefn.h>
#include <wx/imaglist.h>
#include <wx/menu.h>
#include <wx/object.h>
#include <wx/stockitem.h>
#include <wx/utils.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <utility>

#include "FileBrowserTreeStore.h"
#include "FileManagerBackend.h"
#include "Icons.h"

#if defined(__WXGTK__) && !defined(wxHAS_MOVE_TO_TRASH)
#include <gio/gio.h>
#endif

namespace {
enum TreeIconIndex {
    kFolderIconIndex,
    kMarkdownFileIconIndex,
    kDefaultFileIconIndex,
};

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

FileBrowserTreePanel::FileBrowserTreePanel(wxWindow* parent, Callbacks callbacks,
                                           std::vector<FileTypeFilter> fileTypeFilter)
    : FileBrowserTreePanelWx(parent),
      m_fileTypeFilters(std::move(fileTypeFilter)),
      m_callbacks(std::move(callbacks)),
      m_keyboardBindings(*m_dataViewTreeCtrl1) {
    wxObjectDataPtr<FileBrowserTreeStore> fileBrowserTreeStore(
        new FileBrowserTreeStore(std::bind_front(&FileBrowserTreePanel::HandleNameEdited, this),
                                 std::bind_front(&FileBrowserTreePanel::IsItemCut, this)));
    m_dataViewTreeCtrl1->AssociateModel(fileBrowserTreeStore.get());

    Bind(wxEVT_DIRECTORY_SCAN_COMPLETE, &FileBrowserTreePanel::HandleDirectoryScanComplete, this);
    Bind(wxEVT_IDLE, &FileBrowserTreePanel::HandleIdle, this);
    m_dataViewTreeCtrl1->Bind(wxEVT_DATAVIEW_ITEM_ACTIVATED, &FileBrowserTreePanel::HandleItemActivated, this);
    m_dataViewTreeCtrl1->Bind(wxEVT_DATAVIEW_ITEM_CONTEXT_MENU, &FileBrowserTreePanel::HandleItemContextMenu, this);
    m_dataViewTreeCtrl1->Bind(wxEVT_DATAVIEW_ITEM_START_EDITING, &FileBrowserTreePanel::HandleItemStartEditing, this);
    m_dataViewTreeCtrl1->Bind(wxEVT_DATAVIEW_ITEM_EDITING_DONE, &FileBrowserTreePanel::HandleItemEditingDone, this);
    m_dataViewTreeCtrl1->Bind(wxEVT_SET_FOCUS, &FileBrowserTreePanel::HandleTreeFocus, this);
    m_dataViewTreeCtrl1->Bind(wxEVT_CHAR, &FileBrowserTreePanel::HandleTreeChar, this);
    const int openId = m_keyboardBindings.RegisterEvent(KeyboardOperation::OpenItem);
    const int openParentId = m_keyboardBindings.RegisterEvent(KeyboardOperation::OpenParent);
    const int renameId = m_keyboardBindings.RegisterEvent(KeyboardOperation::RenameFile);
    const int trashId = m_keyboardBindings.RegisterEvent(KeyboardOperation::MoveToTrash);
    const int permanentDeleteId = m_keyboardBindings.RegisterEvent(KeyboardOperation::PermanentlyDelete);
    m_keyboardBindings.RegisterEvent(KeyboardOperation::Cut);
    m_keyboardBindings.RegisterEvent(KeyboardOperation::Copy);
    m_keyboardBindings.RegisterEvent(KeyboardOperation::Paste);
    m_keyboardBindings.RegisterEvent(KeyboardOperation::Cancel);
    m_dataViewTreeCtrl1->Bind(wxEVT_MENU, &FileBrowserTreePanel::HandleKeyboardOpen, this, openId);
    m_dataViewTreeCtrl1->Bind(wxEVT_MENU, &FileBrowserTreePanel::HandleOpenParentCommand, this, openParentId);
    m_dataViewTreeCtrl1->Bind(wxEVT_MENU, &FileBrowserTreePanel::HandleRenameCommand, this, renameId);
    m_dataViewTreeCtrl1->Bind(wxEVT_MENU, &FileBrowserTreePanel::HandleTrashCommand, this, trashId);
    m_dataViewTreeCtrl1->Bind(wxEVT_MENU, &FileBrowserTreePanel::HandlePermanentDeleteCommand, this, permanentDeleteId);
    m_dataViewTreeCtrl1->Bind(wxEVT_MENU, &FileBrowserTreePanel::HandleCutCommand, this, wxID_CUT);
    m_dataViewTreeCtrl1->Bind(wxEVT_MENU, &FileBrowserTreePanel::HandleCopyCommand, this, wxID_COPY);
    m_dataViewTreeCtrl1->Bind(wxEVT_MENU, &FileBrowserTreePanel::HandlePasteCommand, this, wxID_PASTE);
    m_dataViewTreeCtrl1->Bind(wxEVT_MENU, &FileBrowserTreePanel::HandleCancelCommand, this, wxID_CANCEL);
    m_dataViewTreeCtrl1->Bind(wxEVT_UPDATE_UI, &FileBrowserTreePanel::HandleUpdateCutCommand, this, wxID_CUT);
    m_dataViewTreeCtrl1->Bind(wxEVT_UPDATE_UI, &FileBrowserTreePanel::HandleUpdateCopyCommand, this, wxID_COPY);
    m_dataViewTreeCtrl1->Bind(wxEVT_UPDATE_UI, &FileBrowserTreePanel::HandleUpdatePasteCommand, this, wxID_PASTE);

    // Use the first supplied file type for the initial scan.
    ApplySelectedFileType();

    // 2. Add the custom folder and file artwork in TreeIconIndex order using wxBitmapBundle
    // so wxWidgets rasterizes the SVGs at the display's native DPI scale.
    wxVector<wxBitmapBundle> images;
    images.push_back(rottools::ui::icons::Folder());
    images.push_back(rottools::ui::icons::MarkdownFile());
    images.push_back(rottools::ui::icons::DefaultFile());
    m_dataViewTreeCtrl1->SetImages(images);
}

FileBrowserTreePanel::~FileBrowserTreePanel() {
    Unbind(wxEVT_DIRECTORY_SCAN_COMPLETE, &FileBrowserTreePanel::HandleDirectoryScanComplete, this);
}

wxString FileBrowserTreePanel::GetTrashName() {
#ifdef __WXMSW__
    return _("Recycle Bin");
#else
    return _("Trash");
#endif
}

wxDataViewItem FileBrowserTreePanel::FindChildByText(const wxString& text) const {
    wxDataViewItem root;
    int count = m_dataViewTreeCtrl1->GetChildCount(root);
    for (int i = 0; i < count; ++i) {
        wxDataViewItem child = m_dataViewTreeCtrl1->GetNthChild(root, i);
        if (child.IsOk() && child != m_pendingNewFileItem && m_dataViewTreeCtrl1->GetItemText(child) == text) {
            return child;
        }
    }
    return wxDataViewItem();
}

int FileBrowserTreePanel::FindLastDirectoryIndex() const {
    const wxDataViewItem root;
    const int count = m_dataViewTreeCtrl1->GetChildCount(root);
    int lastDirectoryIndex = -1;
    for (int i = 0; i < count; ++i) {
        const wxDataViewItem child = m_dataViewTreeCtrl1->GetNthChild(root, i);
        const wxString text = m_dataViewTreeCtrl1->GetItemText(child);
        if (text != "..") {
            wxFileName directoryPath = m_currentPath;
            directoryPath.AppendDir(text);
            if (!directoryPath.DirExists()) {
                break;
            }
        }
        lastDirectoryIndex = i;
    }
    return lastDirectoryIndex;
}

void FileBrowserTreePanel::ScrollToIndex(int index) {
    const wxDataViewItem root;
    const int count = m_dataViewTreeCtrl1->GetChildCount(root);
    if (index < 0 || index >= count) {
        return;
    }

    const wxDataViewItem item = m_dataViewTreeCtrl1->GetNthChild(root, index);
    if (!item.IsOk()) {
        return;
    }

    wxDataViewColumn* column = m_dataViewTreeCtrl1->GetColumn(0);
    // Ensure a few rows below the target are visible first so scrolling down
    // does not leave the item flush against the bottom edge.
    constexpr int kBottomOffsetRows = 3;
    const int offsetIndex = std::min(index + kBottomOffsetRows, count - 1);
    if (offsetIndex > index) {
        const wxDataViewItem offsetItem = m_dataViewTreeCtrl1->GetNthChild(root, offsetIndex);
        if (offsetItem.IsOk()) {
            m_dataViewTreeCtrl1->EnsureVisible(offsetItem, column);
        }
    }
    m_dataViewTreeCtrl1->EnsureVisible(item, column);
}

bool FileBrowserTreePanel::HasFindFocus() const {
    return ContainsFocus(m_dataViewTreeCtrl1) && !IsEditingName();
}

bool FileBrowserTreePanel::FindName(const wxString& text, const TextSearchOptions& options) {
    if (text.empty() || !IsShownOnScreen() || IsEditingName() || !IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return false;
    }

    const wxDataViewItem root;
    const int count = m_dataViewTreeCtrl1->GetChildCount(root);
    const int step = options.backwards ? -1 : 1;
    const int first = options.backwards ? count - 1 : 0;
    int index = first;
    const wxDataViewItem selected = m_dataViewTreeCtrl1->GetSelection();
    if (selected.IsOk()) {
        for (int i = 0; i < count; ++i) {
            if (m_dataViewTreeCtrl1->GetNthChild(root, i) == selected) {
                index = i + step;
                break;
            }
        }
    }

    const TextSearchOptions matchOptions{.matchCase = options.matchCase, .wholeWord = options.wholeWord};
    for (int visited = 0; visited < count; ++visited, index += step) {
        if (index < 0 || index >= count) {
            if (!options.wrap) {
                break;
            }
            index = first;
        }
        const wxDataViewItem item = m_dataViewTreeCtrl1->GetNthChild(root, index);
        const wxString name = m_dataViewTreeCtrl1->GetItemText(item);
        if (item != m_pendingNewFileItem && name != ".." && FindTextMatch(name, text, matchOptions).has_value()) {
            SelectSearchMatch(item);
            return true;
        }
    }
    return false;
}

void FileBrowserTreePanel::FocusTree() {
    if (IsShownOnScreen()) {
        m_dataViewTreeCtrl1->SetFocus();
    }
}

void FileBrowserTreePanel::SelectSearchMatch(const wxDataViewItem& item) {
    wxDataViewItemArray selection;
    selection.Add(item);
    m_dataViewTreeCtrl1->SetSelections(selection);
    m_dataViewTreeCtrl1->SetCurrentItem(item);
    m_dataViewTreeCtrl1->EnsureVisible(item);
}

void FileBrowserTreePanel::UpdateTree(const std::vector<FileEntry>& entries) {
    auto sortedData = DirectoryScanner::SortEntries(entries);

    ++m_treeGeneration;
    m_pendingNewFileItem = wxDataViewItem();
    m_dataViewTreeCtrl1->DeleteAllItems();

    wxDataViewItem root;

    const wxDataViewItem parentItem = m_dataViewTreeCtrl1->AppendItem(root, "..", kFolderIconIndex);

    wxDataViewItemArray selections;
    if (m_requestedSelection && m_requestedSelection->name == ".." && parentItem.IsOk()) {
        selections.Add(parentItem);
    }
    for (const auto& entry : sortedData) {
        const wxString name = entry.name;
        int iconIndex = kDefaultFileIconIndex;
        if (entry.isDirectory) {
            iconIndex = kFolderIconIndex;
        } else if (IsMarkdownFile(wxFileName(name))) {
            iconIndex = kMarkdownFileIconIndex;
        }
        const wxDataViewItem item = m_dataViewTreeCtrl1->AppendItem(root, name, iconIndex);
        if (m_requestedSelection && m_requestedSelection->name == name &&
            (!m_requestedSelection->directoryOnly || entry.isDirectory)) {
            selections.Add(item);
        }
    }

    for (const wxString& text : m_savedSelectionTexts) {
        wxDataViewItem selection = FindChildByText(text);
        if (selection.IsOk()) {
            selections.Add(selection);
        }
    }
    m_dataViewTreeCtrl1->SetSelections(selections);
    if (m_requestedSelection && !selections.IsEmpty()) {
        m_dataViewTreeCtrl1->SetCurrentItem(selections[0]);
    }
    // Pulling a selection into view would defeat KeepPosition: the user may
    // have scrolled away from it deliberately.
    if (m_scrollBehavior == ScrollBehavior::ResetToTop && !selections.IsEmpty()) {
        m_dataViewTreeCtrl1->EnsureVisible(selections[0]);
    }

    if (m_scrollBehavior == ScrollBehavior::KeepPosition && !m_savedTopItemText.IsEmpty()) {
        wxDataViewItem topItem = FindChildByText(m_savedTopItemText);
        if (topItem.IsOk()) {
            // EnsureVisible alone would leave the row at the bottom edge (the
            // rebuilt view starts at the top). Scrolling to the end first makes
            // the second call approach from below, which puts the row back at
            // the top edge. Both run before the next paint, so only the final
            // position is ever drawn.
            int count = m_dataViewTreeCtrl1->GetChildCount(root);
            if (count > 0) {
                m_dataViewTreeCtrl1->EnsureVisible(m_dataViewTreeCtrl1->GetNthChild(root, count - 1));
            }
            m_dataViewTreeCtrl1->EnsureVisible(topItem);
        }
    }
}

void FileBrowserTreePanel::ListDir(const wxFileName& fileName, ScrollBehavior scrollBehavior) {
    ListDirectory(wxFileName::DirName(fileName.GetFullPath()), scrollBehavior, std::nullopt);
}

void FileBrowserTreePanel::ListDirectory(const wxFileName& directory, ScrollBehavior scrollBehavior,
                                         std::optional<RequestedSelection> selection) {
    const bool sameDirectory = IsSameFilePath(m_currentPath, directory);
    if (!sameDirectory) {
        m_keyboardBindings.ResetTypeAhead();
    }
    // A rescan of the pending destination must carry the explicit selection forward.
    if (selection || !sameDirectory) {
        m_requestedSelection = std::move(selection);
    }
    m_scrollBehavior = m_requestedSelection ? ScrollBehavior::ResetToTop : scrollBehavior;
    m_savedSelectionTexts.clear();
    m_savedTopItemText.clear();

    // The visible rows can still belong to the directory we are leaving.
    if (!m_requestedSelection && sameDirectory && IsSameFilePath(m_listedDirectory, directory)) {
        wxDataViewItemArray selections;
        m_dataViewTreeCtrl1->GetSelections(selections);
        for (const wxDataViewItem& item : selections) {
            if (item != m_pendingNewFileItem) {
                m_savedSelectionTexts.push_back(m_dataViewTreeCtrl1->GetItemText(item));
            }
        }
        if (m_scrollBehavior == ScrollBehavior::KeepPosition) {
            const wxDataViewItem topItem = m_dataViewTreeCtrl1->GetTopItem();
            if (topItem.IsOk() && topItem != m_pendingNewFileItem) {
                m_savedTopItemText = m_dataViewTreeCtrl1->GetItemText(topItem);
            }
        }
    }

    m_currentPath = directory;
    m_scanRequestId = m_directoryScanner.StartScan(m_currentPath, m_scanOptions, this);
}

/**
 * Lists a file's containing directory and selects that file after the scan.
 *
 * Use this when another part of the application opens or saves a document so
 * the browser follows the active file even when it lives in another directory.
 */
void FileBrowserTreePanel::ShowFile(const wxFileName& fileName) {
    wxFileName absoluteFile(fileName);
    absoluteFile.MakeAbsolute();

    ListDirectory(wxFileName::DirName(absoluteFile.GetPath()), ScrollBehavior::ResetToTop,
                  RequestedSelection{.name = absoluteFile.GetFullName()});
}

wxFileName FileBrowserTreePanel::GetCurrentDirectory() const {
    return m_currentPath;
}

void FileBrowserTreePanel::SetKeyboardLayout(FileBrowserKeyboardLayout fileBrowserlayout) {
    m_keyboardBindings.SetFileBrowserLayout(fileBrowserlayout);
}

void FileBrowserTreePanel::HandleDirectoryScanComplete(DirectoryScannerEvent& event) {
    if (event.requestId != m_scanRequestId || !IsShowingDir(event.currentDirectory)) {
        return;
    }
    // Replacing rows can end an inline edit while the old items are being removed.
    m_listedDirectory.Clear();
    UpdateTree(event.files);
    m_requestedSelection.reset();
    SetNameEditing(false);
    m_listedDirectory = wxFileName::DirName(event.currentDirectory.GetFullPath());
    if (m_callbacks.onDirectoryChanged) {
        m_callbacks.onDirectoryChanged(event.currentDirectory);
    }
}

void FileBrowserTreePanel::SetShowHiddenFiles(bool showHiddenFiles) {
    m_scanOptions.showHiddenFiles = showHiddenFiles;

    if (m_currentPath.IsOk()) {
        ListDir(m_currentPath);
    }
}

void FileBrowserTreePanel::SetFileTypeSelection(int selection) {
    if (selection < 0 || static_cast<std::size_t>(selection) >= m_fileTypeFilters.size()) {
        return;
    }

    m_fileTypeSelection = selection;
    ApplySelectedFileType();
    if (m_currentPath.IsOk()) {
        ListDir(m_currentPath);
    }
}

void FileBrowserTreePanel::ApplySelectedFileType() {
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
            // DirectoryScanner compares against path::extension(), which includes the dot.
            m_scanOptions.extensions.push_back(extension.front() == '.' ? extension : "." + extension);
        }
    }
}

void FileBrowserTreePanel::HandleItemActivated(wxDataViewEvent& event) {
    // wxOSX sends a column-less activation for Return before sending the key event.
    if (IsMacOsPlatform() && event.GetColumn() == -1) {
        event.Skip();
        return;
    }
    if (!IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return;
    }
    const wxFileName path = ResolveItemPath(event.GetItem());
    if (!path.IsOk()) {
        return;
    }

    OpenPath(path);
}

void FileBrowserTreePanel::HandleKeyboardOpen(wxCommandEvent&) {
    if (IsEditingName() || m_dataViewTreeCtrl1->GetSelectedItemsCount() != 1) {
        return;
    }
    const wxFileName path = GetFocusedSelectionPath();
    if (path.IsOk()) {
        OpenPath(path);
    }
}

void FileBrowserTreePanel::HandleOpenParentCommand(wxCommandEvent&) {
    if (!HasFindFocus() || !IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return;
    }
    if (m_currentPath.IsOk() && m_currentPath.GetDirCount() > 0) {
        wxFileName parentPath = m_currentPath;
        parentPath.RemoveLastDir();
        OpenPath(parentPath);
    }
}

wxFileName FileBrowserTreePanel::GetFocusedSelectionPath() const {
    if (!ContainsFocus(m_dataViewTreeCtrl1) || !IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return {};
    }
    return ResolveItemPath(m_dataViewTreeCtrl1->GetSelection());
}

bool FileBrowserTreePanel::HandleOpenMenuCommand() {
    if (!IsMacOsPlatform()) {
        return false;
    }
    if (IsEditingName()) {
        return true;
    }
    const wxFileName path = GetFocusedSelectionPath();
    if (!path.IsOk()) {
        return false;
    }
    OpenPath(path);
    return true;
}

void FileBrowserTreePanel::HandleUpdateOpenMenuItem(wxUpdateUIEvent& event) {
    if (!IsMacOsPlatform()) {
        event.Skip();
        return;
    }
    const bool isEditing = IsEditingName();
    event.Enable(!isEditing);
    if (!isEditing && GetFocusedSelectionPath().IsOk()) {
        event.SetText(_("Open Selected Item") + wxS("\t") + wxGetStockAccelerator(wxID_OPEN).ToString());
    } else {
        event.SetText(wxGetStockLabel(wxID_OPEN, wxSTOCK_WITH_MNEMONIC | wxSTOCK_WITH_ACCELERATOR));
    }
}

wxFileName FileBrowserTreePanel::ResolveItemPath(const wxDataViewItem& item) const {
    if (!item.IsOk() || item == m_pendingNewFileItem || !m_currentPath.IsOk()) {
        return {};
    }

    const wxString itemText = m_dataViewTreeCtrl1->GetItemText(item);
    if (itemText.IsEmpty()) {
        return {};
    }
    if (itemText == "..") {
        wxFileName parentPath = m_currentPath;
        if (parentPath.GetDirCount() > 0) {
            parentPath.RemoveLastDir();
        }
        return parentPath;
    }

    wxFileName directoryPath = m_currentPath;
    directoryPath.AppendDir(itemText);
    if (directoryPath.DirExists()) {
        return directoryPath;
    }

    wxFileName filePath = m_currentPath;
    filePath.SetFullName(itemText);
    if (filePath.FileExists()) {
        return filePath;
    }

    return {};
}

void FileBrowserTreePanel::OpenPath(const wxFileName& path) {
    // DirExists() checks the directory portion of a wxFileName, which also
    // exists for an ordinary file. Test the complete file path first.
    if (path.FileExists()) {
        if (m_callbacks.onFileOpened) {
            m_callbacks.onFileOpened(path);
        }
    } else if (path.DirExists()) {
        std::optional<RequestedSelection> selection;
        if (m_listedDirectory.GetDirCount() > 0) {
            wxFileName parent = m_listedDirectory;
            parent.RemoveLastDir();
            if (IsSameFilePath(parent, path)) {
                selection = RequestedSelection{.name = GetLastDirectoryName(m_listedDirectory), .directoryOnly = true};
            }
        }
        if (!selection) {
            selection = RequestedSelection{.name = "..", .directoryOnly = true};
        }
        ListDirectory(path, ScrollBehavior::ResetToTop, std::move(selection));
    }
}

void FileBrowserTreePanel::CopyPath(const wxFileName& path) {
    wxClipboardLocker clipboard;
    if (!clipboard) {
        return;
    }

    wxTheClipboard->SetData(new wxTextDataObject(path.GetFullPath()));
}

void FileBrowserTreePanel::SetClipboardPaths(const std::vector<DeletePrompt>& paths,
                                             FileManagerClipboard::Operation operation) {
    std::vector<wxFileName> files;
    files.reserve(paths.size());
    std::transform(paths.begin(), paths.end(), std::back_inserter(files),
                   [](const DeletePrompt& path) { return path.path; });
    FileManagerClipboard::Set(files, operation);
    m_dataViewTreeCtrl1->Refresh();
}

bool FileBrowserTreePanel::IsItemCut(const wxDataViewItem& item) const {
    if (!item.IsOk() || m_dataViewTreeCtrl1->GetItemText(item) == "..") {
        return false;
    }
    const auto clipboard = FileManagerClipboard::GetFiles();
    if (!clipboard || clipboard->operation != FileManagerClipboard::Operation::Cut) {
        return false;
    }
    const wxFileName itemPath = ResolveItemPath(item);
    if (!itemPath.IsOk()) {
        return false;
    }
    return std::any_of(clipboard->files.begin(), clipboard->files.end(),
                       [&itemPath](const wxFileName& cutPath) { return IsSameFilePath(itemPath, cutPath); });
}

bool FileBrowserTreePanel::CanCut() const {
    return !GetSelectedDeletePaths().empty();
}

bool FileBrowserTreePanel::CanCopy() const {
    return !GetSelectedDeletePaths().empty();
}

bool FileBrowserTreePanel::CanPaste() const {
    return m_currentPath.IsOk() && m_currentPath.DirExists() && FileManagerClipboard::HasFiles();
}

void FileBrowserTreePanel::Cut() {
    SetClipboardPaths(GetSelectedDeletePaths(), FileManagerClipboard::Operation::Cut);
}

void FileBrowserTreePanel::Copy() {
    SetClipboardPaths(GetSelectedDeletePaths(), FileManagerClipboard::Operation::Copy);
}

void FileBrowserTreePanel::Paste() {
    PastePaths(m_currentPath);
}

void FileBrowserTreePanel::HandleCutCommand(wxCommandEvent& event) {
    Cut();
}

void FileBrowserTreePanel::HandleCopyCommand(wxCommandEvent& event) {
    Copy();
}

void FileBrowserTreePanel::HandlePasteCommand(wxCommandEvent& event) {
    Paste();
}

void FileBrowserTreePanel::HandleCancelCommand(wxCommandEvent& event) {
    const auto clipboard = FileManagerClipboard::GetFiles();
    if (clipboard && clipboard->operation == FileManagerClipboard::Operation::Cut) {
        FileManagerClipboard::KeepFiles({});
        m_dataViewTreeCtrl1->Refresh();
        return;
    }
    event.Skip();
}

void FileBrowserTreePanel::HandleUpdateCutCommand(wxUpdateUIEvent& event) {
    event.Enable(CanCut());
}

void FileBrowserTreePanel::HandleUpdateCopyCommand(wxUpdateUIEvent& event) {
    event.Enable(CanCopy());
}

void FileBrowserTreePanel::HandleUpdatePasteCommand(wxUpdateUIEvent& event) {
    event.Enable(CanPaste());
}

wxFileName FileBrowserTreePanel::PasteDestination(const wxDataViewItem& row, const wxFileName& path) const {
    if (row.IsOk() && m_dataViewTreeCtrl1->GetItemText(row) != ".." && path.IsOk() && !path.FileExists() &&
        path.DirExists()) {
        return path;
    }
    return m_currentPath;
}

void FileBrowserTreePanel::PastePaths(const wxFileName& destination) {
    if (!destination.IsOk() || !destination.DirExists()) {
        return;
    }
    const auto clipboard = FileManagerClipboard::GetFiles();
    if (!clipboard) {
        return;
    }
    const auto& files = clipboard->files;
    const bool move = clipboard->operation == FileManagerClipboard::Operation::Cut;
    std::vector<MovePrompt> paths;
    paths.reserve(files.size());
    std::vector<std::filesystem::path> sources;
    sources.reserve(files.size());
    for (const auto& path : files) {
        paths.push_back({path, !path.FileExists() && path.DirExists()});
        sources.push_back(ToFilesystemPath(path.GetFullPath()));
    }
    if (move && m_callbacks.onBeforeMove && !m_callbacks.onBeforeMove(paths)) {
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
        if (paths[index].isDirectory) {
            target.AppendDir(GetLastDirectoryName(paths[index].path));
        } else {
            target.SetFullName(paths[index].path.GetFullName());
        }
        if (result.error == std::errc::file_exists && m_callbacks.onConfirmOverwrite &&
            CanReplaceFile(result.source, result.destination)) {
            if (!m_callbacks.onConfirmOverwrite({files[index], target})) {
                if (move) {
                    remaining.push_back(files[index]);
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
                remaining.push_back(files[index]);
                moveErrors.push_back({files[index], result.error});
            } else {
                copyErrors.push_back({files[index], result.error});
            }
        } else if (move && m_callbacks.onPathMoved) {
            m_callbacks.onPathMoved(paths[index], target);
        } else if (!move && m_callbacks.onPathCopied) {
            m_callbacks.onPathCopied(target);
        }
    }
    if (move) {
        FileManagerClipboard::KeepFiles(std::move(remaining));
    }
    ReloadCurrentDir();
    if (!moveErrors.empty() && m_callbacks.onMoveError) {
        m_callbacks.onMoveError(moveErrors);
    }
    if (!copyErrors.empty() && m_callbacks.onCopyError) {
        m_callbacks.onCopyError(copyErrors);
    }
}

void FileBrowserTreePanel::BeginCreateFile() {
    if (!m_currentPath.IsOk() || !m_currentPath.DirExists() || !IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return;
    }

    DiscardPendingNewFileItem();
    m_dataViewTreeCtrl1->SetFocus();

    const wxDataViewItem root;
    const int count = m_dataViewTreeCtrl1->GetChildCount(root);
    const int insertIndex = FindLastDirectoryIndex() + 1;

    // wxDataViewTreeStore::InsertItem inserts immediately before its reference item.
    wxDataViewItem item;
    if (insertIndex < count) {
        item = m_dataViewTreeCtrl1->InsertItem(root, m_dataViewTreeCtrl1->GetNthChild(root, insertIndex), wxEmptyString,
                                               kDefaultFileIconIndex);
    } else {
        item = m_dataViewTreeCtrl1->AppendItem(root, wxEmptyString, kDefaultFileIconIndex);
    }
    if (!item.IsOk()) {
        return;
    }

    m_pendingNewFileItem = item;
    SelectSearchMatch(item);
    ScrollToIndex(insertIndex);
    m_dataViewTreeCtrl1->EditItem(item, m_dataViewTreeCtrl1->GetColumn(0));
    if (IsMacOsPlatform()) {
        const bool started = wxWindow::FindFocus() == nullptr;
        SetNameEditing(started);
        if (!started) {
            DiscardPendingNewFileItem();
        }
    }
}

void FileBrowserTreePanel::DiscardPendingNewFileItem() {
    if (!m_pendingNewFileItem.IsOk()) {
        return;
    }
    const wxDataViewItem item = std::exchange(m_pendingNewFileItem, wxDataViewItem());
    m_dataViewTreeCtrl1->DeleteItem(item);
}

void FileBrowserTreePanel::CreateFolder() {
    if (!m_callbacks.selectNewFolderName) {
        return;
    }

    const wxFileName parent = m_currentPath;
    std::optional<wxString> previousName;
    while (true) {
        const std::optional<wxString> name = m_callbacks.selectNewFolderName(previousName);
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

        if (!m_callbacks.onCreateFolderError) {
            return;
        }
        m_callbacks.onCreateFolderError({*name, result.error});
    }
}

bool FileBrowserTreePanel::CanRenameItem(const wxDataViewItem& item) const {
    return item.IsOk() && item != m_pendingNewFileItem && IsSameFilePath(m_listedDirectory, m_currentPath) &&
           m_dataViewTreeCtrl1->GetItemText(item) != "..";
}

bool FileBrowserTreePanel::IsEditingName() const {
    // The wxOSX field editor has no associated wxWindow.
    return m_dataViewTreeCtrl1->GetColumn(0)->GetRenderer()->GetEditorCtrl() ||
           (m_editingName && wxWindow::FindFocus() == nullptr);
}

void FileBrowserTreePanel::SetNameEditing(bool editing) {
    if (editing) {
        m_keyboardBindings.ResetTypeAhead();
    }
    m_editingName = editing && IsMacOsPlatform();
    m_keyboardBindings.SetEnabled(KeyboardOperation::OpenItem, !editing);
    m_keyboardBindings.SetEnabled(KeyboardOperation::RenameFile, !editing);
    m_keyboardBindings.SetEnabled(KeyboardOperation::MoveToTrash, !editing);
    m_keyboardBindings.SetEnabled(KeyboardOperation::PermanentlyDelete, !editing);
}

void FileBrowserTreePanel::BeginRename(const wxDataViewItem& item) {
    if (CanRenameItem(item)) {
        m_dataViewTreeCtrl1->SetFocus();
        m_dataViewTreeCtrl1->EditItem(item, m_dataViewTreeCtrl1->GetColumn(0));
        if (IsMacOsPlatform()) {
            m_editingName = wxWindow::FindFocus() == nullptr;
        }
    }
}

void FileBrowserTreePanel::HandleRenameCommand(wxCommandEvent& event) {
    if (IsEditingName() || !ContainsFocus(m_dataViewTreeCtrl1)) {
        event.Skip();
        return;
    }
    if (m_dataViewTreeCtrl1->GetSelectedItemsCount() == 1) {
        BeginRename(m_dataViewTreeCtrl1->GetSelection());
    }
}

void FileBrowserTreePanel::HandleIdle(wxIdleEvent& event) {
    if (IsMacOsPlatform() && m_pendingNewFileItem.IsOk() && !IsEditingName()) {
        SetNameEditing(false);
        DiscardPendingNewFileItem();
    }
    event.Skip();
}

void FileBrowserTreePanel::HandleTreeFocus(wxFocusEvent& event) {
    m_keyboardBindings.ResetTypeAhead();
    // An unchanged wxOSX edit can return focus without an editing-done event.
    SetNameEditing(false);
    if (IsMacOsPlatform() && m_pendingNewFileItem.IsOk()) {
        CallAfter([this, generation = m_treeGeneration] {
            if (generation == m_treeGeneration && !IsEditingName()) {
                DiscardPendingNewFileItem();
            }
        });
    }
    event.Skip();
}

void FileBrowserTreePanel::HandleTreeChar(wxKeyEvent& event) {
    if (!HasFindFocus() || !IsSameFilePath(m_listedDirectory, m_currentPath)) {
        event.Skip();
        return;
    }

    const auto prefix = m_keyboardBindings.HandleTypeAheadKey(event);
    if (!prefix) {
        event.Skip();
        return;
    }
    if (prefix->length() < 2) {
        return;
    }

    const wxDataViewItem root;
    const int count = m_dataViewTreeCtrl1->GetChildCount(root);
    for (int i = 0; i < count; ++i) {
        const wxDataViewItem item = m_dataViewTreeCtrl1->GetNthChild(root, i);
        const wxString name = m_dataViewTreeCtrl1->GetItemText(item);
        if (item == m_pendingNewFileItem || name == ".." || name.Left(prefix->length()).CmpNoCase(*prefix) != 0) {
            continue;
        }

        SelectSearchMatch(item);
        return;
    }
}

void FileBrowserTreePanel::HandleItemStartEditing(wxDataViewEvent& event) {
    const wxDataViewItem item = event.GetItem();
    const bool canEdit = item == m_pendingNewFileItem
                             ? (item.IsOk() && IsSameFilePath(m_listedDirectory, m_currentPath))
                             : CanRenameItem(item);
    if (!canEdit || m_dataViewTreeCtrl1->GetSelectedItemsCount() != 1) {
        event.Veto();
        return;
    }
    SetNameEditing(true);
}

void FileBrowserTreePanel::HandleItemEditingDone(wxDataViewEvent& event) {
    SetNameEditing(false);
    if (m_pendingNewFileItem.IsOk()) {
        CallAfter([this, generation = m_treeGeneration] {
            if (generation == m_treeGeneration) {
                DiscardPendingNewFileItem();
            }
        });
    }
    event.Skip();
}

void FileBrowserTreePanel::HandleNameEdited(const wxDataViewItem& item, const wxString& newName) {
    if (!IsSameFilePath(m_listedDirectory, m_currentPath)) {
        return;
    }
    if (item == m_pendingNewFileItem) {
        const wxDataViewItem pendingItem = std::exchange(m_pendingNewFileItem, wxDataViewItem());
        CallAfter([this, directory = m_listedDirectory, generation = m_treeGeneration, pendingItem, newName] {
            HandleCreateFile(directory, generation, pendingItem, newName);
        });
        return;
    }
    if (!CanRenameItem(item) || m_dataViewTreeCtrl1->GetItemText(item) == newName) {
        return;
    }

    const wxFileName path = ResolveItemPath(item);
    if (!path.IsOk()) {
        return;
    }
    const MovePrompt source{path, path.IsDir(), true};

    // Let the native editor finish before showing a dialog or updating rows.
    CallAfter([this, directory = m_listedDirectory, source, newName] { HandleRename(directory, source, newName); });
}

void FileBrowserTreePanel::HandleCreateFile(const wxFileName& directory, std::uint64_t generation,
                                            const wxDataViewItem& pendingItem, const wxString& newName) {
    if (newName.IsEmpty()) {
        if (generation == m_treeGeneration && pendingItem.IsOk()) {
            m_dataViewTreeCtrl1->DeleteItem(pendingItem);
        }
        return;
    }

    const auto result =
        FileManagerBackend::CreateTextFile(ToFilesystemPath(directory.GetFullPath()), ToFilesystemPath(newName));
    if (!result.Succeeded()) {
        if (generation == m_treeGeneration && pendingItem.IsOk()) {
            m_dataViewTreeCtrl1->DeleteItem(pendingItem);
        }
        if (m_callbacks.onCreateFileError) {
            m_callbacks.onCreateFileError({newName, result.error});
        }
        return;
    }

    if (IsShowingDir(directory)) {
        if (generation == m_treeGeneration && pendingItem.IsOk() && IsSameFilePath(m_listedDirectory, directory)) {
            m_dataViewTreeCtrl1->SetItemText(pendingItem, newName);
        }
        ListDirectory(m_currentPath, ScrollBehavior::ResetToTop, RequestedSelection{.name = newName});
    } else if (generation == m_treeGeneration && pendingItem.IsOk()) {
        m_dataViewTreeCtrl1->DeleteItem(pendingItem);
    }
}

void FileBrowserTreePanel::HandleRename(const wxFileName& directory, const MovePrompt& source,
                                        const wxString& newName) {
    if (m_callbacks.onBeforeMove && !m_callbacks.onBeforeMove({source})) {
        return;
    }

    const wxString oldName = source.isDirectory ? GetLastDirectoryName(source.path) : source.path.GetFullName();
    const auto result =
        FileManagerBackend::Rename(ToFilesystemPath(source.path.GetFullPath()), ToFilesystemPath(newName));
    if (!result.Succeeded()) {
        if (m_callbacks.onRenameError) {
            m_callbacks.onRenameError({oldName, newName, result.error});
        }
        return;
    }

    if (IsShowingDir(directory)) {
        if (IsSameFilePath(m_listedDirectory, directory)) {
            const wxDataViewItem item = FindChildByText(oldName);
            if (item.IsOk()) {
                m_dataViewTreeCtrl1->SetItemText(item, newName);
            }
        }
        ReloadCurrentDir();
    }

    if (m_callbacks.onPathMoved) {
        wxFileName destination = directory;
        if (source.isDirectory) {
            destination.AppendDir(newName);
        } else {
            destination.SetFullName(newName);
        }
        m_callbacks.onPathMoved(source, destination);
    }
}

std::vector<FileBrowserTreePanel::DeletePrompt> FileBrowserTreePanel::GetSelectedDeletePaths() const {
    wxDataViewItemArray selections;
    m_dataViewTreeCtrl1->GetSelections(selections);

    std::vector<DeletePrompt> paths;
    paths.reserve(selections.size());
    for (const wxDataViewItem& item : selections) {
        if (m_dataViewTreeCtrl1->GetItemText(item) == "..") {
            continue;
        }

        const wxFileName path = ResolveItemPath(item);
        if (path.IsOk()) {
            paths.push_back({path, !path.FileExists() && path.DirExists()});
        }
    }
    return paths;
}

void FileBrowserTreePanel::MoveToTrash(const std::vector<DeletePrompt>& paths) {
    if (paths.empty() || !m_callbacks.onConfirmMoveToTrash || !m_callbacks.onConfirmMoveToTrash(paths)) {
        return;
    }

    std::vector<DeleteError> errors;
    for (const DeletePrompt& path : paths) {
        const std::error_code error = MovePathToTrash(path.path);
        if (!error) {
            if (m_callbacks.onPathDeleted) {
                m_callbacks.onPathDeleted(path);
            }
        } else {
            errors.push_back({path.path, path.isDirectory, error});
        }
    }
    if (!errors.empty() && m_callbacks.onDeleteError) {
        m_callbacks.onDeleteError(errors, DeleteMode::Trash);
    }
    ReloadCurrentDir();
}

void FileBrowserTreePanel::PermanentlyDelete(const std::vector<DeletePrompt>& paths) {
    if (paths.empty() || !m_callbacks.onConfirmPermanentlyDelete || !m_callbacks.onConfirmPermanentlyDelete(paths)) {
        return;
    }

    std::vector<std::filesystem::path> sources;
    sources.reserve(paths.size());
    std::transform(paths.begin(), paths.end(), std::back_inserter(sources),
                   [](const DeletePrompt& path) { return ToFilesystemPath(path.path.GetFullPath()); });
    const std::vector<FileManagerBackend::Result> results = FileManagerBackend::DeleteMany(sources);

    std::vector<DeleteError> errors;
    for (std::size_t index = 0; index < paths.size(); ++index) {
        const std::error_code error = results[index].error;
        if (!error) {
            if (m_callbacks.onPathDeleted) {
                m_callbacks.onPathDeleted(paths[index]);
            }
        } else {
            errors.push_back({paths[index].path, paths[index].isDirectory, error});
        }
    }
    if (!errors.empty() && m_callbacks.onDeleteError) {
        m_callbacks.onDeleteError(errors, DeleteMode::Permanent);
    }
    ReloadCurrentDir();
}

void FileBrowserTreePanel::HandleItemContextMenu(wxDataViewEvent& event) {
    const wxDataViewItem item = event.GetItem();
    const wxFileName path = IsSameFilePath(m_listedDirectory, m_currentPath) ? ResolveItemPath(item) : wxFileName{};
    if (path.IsOk() && (m_dataViewTreeCtrl1->GetItemText(item) == ".." || !m_dataViewTreeCtrl1->IsSelected(item))) {
        m_dataViewTreeCtrl1->UnselectAll();
        m_dataViewTreeCtrl1->Select(item);
    }

    ShowBrowserContextMenu(item, path, path.IsOk() ? GetSelectedDeletePaths() : std::vector<DeletePrompt>{});
}

void FileBrowserTreePanel::HandleTrashCommand(wxCommandEvent& event) {
    HandleDeleteCommand(DeleteMode::Trash, event);
}

void FileBrowserTreePanel::HandlePermanentDeleteCommand(wxCommandEvent& event) {
    HandleDeleteCommand(DeleteMode::Permanent, event);
}

void FileBrowserTreePanel::HandleDeleteCommand(DeleteMode mode, wxCommandEvent& event) {
    const bool canConfirm = (mode == DeleteMode::Trash && m_callbacks.onConfirmMoveToTrash) ||
                            (mode == DeleteMode::Permanent && m_callbacks.onConfirmPermanentlyDelete);
    if (!IsEditingName() && ContainsFocus(m_dataViewTreeCtrl1) && canConfirm &&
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

void FileBrowserTreePanel::ShowBrowserContextMenu(const wxDataViewItem& row, const wxFileName& path,
                                                  const std::vector<DeletePrompt>& deletePaths) {
    wxMenu menu;
    wxMenuItem* closeItem = rottools::ui::PrependCloseMenuItem(menu);
    closeItem->SetItemLabel(_("Close Browser"));
    const int closeId = closeItem->GetId();
    menu.AppendSeparator();

    int openId = wxID_NONE;
    int openWithDefaultId = wxID_NONE;
    int copyPathId = wxID_NONE;
    int renameId = wxID_NONE;
    int cutId = wxID_NONE;
    int copyId = wxID_NONE;
    int trashId = wxID_NONE;
    int permanentDeleteId = wxID_NONE;
    const wxFileName directory = m_listedDirectory;
    wxString renameName;
    const long stockLabelFlags = wxSTOCK_WITH_MNEMONIC | wxSTOCK_WITH_ACCELERATOR;
    // Custom IDs avoid macOS applying responder-chain validation for stock
    // commands such as wxID_COPY and disabling the item.
    if (path.IsOk()) {
        if (m_dataViewTreeCtrl1->GetSelectedItemsCount() == 1) {
            wxString openLabel = _("Open");
            if (IsMacOsPlatform()) {
                wxString shortcut = m_keyboardBindings.GetShortcutText(KeyboardOperation::OpenItem);
                if (shortcut.empty()) {
                    shortcut = wxGetStockAccelerator(wxID_OPEN).ToString();
                }
                openLabel += wxS("\t") + shortcut;
            }
            openId = menu.Append(wxID_ANY, openLabel)->GetId();
            if (path.FileExists()) {
                openWithDefaultId = menu.Append(wxID_ANY, _("Open with Default App"))->GetId();
            }
            copyPathId = menu.Append(wxID_ANY, _("Copy Path"))->GetId();
        }
    }
    wxFileName currentFolder = m_currentPath;
    const bool canCopyCurrentFolderPath = currentFolder.IsOk() && currentFolder.MakeAbsolute();
    const int copyCurrentFolderPathId = menu.Append(wxID_ANY, _("Copy Current Folder Path"))->GetId();
    menu.Enable(copyCurrentFolderPathId, canCopyCurrentFolderPath);
    const int newFileId = menu.Append(wxID_ANY, _("New File"))->GetId();
    menu.Enable(newFileId,
                m_currentPath.IsOk() && m_currentPath.DirExists() && IsSameFilePath(m_listedDirectory, m_currentPath));
    const int newFolderId = menu.Append(wxID_ANY, _("New Folder"))->GetId();
    menu.Enable(newFolderId, m_callbacks.selectNewFolderName && m_currentPath.IsOk() && m_currentPath.DirExists());
    menu.AppendSeparator();

    if (path.IsOk()) {
        if (m_dataViewTreeCtrl1->GetSelectedItemsCount() == 1 && CanRenameItem(row)) {
            const wxString label =
                _("Rename") + wxS("\t") + m_keyboardBindings.GetShortcutText(KeyboardOperation::RenameFile);
            renameId = menu.Append(wxID_ANY, label)->GetId();
            renameName = m_dataViewTreeCtrl1->GetItemText(row);
        }
        if (!deletePaths.empty() && m_callbacks.onConfirmMoveToTrash) {
            const wxString trashName = GetTrashName();
            wxString label = wxString::Format(_("Move to %s"), trashName.c_str());
            if (deletePaths.size() > 1) {
                label = wxString::Format(_("Move %zu Items to %s"), deletePaths.size(), trashName.c_str());
            }
            label += wxS("\t") + m_keyboardBindings.GetShortcutText(KeyboardOperation::MoveToTrash);
            trashId = menu.Append(wxID_ANY, label)->GetId();
        }
        if (!deletePaths.empty() && m_callbacks.onConfirmPermanentlyDelete) {
            const wxString label = _("Delete Permanently") + wxS("\t") +
                                   m_keyboardBindings.GetShortcutText(KeyboardOperation::PermanentlyDelete);
            permanentDeleteId = menu.Append(wxID_ANY, label)->GetId();
        }
        if (!deletePaths.empty()) {
            copyId = menu.Append(wxID_ANY, wxGetStockLabel(wxID_COPY, stockLabelFlags))->GetId();
            cutId = menu.Append(wxID_ANY, wxGetStockLabel(wxID_CUT, stockLabelFlags))->GetId();
        }
    }
    const int pasteId = menu.Append(wxID_ANY, wxGetStockLabel(wxID_PASTE, stockLabelFlags))->GetId();
    const wxFileName destination = PasteDestination(row, path);
    menu.Enable(pasteId, destination.IsOk() && destination.DirExists() && FileManagerClipboard::HasFiles());
    menu.AppendSeparator();

    const int homeId = menu.Append(wxID_ANY, _("Home"))->GetId();
    menu.AppendSeparator();

    std::vector<int> fileTypeIds;
    if (!m_fileTypeFilters.empty()) {
        auto* fileTypeMenu = new wxMenu;
        for (std::size_t index = 0; index < m_fileTypeFilters.size(); ++index) {
            wxMenuItem* item = fileTypeMenu->AppendRadioItem(wxID_ANY, m_fileTypeFilters[index].label);
            fileTypeIds.push_back(item->GetId());
            if (static_cast<int>(index) == m_fileTypeSelection) {
                item->Check(true);
            }
        }
        menu.AppendSubMenu(fileTypeMenu, _("File type"));
    }

    const int showHiddenFilesId = menu.AppendCheckItem(wxID_ANY, _("Show hidden files"))->GetId();
    menu.Check(showHiddenFilesId, m_scanOptions.showHiddenFiles);

    const int selection = m_dataViewTreeCtrl1->GetPopupMenuSelectionFromUser(menu);
    if (selection == closeId && m_callbacks.onCloseRequested) {
        m_callbacks.onCloseRequested();
    } else if (path.IsOk() && selection == openId && IsSameFilePath(m_listedDirectory, directory) &&
               IsSameFilePath(m_currentPath, directory)) {
        OpenPath(path);
    } else if (path.IsOk() && openWithDefaultId != wxID_NONE && selection == openWithDefaultId && path.FileExists()) {
        wxLaunchDefaultApplication(path.GetFullPath());
    } else if (path.IsOk() && selection == copyPathId) {
        CopyPath(path);
    } else if (selection == copyCurrentFolderPathId) {
        CopyPath(currentFolder);
    } else if (renameId != wxID_NONE && selection == renameId && IsSameFilePath(m_listedDirectory, directory)) {
        BeginRename(FindChildByText(renameName));
    } else if (cutId != wxID_NONE && selection == cutId) {
        SetClipboardPaths(deletePaths, FileManagerClipboard::Operation::Cut);
    } else if (copyId != wxID_NONE && selection == copyId) {
        SetClipboardPaths(deletePaths, FileManagerClipboard::Operation::Copy);
    } else if (selection == pasteId) {
        PastePaths(destination);
    } else if (trashId != wxID_NONE && selection == trashId) {
        MoveToTrash(deletePaths);
    } else if (permanentDeleteId != wxID_NONE && selection == permanentDeleteId) {
        PermanentlyDelete(deletePaths);
    } else if (selection == newFileId && IsSameFilePath(m_listedDirectory, directory) &&
               IsSameFilePath(m_currentPath, directory)) {
        BeginCreateFile();
    } else if (selection == newFolderId) {
        CreateFolder();
    } else if (selection == homeId && m_callbacks.onHomeRequested) {
        m_callbacks.onHomeRequested();
    } else if (selection == showHiddenFilesId) {
        SetShowHiddenFiles(!m_scanOptions.showHiddenFiles);
    } else if (const auto fileType = std::ranges::find(fileTypeIds, selection); fileType != fileTypeIds.end()) {
        SetFileTypeSelection(static_cast<int>(fileType - fileTypeIds.begin()));
    }
}

bool FileBrowserTreePanel::IsShowingDir(const wxFileName& dir) const {
    return m_currentPath.IsOk() && m_currentPath.SameAs(wxFileName::DirName(dir.GetFullPath()));
}

void FileBrowserTreePanel::ReloadCurrentDir() {
    if (m_currentPath.IsOk() && m_currentPath.DirExists()) {
        // A live reload after an fs event: the list refreshes under the user,
        // so the view must not jump to the top.
        ListDir(m_currentPath, ScrollBehavior::KeepPosition);
    }
}
