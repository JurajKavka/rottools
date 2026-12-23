#include "FilePanePanel.h"

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/dirdlg.h>
#include <wx/intl.h>
#include <wx/msgdlg.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>

#include <string>
#include <system_error>
#include <utility>

#include "FsWatcher.h"
#include "HelperFunctions.h"

namespace {

constexpr int kWatcherReloadDelayMs = 300;

std::optional<std::size_t> MatchPathComponentPrefix(const std::filesystem::path& path,
                                                    const std::filesystem::path& prefix) {
    if (prefix.empty()) {
        return std::nullopt;
    }
    std::size_t depth = 0;
    auto pathIt = path.begin();
    for (const auto& part : prefix) {
        if (part.empty()) {
            continue;
        }
        while (pathIt != path.end() && pathIt->empty()) {
            ++pathIt;
        }
        if (pathIt == path.end() || *pathIt != part) {
            return std::nullopt;
        }
        ++pathIt;
        ++depth;
    }
    return depth > 0 ? std::optional<std::size_t>(depth) : std::nullopt;
}

wxString FormatVolumeChoiceLabel(const AsyncFileManager::VolumeInfo& vol) {
    const wxString mountWx = FromFilesystemPath(vol.mountPoint);
    wxString label;
    if (!vol.label.empty()) {
        label = wxString::FromUTF8(vol.label) + " [" + mountWx + "]";
    } else {
        label = mountWx;
    }
    if (!vol.filesystemName.empty()) {
        label += " (" + wxString::FromUTF8(vol.filesystemName);
        if (vol.totalBytes > 0) {
            label += ", " + FileManagerTreePanel::FormatByteSize(vol.availableBytes) + " free";
        }
        label += ")";
    } else if (vol.totalBytes > 0) {
        label += " (" + FileManagerTreePanel::FormatByteSize(vol.availableBytes) + " free)";
    }
    return label;
}

}  // namespace

FilePanePanel::FilePanePanel(wxWindow* parent, wxString paneName, AsyncFileManager::Manager& manager,
                             wxEvtHandler* operationEventTarget,
                             std::shared_ptr<FileManagerTreePanel::SharedClipboard> sharedClipboard,
                             Callbacks callbacks)
    : wxPanel(parent, wxID_ANY),
      m_paneName(std::move(paneName)),
      m_manager(manager),
      m_callbacks(std::move(callbacks)) {
    auto* rootSizer = new wxBoxSizer(wxVERTICAL);

    // Row 1: Active indicator + Volume choice + Up / Home + List/Tree layout selector.
    auto* topRowSizer = new wxBoxSizer(wxHORIZONTAL);
    m_paneTitleLabel = new wxStaticText(this, wxID_ANY, m_paneName);
    wxFont headerFont = m_paneTitleLabel->GetFont();
    headerFont.SetWeight(wxFONTWEIGHT_BOLD);
    m_paneTitleLabel->SetFont(headerFont);

    m_volumeChoice = new wxChoice(this, wxID_ANY);
    m_upButton = new wxButton(this, wxID_ANY, "..", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_upButton->SetToolTip(_("Go to parent folder"));
    m_homeButton = new wxButton(this, wxID_ANY, _("Home"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_homeButton->SetToolTip(_("Go to home folder"));

    wxArrayString layoutChoices;
    layoutChoices.Add(_("List"));
    layoutChoices.Add(_("Tree"));
    m_layoutChoice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, layoutChoices);
    m_layoutChoice->SetSelection(0);
    m_layoutChoice->SetToolTip(_("Switch between flat list view and hierarchical tree view"));

    topRowSizer->Add(m_paneTitleLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    topRowSizer->Add(m_volumeChoice, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    topRowSizer->Add(m_upButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    topRowSizer->Add(m_homeButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    topRowSizer->Add(m_layoutChoice, 0, wxALIGN_CENTER_VERTICAL);

    // Row 2: Editable directory path bar + Browse + Refresh.
    auto* pathRowSizer = new wxBoxSizer(wxHORIZONTAL);
    m_pathTextCtrl =
        new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
    m_browseDirButton = new wxButton(this, wxID_ANY, "...", wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_browseDirButton->SetToolTip(_("Browse for folder..."));
    m_refreshButton = new wxButton(this, wxID_ANY, _("Refresh"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
    m_refreshButton->SetToolTip(_("Reload current directory"));

    pathRowSizer->Add(m_pathTextCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    pathRowSizer->Add(m_browseDirButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    pathRowSizer->Add(m_refreshButton, 0, wxALIGN_CENTER_VERTICAL);

    rootSizer->Add(topRowSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));
    rootSizer->Add(pathRowSizer, 0, wxEXPAND | wxALL, FromDIP(6));

    // Center: FileManagerTreePanel (starts in FlatList mode with Size, Modified, Created columns).
    m_treePanel = new FileManagerTreePanel(
        this,
        {
            .onFileOpened =
                [this](const wxFileName& path) {
                    if (m_callbacks.onFileOpened) {
                        m_callbacks.onFileOpened(path);
                    }
                },
            .onDirectoryChanged = std::bind_front(&FilePanePanel::HandleTreeDirectoryChanged, this),
            .onHomeRequested = [this]() { m_treePanel->NavigateHome(); },
            .onPaneFocused = std::bind_front(&FilePanePanel::HandleTreePaneFocused, this),
            .onSwitchPaneRequested =
                [this]() {
                    if (m_callbacks.onSwitchPaneRequested) {
                        m_callbacks.onSwitchPaneRequested();
                    }
                },
            .onSelectionSummaryChanged = std::bind_front(&FilePanePanel::HandleTreeSelectionSummaryChanged, this),
            .onClipboardChanged =
                [this]() {
                    if (m_callbacks.onClipboardChanged) {
                        m_callbacks.onClipboardChanged();
                    }
                },
            .onLayoutModeChanged = std::bind_front(&FilePanePanel::HandleTreeLayoutChanged, this),
            .onPreviewFileRequested =
                [this](const wxFileName& path) {
                    if (m_callbacks.onPreviewFileRequested) {
                        m_callbacks.onPreviewFileRequested(path);
                    }
                },
            .onCalculateSizeRequested =
                [this](const std::vector<wxFileName>& dirs) {
                    if (m_callbacks.onCalculateSizeRequested) {
                        m_callbacks.onCalculateSizeRequested(dirs);
                    }
                },
            .onPropertiesRequested =
                [this](const wxFileName& path) {
                    if (m_callbacks.onPropertiesRequested) {
                        m_callbacks.onPropertiesRequested(path);
                    }
                },
            .onAsyncJobSubmitted =
                [this](AsyncFileManager::JobId jobId, AsyncFileManager::OperationKind kind,
                       const wxString& selectName) {
                    if (m_callbacks.onAsyncJobSubmitted) {
                        m_callbacks.onAsyncJobSubmitted(jobId, kind, selectName);
                    }
                },
            .selectNewFolderName = std::bind_front(&FilePanePanel::HandleSelectNewFolderName, this),
            .onConfirmMoveToTrash = std::bind_front(&FilePanePanel::HandleConfirmMoveToTrash, this),
            .onConfirmPermanentlyDelete = std::bind_front(&FilePanePanel::HandleConfirmPermanentlyDelete, this),
        },
        {},
        {
            .layout = FileTreeViewPanel::LayoutMode::FlatList,
            .showMetadataColumns = true,
            .showCreatedColumn = true,
            .showAttributesColumn = false,
            .showCloseInContextMenu = false,
            .sharedManager = &m_manager,
            .operationEventTarget = operationEventTarget,
            .sharedClipboard = std::move(sharedClipboard),
        });

    rootSizer->Add(m_treePanel, 1, wxEXPAND);
    rootSizer->Add(new wxStaticLine(this, wxID_ANY), 0, wxEXPAND);

    // Footer: Selection & item summary + Volume free-space summary.
    auto* footerSizer = new wxBoxSizer(wxHORIZONTAL);
    m_selectionStatsLabel =
        new wxStaticText(this, wxID_ANY, _("0 items"), wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    m_volumeStatsLabel = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_volumeStatsLabel->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));

    footerSizer->Add(m_selectionStatsLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    footerSizer->Add(m_volumeStatsLabel, 0, wxALIGN_CENTER_VERTICAL);
    rootSizer->Add(footerSizer, 0, wxEXPAND | wxALL, FromDIP(5));

    SetSizer(rootSizer);

    m_volumeChoice->Bind(wxEVT_CHOICE, &FilePanePanel::HandleVolumeChoiceSelected, this);
    m_layoutChoice->Bind(wxEVT_CHOICE, &FilePanePanel::HandleLayoutChoiceSelected, this);
    m_upButton->Bind(wxEVT_BUTTON, &FilePanePanel::HandleUpButtonClick, this);
    m_homeButton->Bind(wxEVT_BUTTON, &FilePanePanel::HandleHomeButtonClick, this);
    m_browseDirButton->Bind(wxEVT_BUTTON, &FilePanePanel::HandleBrowseButtonClick, this);
    m_refreshButton->Bind(wxEVT_BUTTON, &FilePanePanel::HandleRefreshButtonClick, this);
    m_pathTextCtrl->Bind(wxEVT_TEXT_ENTER, &FilePanePanel::HandlePathTextEnter, this);

    m_pathTextCtrl->Bind(wxEVT_SET_FOCUS, &FilePanePanel::HandleChildControlFocus, this);
    m_volumeChoice->Bind(wxEVT_SET_FOCUS, &FilePanePanel::HandleChildControlFocus, this);
    m_layoutChoice->Bind(wxEVT_SET_FOCUS, &FilePanePanel::HandleChildControlFocus, this);

    Bind(wxEVT_ASYNC_FM_COMPLETED, &FilePanePanel::HandleAsyncVolumeQueryCompleted, this);

    UpdateActiveHeaderStyling();
}

FilePanePanel::~FilePanePanel() {
    m_dirWatcher.reset();
    m_manager.DetachEventTarget(this);
}

void FilePanePanel::SetActivePaneVisual(bool active) {
    if (m_isActive == active) {
        return;
    }
    m_isActive = active;
    UpdateActiveHeaderStyling();
}

bool FilePanePanel::IsActivePaneVisual() const {
    return m_isActive;
}

void FilePanePanel::UpdateActiveHeaderStyling() {
    if (m_isActive) {
        m_paneTitleLabel->SetLabel(wxString::FromUTF8("● ") + m_paneName);
        m_paneTitleLabel->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
    } else {
        m_paneTitleLabel->SetLabel(m_paneName);
        m_paneTitleLabel->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
    }
    Layout();
    Refresh();
}

void FilePanePanel::SetVolumes(const std::vector<AsyncFileManager::VolumeInfo>& volumes) {
    m_volumes = volumes;
    m_suppressVolumeChoiceEvent = true;
    m_volumeChoice->Clear();
    for (const AsyncFileManager::VolumeInfo& vol : m_volumes) {
        m_volumeChoice->Append(FormatVolumeChoiceLabel(vol));
    }
    m_suppressVolumeChoiceEvent = false;
    SyncVolumeSelectionWithCurrentDir();
}

void FilePanePanel::SetWatcherSuppressed(bool suppressed) {
    m_watcherSuppressed = suppressed;
    if (!m_watcherSuppressed && m_pendingWatcherReload) {
        m_pendingWatcherReload = false;
        ReloadPane();
    }
}

void FilePanePanel::NavigateToDirectory(const wxFileName& directory, const std::optional<wxString>& selectName) {
    if (!directory.IsOk() || !directory.DirExists()) {
        return;
    }
    m_treePanel->ListDir(directory, ScrollBehavior::ResetToTop, selectName);
}

void FilePanePanel::ReloadPane(const std::optional<wxString>& selectName) {
    m_treePanel->ReloadCurrentDir(selectName);
}

void FilePanePanel::RefreshAppearance() {
    SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
    SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW));
    m_volumeStatsLabel->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
    UpdateActiveHeaderStyling();
    m_treePanel->RefreshRows();
}

void FilePanePanel::FocusFileList() {
    m_treePanel->FocusTree();
}

void FilePanePanel::SetLayoutMode(FileTreeViewPanel::LayoutMode mode) {
    if (m_treePanel->GetLayoutMode() == mode) {
        return;
    }
    m_treePanel->SetLayoutMode(mode);
    m_treePanel->ReloadCurrentDir();
    SyncLayoutChoice();
}

FileTreeViewPanel::LayoutMode FilePanePanel::GetLayoutMode() const {
    return m_treePanel->GetLayoutMode();
}

wxFileName FilePanePanel::GetCurrentDirectory() const {
    return m_treePanel->GetCurrentDirectory();
}

FileManagerTreePanel* FilePanePanel::GetTreePanel() const {
    return m_treePanel;
}

void FilePanePanel::UpdateSelectionStatsFooter() {
    const FileManagerTreePanel::DirectoryStats stats = m_treePanel->GetDirectoryStats();
    wxString summary;
    if (stats.selectedCount > 0) {
        summary = wxString::Format(_("%zu selected (%s)  •  "), stats.selectedCount,
                                   FileManagerTreePanel::FormatByteSize(stats.selectedBytes).c_str());
    }
    summary += wxString::Format(_("%zu files, %zu folders (%s)"), stats.fileCount, stats.directoryCount,
                                FileManagerTreePanel::FormatByteSize(stats.totalFileBytes).c_str());
    if (stats.selectedCount == 1) {
        if (const auto meta = m_treePanel->GetActiveItemMetadata(); meta && meta->isSymlink) {
            summary += wxString::FromUTF8("  •  -> ") + FromFilesystemPath(meta->symlinkTarget);
        }
    }
    m_selectionStatsLabel->SetLabel(summary);
}

void FilePanePanel::SyncVolumeSelectionWithCurrentDir() {
    if (m_volumes.empty()) {
        return;
    }
    const wxFileName currentDir = GetCurrentDirectory();
    if (!currentDir.IsOk()) {
        return;
    }

    const std::filesystem::path rawCurrent = ToFilesystemPath(currentDir.GetFullPath());
    std::error_code ec;
    std::filesystem::path currentFs = std::filesystem::weakly_canonical(rawCurrent, ec);
    if (ec) {
        currentFs = rawCurrent.lexically_normal();
    }

    int bestIndex = -1;
    std::size_t bestDepth = 0;
    for (std::size_t i = 0; i < m_volumes.size(); ++i) {
        std::error_code mountEc;
        std::filesystem::path mountFs = std::filesystem::weakly_canonical(m_volumes[i].mountPoint, mountEc);
        if (mountEc) {
            mountFs = m_volumes[i].mountPoint.lexically_normal();
        }
        const auto matchedDepth = MatchPathComponentPrefix(currentFs, mountFs);
        if (matchedDepth.has_value() && *matchedDepth >= bestDepth) {
            bestDepth = *matchedDepth;
            bestIndex = static_cast<int>(i);
        }
    }

    if (bestIndex >= 0) {
        m_suppressVolumeChoiceEvent = true;
        m_volumeChoice->SetSelection(bestIndex);
        m_suppressVolumeChoiceEvent = false;
    }
}

void FilePanePanel::SyncLayoutChoice() {
    m_suppressLayoutChoiceEvent = true;
    m_layoutChoice->SetSelection(m_treePanel->GetLayoutMode() == FileTreeViewPanel::LayoutMode::Tree ? 1 : 0);
    m_suppressLayoutChoiceEvent = false;
}

void FilePanePanel::StartVolumeQuery(const wxFileName& directory) {
    if (!directory.IsOk()) {
        return;
    }
    m_volumeQueryJobId = m_manager.QueryVolumeAsync(ToFilesystemPath(directory.GetFullPath()), this);
}

void FilePanePanel::ResetDirectoryWatcher(const wxFileName& directory) {
    m_dirWatcher.reset();
    m_watchedDirectory.Clear();
    if (directory.IsOk() && directory.DirExists()) {
        const wxFileName normalizedDir = wxFileName::DirName(directory.GetFullPath());
        m_watchedDirectory = normalizedDir;
        m_dirWatcher = std::make_unique<FsWatcher>(
            normalizedDir, std::bind_front(&FilePanePanel::HandleWatcherDirectoryChanged, this), kWatcherReloadDelayMs);
    }
}

std::optional<wxString> FilePanePanel::HandleSelectNewFolderName(const std::optional<wxString>& previousName) {
    const wxFileName currentDir = GetCurrentDirectory();
    wxTextEntryDialog dlg(this, _("Enter name for the new folder:"), _("New Folder (F7)"),
                          previousName.value_or(_("New Folder")));
    if (dlg.ShowModal() != wxID_OK) {
        return std::nullopt;
    }
    const wxString value = dlg.GetValue().Strip(wxString::both);
    if (value.IsEmpty()) {
        return std::nullopt;
    }

    if (currentDir.IsOk()) {
        std::error_code volEc;
        const AsyncFileManager::VolumeInfo vol =
            AsyncFileManager::Manager::QueryVolumeInfoSync(ToFilesystemPath(currentDir.GetFullPath()), volEc);
        std::string diag;
        if (!volEc && !AsyncFileManager::Manager::ValidateNameForVolume(ToFilesystemPath(value), vol, &diag)) {
            const std::filesystem::path sanitized =
                AsyncFileManager::Manager::SanitizeNameForVolume(ToFilesystemPath(value), vol);
            const wxString sanitizedWx = FromFilesystemPath(sanitized);
            wxMessageDialog sanDlg(
                this,
                wxString::Format(_("The folder name \"%s\" is invalid on this volume (%s).\n\nUse \"%s\" instead?"),
                                 value.c_str(), wxString::FromUTF8(diag).c_str(), sanitizedWx.c_str()),
                _("Invalid Folder Name"), wxYES_NO | wxICON_WARNING);
            if (sanDlg.ShowModal() == wxID_YES && !sanitizedWx.IsEmpty()) {
                return sanitizedWx;
            }
            return std::nullopt;
        }
    }
    return value;
}

bool FilePanePanel::HandleConfirmMoveToTrash(const std::vector<FileManagerTreePanel::DeletePrompt>& paths) {
    if (paths.empty()) {
        return false;
    }
    wxString prompt;
    if (paths.size() == 1) {
        const wxString name =
            paths.front().isDirectory ? GetLastDirectoryName(paths.front().path) : paths.front().path.GetFullName();
        prompt = wxString::Format(_("Move \"%s\" to %s?"), name.c_str(), FileManagerTreePanel::GetTrashName().c_str());
    } else {
        prompt = wxString::Format(_("Move %zu selected items to %s?"), paths.size(),
                                  FileManagerTreePanel::GetTrashName().c_str());
    }
    wxMessageDialog dlg(this, prompt, FileManagerTreePanel::GetTrashName(), wxOK | wxCANCEL | wxICON_WARNING);
    return dlg.ShowModal() == wxID_OK;
}

bool FilePanePanel::HandleConfirmPermanentlyDelete(const std::vector<FileManagerTreePanel::DeletePrompt>& paths) {
    if (paths.empty()) {
        return false;
    }
    wxString prompt;
    if (paths.size() == 1) {
        const wxString name =
            paths.front().isDirectory ? GetLastDirectoryName(paths.front().path) : paths.front().path.GetFullName();
        prompt = wxString::Format(_("Permanently delete \"%s\"?\n\nThis action cannot be undone."), name.c_str());
    } else {
        prompt = wxString::Format(_("Permanently delete %zu selected items?\n\nThis action cannot be undone."),
                                  paths.size());
    }
    wxMessageDialog dlg(this, prompt, _("Delete Permanently"), wxOK | wxCANCEL | wxICON_WARNING);
    return dlg.ShowModal() == wxID_OK;
}

void FilePanePanel::HandleTreeDirectoryChanged(const wxFileName& directory) {
    const wxFileName normalizedDir = wxFileName::DirName(directory.GetFullPath());
    const bool directoryChanged = !IsSameFilePath(m_watchedDirectory, normalizedDir);
    if (directoryChanged || !ContainsFocus(m_pathTextCtrl)) {
        m_pathTextCtrl->ChangeValue(directory.GetFullPath());
    }
    m_upButton->Enable(directory.IsOk() && directory.GetDirCount() > 0);
    if (directoryChanged) {
        SyncVolumeSelectionWithCurrentDir();
    }
    StartVolumeQuery(directory);
    if (directoryChanged || !m_dirWatcher) {
        ResetDirectoryWatcher(directory);
    }
    UpdateSelectionStatsFooter();

    if (m_callbacks.onDirectoryChanged) {
        m_callbacks.onDirectoryChanged(directory);
    }
}

void FilePanePanel::HandleTreeSelectionSummaryChanged() {
    UpdateSelectionStatsFooter();
    if (m_callbacks.onSelectionChanged) {
        m_callbacks.onSelectionChanged();
    }
}

void FilePanePanel::HandleTreeLayoutChanged(FileTreeViewPanel::LayoutMode /*layout*/) {
    SyncLayoutChoice();
}

void FilePanePanel::HandleTreePaneFocused() {
    if (m_callbacks.onPaneActivated) {
        m_callbacks.onPaneActivated();
    }
}

void FilePanePanel::HandleChildControlFocus(wxFocusEvent& event) {
    if (m_callbacks.onPaneActivated) {
        m_callbacks.onPaneActivated();
    }
    event.Skip();
}

void FilePanePanel::HandleVolumeChoiceSelected(wxCommandEvent&) {
    if (m_suppressVolumeChoiceEvent) {
        return;
    }
    const int sel = m_volumeChoice->GetSelection();
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_volumes.size()) {
        return;
    }
    const wxFileName mountDir =
        wxFileName::DirName(FromFilesystemPath(m_volumes[static_cast<std::size_t>(sel)].mountPoint));
    if (mountDir.IsOk() && mountDir.DirExists()) {
        NavigateToDirectory(mountDir);
        FocusFileList();
    }
}

void FilePanePanel::HandleLayoutChoiceSelected(wxCommandEvent&) {
    if (m_suppressLayoutChoiceEvent) {
        return;
    }
    const FileTreeViewPanel::LayoutMode mode = (m_layoutChoice->GetSelection() == 1)
                                                   ? FileTreeViewPanel::LayoutMode::Tree
                                                   : FileTreeViewPanel::LayoutMode::FlatList;
    SetLayoutMode(mode);
    FocusFileList();
}

void FilePanePanel::HandleUpButtonClick(wxCommandEvent&) {
    if (m_callbacks.onPaneActivated) {
        m_callbacks.onPaneActivated();
    }
    m_treePanel->NavigateUp();
    FocusFileList();
}

void FilePanePanel::HandleHomeButtonClick(wxCommandEvent&) {
    if (m_callbacks.onPaneActivated) {
        m_callbacks.onPaneActivated();
    }
    m_treePanel->NavigateHome();
    FocusFileList();
}

void FilePanePanel::HandleBrowseButtonClick(wxCommandEvent&) {
    if (m_callbacks.onPaneActivated) {
        m_callbacks.onPaneActivated();
    }
    const wxString startPath = GetCurrentDirectory().IsOk() ? GetCurrentDirectory().GetFullPath() : wxGetHomeDir();
    wxDirDialog dlg(this, _("Select Directory"), startPath, wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
    if (dlg.ShowModal() == wxID_OK) {
        NavigateToDirectory(wxFileName::DirName(dlg.GetPath()));
        FocusFileList();
    }
}

void FilePanePanel::HandleRefreshButtonClick(wxCommandEvent&) {
    if (m_callbacks.onPaneActivated) {
        m_callbacks.onPaneActivated();
    }
    ReloadPane();
    FocusFileList();
}

void FilePanePanel::HandlePathTextEnter(wxCommandEvent&) {
    const wxString typed = m_pathTextCtrl->GetValue().Strip(wxString::both);
    if (typed.IsEmpty()) {
        return;
    }
    wxFileName candidate = wxFileName::DirName(typed);
    if (typed == "~" || typed.StartsWith("~/") || typed.StartsWith("~\\")) {
        candidate = wxFileName::DirName(wxFileName::GetHomeDir() + typed.Mid(1));
    }
    candidate.Normalize(wxPATH_NORM_DOTS | wxPATH_NORM_ABSOLUTE | wxPATH_NORM_TILDE);
    if (!candidate.IsOk() || !candidate.DirExists()) {
        wxMessageBox(wxString::Format(_("Directory does not exist:\n%s"), typed.c_str()), _("Invalid Path"),
                     wxOK | wxICON_WARNING, this);
        m_pathTextCtrl->ChangeValue(GetCurrentDirectory().GetFullPath());
        return;
    }
    NavigateToDirectory(candidate);
    FocusFileList();
}

void FilePanePanel::HandleAsyncVolumeQueryCompleted(AsyncFileManagerResultEvent& event) {
    if (event.jobId != m_volumeQueryJobId) {
        return;
    }
    m_volumeQueryJobId = 0;
    if (!event.Succeeded() || !event.volumeInfo.has_value()) {
        m_volumeStatsLabel->SetLabel(wxEmptyString);
        return;
    }

    const AsyncFileManager::VolumeInfo& vol = *event.volumeInfo;
    wxString summary;
    if (!vol.filesystemName.empty()) {
        summary += wxString::FromUTF8(vol.filesystemName);
    }
    if (vol.capabilities.readOnly) {
        summary += " [RO]";
    } else if (vol.capabilities.removable) {
        summary += " [Removable]";
    }
    if (vol.totalBytes > 0) {
        if (!summary.IsEmpty()) {
            summary += wxString::FromUTF8("  •  ");
        }
        summary += wxString::Format(_("%s free / %s"), FileManagerTreePanel::FormatByteSize(vol.availableBytes).c_str(),
                                    FileManagerTreePanel::FormatByteSize(vol.totalBytes).c_str());
    }
    m_volumeStatsLabel->SetLabel(summary);
    Layout();
}

void FilePanePanel::HandleWatcherDirectoryChanged() {
    if (m_watcherSuppressed) {
        m_pendingWatcherReload = true;
        return;
    }
    ReloadPane();
}
