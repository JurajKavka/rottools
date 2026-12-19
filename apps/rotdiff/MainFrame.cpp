#include "MainFrame.h"

#include <wx/aboutdlg.h>
#include <wx/app.h>
#include <wx/artprov.h>
#include <wx/choice.h>
#include <wx/dirdlg.h>
#include <wx/fontdlg.h>
#include <wx/intl.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/statusbr.h>
#include <wx/stockitem.h>
#include <wx/toolbar.h>
#include <wx/utils.h>

#include <algorithm>
#include <functional>
#include <utility>

#if !defined(__WXOSX__) && __has_include("AppIconData.h")
#include "AppIcon.h"
#include "AppIconData.h"
#define ROTDIFF_HAS_APP_ICON_DATA 1
#endif
#include "AppConfigFunctions.h"
#include "FsWatcher.h"
#include "HelperFunctions.h"
#include "version.h"

namespace {

constexpr auto kApplicationTitle = "ROT Diff";
constexpr int kRefreshDebounceMs = 150;

enum {
    kIdNewWindow = wxID_HIGHEST + 1,
    kIdRefresh,
    kIdOpenExternal,
    kIdToggleSidebar,
    kIdViewTree,
    kIdViewFlat,
    kIdExpandAll,
    kIdCollapseAll,
    kIdScopeAll,
    kIdScopeUnstaged,
    kIdScopeStaged,
    kIdScopeChoice,
    kIdWordWrap,
    kIdNextChange,
    kIdPreviousChange,
    kIdNextFile,
    kIdPreviousFile,
    kIdToggleReviewed,
    kIdClearReviewed,
    kIdFont,
#if defined(wxMAJOR_VERSION) && ((wxMAJOR_VERSION > 3) || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION >= 3))
    kIdAppearanceSystem,
    kIdAppearanceLight,
    kIdAppearanceDark,
#endif
};

#if defined(wxMAJOR_VERSION) && ((wxMAJOR_VERSION > 3) || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION >= 3))
rottools::AppAppearance& ActiveAppearanceStorage() {
    static rottools::AppAppearance active = rottools::AppAppearance::System;
    return active;
}

wxApp::Appearance ToWxAppearance(rottools::AppAppearance appearance) {
    switch (appearance) {
        case rottools::AppAppearance::Light:
            return wxApp::Appearance::Light;
        case rottools::AppAppearance::Dark:
            return wxApp::Appearance::Dark;
        case rottools::AppAppearance::System:
            return wxApp::Appearance::System;
    }
    return wxApp::Appearance::System;
}

wxApp::AppearanceResult ApplyWxAppearance(rottools::AppAppearance appearance) {
    if (wxAppBase* app = wxApp::GetGUIInstance()) {
        return app->SetAppearance(ToWxAppearance(appearance));
    }
    return wxApp::AppearanceResult::Failure;
}
#endif

wxString PathToWxString(const std::filesystem::path& path) {
    const auto u8 = path.u8string();
    return wxString::FromUTF8(reinterpret_cast<const char*>(u8.data()), u8.size());
}

wxFileName ToWxFileName(const std::filesystem::path& path) {
    return wxFileName(PathToWxString(path));
}

wxFileName ToWxDirName(const std::filesystem::path& path) {
    return wxFileName::DirName(PathToWxString(path));
}

}  // namespace

MainFrame::MainFrame(wxWindow* parent, const wxFileName& initialDirectory)
    : wxFrame(parent, wxID_ANY, kApplicationTitle, wxDefaultPosition, wxSize(1200, 760)) {
#ifdef ROTDIFF_HAS_APP_ICON_DATA
    SetIcons(rottools::MakeIconBundle(kAppIconPngs, kAppIconPngCount));
#endif
    m_sidebarWidth = FromDIP(320);
    m_refreshTimer.SetOwner(this);

    SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
    SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW));

    BuildMenuBar();
    BuildToolBar();
    m_statusBar = CreateStatusBar(3, wxSTB_SIZEGRIP, wxID_ANY);
    const int statusWidths[] = {-2, -1, -1};
    m_statusBar->SetStatusWidths(3, statusWidths);

    m_mainSplitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_3D | wxSP_LIVE_UPDATE);
    m_changedFilesPanel = new ChangedFilesPanel(
        m_mainSplitter,
        {
            .onCloseRequested = std::bind_front(&MainFrame::HandleChangedFilesCloseRequested, this),
            .onFileSelected = std::bind_front(&MainFrame::HandleChangedFileSelected, this),
            .onFileActivated = std::bind_front(&MainFrame::HandleChangedFileActivated, this),
            .onToggleReviewedRequested = std::bind_front(&MainFrame::HandleToggleReviewedForPaths, this),
            .onOpenExternalRequested = std::bind_front(&MainFrame::HandleOpenExternalFileRequested, this),
            .onLayoutModeChanged = std::bind_front(&MainFrame::HandleChangedFilesLayoutChanged, this),
            .onRefreshRequested = [this]() { RefreshRepository(true); },
        },
        m_treeLayout);

    m_diffSplitPanel = new DiffSplitPanel(m_mainSplitter, std::bind_front(&MainFrame::HandleDiffStatsChanged, this));
    m_diffSplitPanel->SetEditorFont(rottools::LoadEditorFont(m_diffSplitPanel->GetEditorFont()));

    PopulateFileBrowserKeyboardLayoutMenu();

    m_mainSplitter->SetMinimumPaneSize(FromDIP(220));
    m_mainSplitter->SplitVertically(m_changedFilesPanel, m_diffSplitPanel, m_sidebarWidth);

    auto* mainSizer = new wxBoxSizer(wxHORIZONTAL);
    mainSizer->Add(m_mainSplitter, 1, wxEXPAND | wxALL, 0);
    SetSizer(mainSizer);
    Layout();
    Centre(wxBOTH);

    Bind(wxEVT_MENU, &MainFrame::HandleOpenRepoMenuItemClick, this, wxID_OPEN);
    Bind(wxEVT_MENU, &MainFrame::HandleNewWindowMenuItemClick, this, kIdNewWindow);
    Bind(wxEVT_MENU, &MainFrame::HandleRefreshMenuItemClick, this, kIdRefresh);
    Bind(wxEVT_MENU, &MainFrame::HandleOpenExternalMenuItemClick, this, kIdOpenExternal);
    Bind(wxEVT_MENU, &MainFrame::HandleCloseMenuItemClick, this, wxID_CLOSE);
    Bind(wxEVT_MENU, &MainFrame::HandleAboutMenuItemClick, this, wxID_ABOUT);

    Bind(wxEVT_MENU, &MainFrame::HandleCopyMenuItemClick, this, wxID_COPY);
    Bind(wxEVT_MENU, &MainFrame::HandleSelectAllMenuItemClick, this, wxID_SELECTALL);
    Bind(wxEVT_MENU, &MainFrame::HandleFindMenuItemClick, this, wxID_FIND);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateCopyMenuItem, this, wxID_COPY);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateSelectAllMenuItem, this, wxID_SELECTALL);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateFindMenuItem, this, wxID_FIND);

    Bind(wxEVT_FIND, &MainFrame::HandleFindDialogFind, this);
    Bind(wxEVT_FIND_NEXT, &MainFrame::HandleFindDialogFind, this);
    Bind(wxEVT_FIND_CLOSE, &MainFrame::HandleFindDialogClose, this);

    Bind(wxEVT_MENU, &MainFrame::HandleToggleSidebarMenuItemClick, this, kIdToggleSidebar);
    Bind(wxEVT_MENU, &MainFrame::HandleTreeViewMenuItemClick, this, kIdViewTree);
    Bind(wxEVT_MENU, &MainFrame::HandleFlatViewMenuItemClick, this, kIdViewFlat);
    Bind(wxEVT_MENU, &MainFrame::HandleExpandAllMenuItemClick, this, kIdExpandAll);
    Bind(wxEVT_MENU, &MainFrame::HandleCollapseAllMenuItemClick, this, kIdCollapseAll);
    Bind(wxEVT_MENU, &MainFrame::HandleScopeMenuItemClick, this, kIdScopeAll);
    Bind(wxEVT_MENU, &MainFrame::HandleScopeMenuItemClick, this, kIdScopeUnstaged);
    Bind(wxEVT_MENU, &MainFrame::HandleScopeMenuItemClick, this, kIdScopeStaged);
    Bind(wxEVT_CHOICE, &MainFrame::HandleScopeChoiceChanged, this, kIdScopeChoice);
    Bind(wxEVT_MENU, &MainFrame::HandleWordWrapMenuItemClick, this, kIdWordWrap);

    Bind(wxEVT_MENU, &MainFrame::HandleNextChangeMenuItemClick, this, kIdNextChange);
    Bind(wxEVT_MENU, &MainFrame::HandlePreviousChangeMenuItemClick, this, kIdPreviousChange);
    Bind(wxEVT_MENU, &MainFrame::HandleNextFileMenuItemClick, this, kIdNextFile);
    Bind(wxEVT_MENU, &MainFrame::HandlePreviousFileMenuItemClick, this, kIdPreviousFile);
    Bind(wxEVT_MENU, &MainFrame::HandleToggleReviewedMenuItemClick, this, kIdToggleReviewed);
    Bind(wxEVT_MENU, &MainFrame::HandleClearReviewedMenuItemClick, this, kIdClearReviewed);

    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateChangeNavMenuItem, this, kIdNextChange);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateChangeNavMenuItem, this, kIdPreviousChange);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateFileNavMenuItem, this, kIdNextFile);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateFileNavMenuItem, this, kIdPreviousFile);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateSelectedFileMenuItem, this, kIdToggleReviewed);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateSelectedFileMenuItem, this, kIdOpenExternal);

    Bind(wxEVT_MENU, &MainFrame::HandleFontMenuItemClick, this, kIdFont);
#if defined(wxMAJOR_VERSION) && ((wxMAJOR_VERSION > 3) || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION >= 3))
    Bind(wxEVT_MENU, &MainFrame::HandleAppearanceMenuItemClick, this, kIdAppearanceSystem);
    Bind(wxEVT_MENU, &MainFrame::HandleAppearanceMenuItemClick, this, kIdAppearanceLight);
    Bind(wxEVT_MENU, &MainFrame::HandleAppearanceMenuItemClick, this, kIdAppearanceDark);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateAppearanceMenuItem, this, kIdAppearanceSystem);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateAppearanceMenuItem, this, kIdAppearanceLight);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateAppearanceMenuItem, this, kIdAppearanceDark);
#endif
    Bind(wxEVT_TIMER, &MainFrame::HandleRefreshTimer, this, m_refreshTimer.GetId());
    Bind(wxEVT_ACTIVATE, &MainFrame::HandleFrameActivate, this);
    Bind(wxEVT_SYS_COLOUR_CHANGED, &MainFrame::HandleSystemColourChanged, this);
#ifdef __WXOSX__
    Bind(wxEVT_MENU_HIGHLIGHT, &MainFrame::HandleMenuHighlight, this);
#endif

    wxFileName startDir = initialDirectory;
    if (!startDir.IsOk() || !startDir.DirExists()) {
        startDir = wxFileName::DirName(wxGetCwd());
    }
    CallAfter([this, startDir]() { OpenRepository(startDir); });
}

MainFrame::~MainFrame() {
    m_refreshTimer.Stop();
    m_selectedFileWatcher.reset();
    m_gitMetaWatcher.reset();
    if (m_findDialog != nullptr) {
        m_findDialog->Destroy();
        m_findDialog = nullptr;
    }
}

void MainFrame::BuildMenuBar() {
    auto* menuBar = new wxMenuBar();
    const long stockLabelFlags = wxSTOCK_WITH_MNEMONIC | wxSTOCK_WITH_ACCELERATOR;

    m_fileMenu = new wxMenu();
    m_fileMenu->Append(wxID_OPEN, _("&Open Repository...\tCtrl+O"));
    m_fileMenu->Append(kIdNewWindow, _("New Window\tCtrl+Shift+N"));
    m_fileMenu->AppendSeparator();
    m_fileMenu->Append(kIdRefresh, _("&Refresh\tCtrl+R"));
    m_fileMenu->Append(kIdOpenExternal, _("Open Selected File in Default App"));
    m_fileMenu->AppendSeparator();
    m_fileMenu->Append(wxID_CLOSE, _("&Close\tCtrl+W"));
    menuBar->Append(m_fileMenu, _("File"));

    m_editMenu = new wxMenu();
    m_editMenu->Append(wxID_COPY, wxGetStockLabel(wxID_COPY, stockLabelFlags));
    m_editMenu->Append(wxID_SELECTALL, wxGetStockLabel(wxID_SELECTALL, stockLabelFlags));
    m_editMenu->AppendSeparator();
    m_editMenu->Append(wxID_FIND, wxGetStockLabel(wxID_FIND, stockLabelFlags));
    menuBar->Append(m_editMenu, _("Edit"));

    m_viewMenu = new wxMenu();
    m_toggleSidebarMenuItem = m_viewMenu->AppendCheckItem(kIdToggleSidebar, _("Changed Files Sidebar\tCtrl+B"));
    m_toggleSidebarMenuItem->Check(true);
    m_viewMenu->AppendSeparator();
    m_treeViewMenuItem = m_viewMenu->AppendRadioItem(kIdViewTree, _("View as Tree"));
    m_flatViewMenuItem = m_viewMenu->AppendRadioItem(kIdViewFlat, _("View as List"));
    m_treeViewMenuItem->Check(true);
    m_viewMenu->Append(kIdExpandAll, _("Expand All Folders"));
    m_viewMenu->Append(kIdCollapseAll, _("Collapse All Folders"));
    m_viewMenu->AppendSeparator();

    auto* scopeMenu = new wxMenu();
    m_scopeAllMenuItem = scopeMenu->AppendRadioItem(kIdScopeAll, _("All Changes (HEAD vs Working Tree)"));
    m_scopeUnstagedMenuItem = scopeMenu->AppendRadioItem(kIdScopeUnstaged, _("Unstaged (Index vs Working Tree)"));
    m_scopeStagedMenuItem = scopeMenu->AppendRadioItem(kIdScopeStaged, _("Staged (HEAD vs Index)"));
    m_scopeAllMenuItem->Check(true);
    m_viewMenu->AppendSubMenu(scopeMenu, _("Compare Scope"));

    m_viewMenu->AppendSeparator();
    m_wordWrapMenuItem = m_viewMenu->AppendCheckItem(kIdWordWrap, _("Word Wrap"));
    m_wordWrapMenuItem->Check(false);
    menuBar->Append(m_viewMenu, _("View"));

    m_reviewMenu = new wxMenu();
    m_reviewMenu->Append(kIdNextChange, _("Next Change\tF7"));
    m_reviewMenu->Append(kIdPreviousChange, _("Previous Change\tShift+F7"));
    m_reviewMenu->AppendSeparator();
    m_reviewMenu->Append(kIdNextFile, _("Next File\tAlt+Down"));
    m_reviewMenu->Append(kIdPreviousFile, _("Previous File\tAlt+Up"));
    m_reviewMenu->AppendSeparator();
    m_reviewMenu->Append(kIdToggleReviewed, _("Toggle Reviewed\tCtrl+Shift+M"));
    m_reviewMenu->Append(kIdClearReviewed, _("Clear Reviewed Marks"));
    menuBar->Append(m_reviewMenu, _("Review"));

    m_settingsMenu = new wxMenu();
    m_settingsMenu->Append(kIdFont, _("Font..."));
#if defined(wxMAJOR_VERSION) && ((wxMAJOR_VERSION > 3) || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION >= 3))
    auto* appearanceMenu = new wxMenu();
    appearanceMenu->AppendRadioItem(kIdAppearanceSystem, _("Follow System"));
    appearanceMenu->AppendRadioItem(kIdAppearanceLight, _("Light"));
    appearanceMenu->AppendRadioItem(kIdAppearanceDark, _("Dark"));
    m_settingsMenu->AppendSubMenu(appearanceMenu, _("Appearance"));
#endif
    menuBar->Append(m_settingsMenu, _("Settings"));

    m_helpMenu = new wxMenu();
    m_helpMenu->Append(wxID_ABOUT, _("About ROT Diff"));
    menuBar->Append(m_helpMenu, _("Help"));

    SetMenuBar(menuBar);
}

void MainFrame::BuildToolBar() {
    m_toolBar = CreateToolBar(wxTB_HORIZONTAL | wxTB_TEXT, wxID_ANY);

    m_toolBar->AddTool(wxID_OPEN, _("Open Repo"), wxArtProvider::GetBitmap(wxART_FILE_OPEN, wxART_TOOLBAR),
                       _("Open Git repository"));
    m_toolBar->AddTool(kIdRefresh, _("Refresh"), wxArtProvider::GetBitmap(wxART_REFRESH, wxART_TOOLBAR),
                       _("Refresh git status and diff"));
    m_toolBar->AddSeparator();

    m_scopeChoice = new wxChoice(m_toolBar, kIdScopeChoice);
    m_scopeChoice->Append(_("All Changes (HEAD vs Working)"));
    m_scopeChoice->Append(_("Unstaged (Index vs Working)"));
    m_scopeChoice->Append(_("Staged (HEAD vs Index)"));
    m_scopeChoice->SetSelection(0);
    m_toolBar->AddControl(m_scopeChoice, _("Compare Scope"));

    m_toolBar->AddSeparator();
    m_toolBar->AddTool(kIdPreviousChange, _("Prev Change"), wxArtProvider::GetBitmap(wxART_GO_UP, wxART_TOOLBAR),
                       _("Jump to previous diff hunk"));
    m_toolBar->AddTool(kIdNextChange, _("Next Change"), wxArtProvider::GetBitmap(wxART_GO_DOWN, wxART_TOOLBAR),
                       _("Jump to next diff hunk"));
    m_toolBar->AddSeparator();
    m_toolBar->AddTool(kIdPreviousFile, _("Prev File"), wxArtProvider::GetBitmap(wxART_GO_BACK, wxART_TOOLBAR),
                       _("Select previous changed file"));
    m_toolBar->AddTool(kIdNextFile, _("Next File"), wxArtProvider::GetBitmap(wxART_GO_FORWARD, wxART_TOOLBAR),
                       _("Select next changed file"));
    m_toolBar->AddSeparator();
    m_toolBar->AddTool(kIdToggleReviewed, _("Reviewed"), wxArtProvider::GetBitmap(wxART_TICK_MARK, wxART_TOOLBAR),
                       _("Mark or unmark current file as reviewed"));

    m_toolBar->Realize();
}

void MainFrame::PopulateFileBrowserKeyboardLayoutMenu() {
#ifdef __WXOSX__
    auto* layoutMenu = new wxMenu();
    m_macFileBrowserKeys = layoutMenu->AppendRadioItem(wxID_ANY, _("macOS"));
    m_windowsStyleFileBrowserKeys = layoutMenu->AppendRadioItem(wxID_ANY, _("Windows-style"));
    m_settingsMenu->AppendSubMenu(layoutMenu, _("File Browser Keyboard Layout"));
    Bind(wxEVT_MENU, &MainFrame::HandleFileBrowserKeyboardLayout, this, m_macFileBrowserKeys->GetId());
    Bind(wxEVT_MENU, &MainFrame::HandleFileBrowserKeyboardLayout, this, m_windowsStyleFileBrowserKeys->GetId());
    SetFileBrowserKeyboardLayout(rottools::LoadMacOsStyleFileBrowserKeys());
#endif
}

void MainFrame::SetFileBrowserKeyboardLayout(bool macOsStyle) {
    const auto layout = macOsStyle ? FileBrowserKeyboardLayout::MacOsStyle : FileBrowserKeyboardLayout::LinuxStyle;
    m_changedFilesPanel->SetKeyboardLayout(layout);
    if (m_macFileBrowserKeys != nullptr) {
        m_macFileBrowserKeys->Check(macOsStyle);
    }
    if (m_windowsStyleFileBrowserKeys != nullptr) {
        m_windowsStyleFileBrowserKeys->Check(!macOsStyle);
    }
}

void MainFrame::ApplyConfiguredAppearance() {
#if defined(wxMAJOR_VERSION) && ((wxMAJOR_VERSION > 3) || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION >= 3))
    const rottools::AppAppearance appearance = rottools::LoadAppAppearance();
    ActiveAppearanceStorage() = appearance;
    if (appearance != rottools::AppAppearance::System) {
        (void)ApplyWxAppearance(appearance);
    }
#endif
}

void MainFrame::OpenRepository(const wxFileName& directory) {
    wxFileName resolved = directory;
    if (!resolved.IsOk() || !resolved.DirExists()) {
        resolved = wxFileName::DirName(wxGetCwd());
    }
    resolved.MakeAbsolute();
    m_requestedDirectory = wxFileName::DirName(resolved.GetFullPath());

    m_reviewedPaths.clear();
    m_selectedFilePath.reset();
    m_changedFiles.clear();

    m_repoInfo = GitRepository::InspectRepository(ToFilesystemPath(m_requestedDirectory.GetFullPath()));
    UpdateGitMetaWatcher();
    RefreshRepository(true);
}

void MainFrame::RefreshRepository(bool reloadSelectedFile) {
    if (!m_repoInfo.isGitRepo) {
        m_changedFiles.clear();
        m_selectedFilePath.reset();
        m_selectedFileWatcher.reset();
        m_changedFilesPanel->ClearChangedFiles();
        m_diffSplitPanel->ShowMessage(_("Not a Git Repository"),
                                      m_repoInfo.errorMessage + "\n" + m_requestedDirectory.GetFullPath() + "\n\n" +
                                          _("Choose File -> Open Repository... to open a Git working tree."));
        UpdateWindowTitle();
        UpdateStatusBar();
        return;
    }

    // Re-inspect branch name in case HEAD switched externally.
    const GitRepoInfo refreshedInfo = GitRepository::InspectRepository(m_repoInfo.repoRoot);
    if (refreshedInfo.isGitRepo) {
        m_repoInfo = refreshedInfo;
    }

    wxString statusError;
    m_changedFiles = GitRepository::ListChangedFiles(m_repoInfo.repoRoot, m_compareScope, &statusError);
    if (!statusError.IsEmpty()) {
        m_selectedFileWatcher.reset();
        m_changedFilesPanel->ClearChangedFiles();
        m_diffSplitPanel->ShowMessage(_("Git Status Failed"), statusError);
        UpdateWindowTitle();
        UpdateStatusBar();
        return;
    }

    std::optional<std::string> preferred;
    if (m_selectedFilePath && FindChangedFileByPath(*m_selectedFilePath) != nullptr) {
        preferred = m_selectedFilePath;
    }

    PopulateChangedFilesTree(preferred);

    if (m_changedFiles.empty()) {
        m_selectedFilePath.reset();
        m_selectedFileWatcher.reset();
        m_diffSplitPanel->ShowMessage(_("No Changed Files"),
                                      wxString::Format(_("Working tree is clean for %s."),
                                                       GitRepository::GetScopeDescription(m_compareScope).c_str()));
    } else {
        if (!preferred) {
            const std::vector<std::string> paths = m_changedFilesPanel->GetAllFilePaths();
            if (!paths.empty()) {
                m_selectedFilePath = paths.front();
                (void)m_changedFilesPanel->SelectFile(paths.front(), false);
            }
        }
        if (reloadSelectedFile) {
            LoadSelectedFileDiff();
        }
    }

    UpdateSelectedFileWatcher();
    UpdateWindowTitle();
    UpdateStatusBar();
}

void MainFrame::PopulateChangedFilesTree(const std::optional<std::string>& preferredSelection) {
    m_changedFilesPanel->SetChangedFiles(m_changedFiles, m_compareScope, m_reviewedPaths, preferredSelection);
}

void MainFrame::LoadSelectedFileDiff() {
    if (!m_repoInfo.isGitRepo || !m_selectedFilePath) {
        return;
    }
    const GitChangedFile* file = FindChangedFileByPath(*m_selectedFilePath);
    if (file == nullptr) {
        return;
    }
    const GitFileComparison comparison = GitRepository::LoadFileComparison(m_repoInfo, *file, m_compareScope);
    m_diffSplitPanel->ShowComparison(comparison);
}

void MainFrame::UpdateSelectedFileWatcher() {
    m_selectedFileWatcher.reset();
    if (!m_repoInfo.isGitRepo || !m_selectedFilePath) {
        return;
    }
    const wxFileName fileName =
        ToWxFileName(m_repoInfo.repoRoot / ToFilesystemPath(wxString::FromUTF8(*m_selectedFilePath)));
    if (fileName.IsOk() && fileName.FileExists()) {
        m_selectedFileWatcher =
            std::make_unique<FsWatcher>(fileName, std::bind_front(&MainFrame::ScheduleRefresh, this));
    }
}

void MainFrame::UpdateGitMetaWatcher() {
    m_gitMetaWatcher.reset();
    if (!m_repoInfo.isGitRepo) {
        return;
    }
    const std::filesystem::path gitDir = m_repoInfo.repoRoot / ".git";
    std::error_code ec;
    if (std::filesystem::is_directory(gitDir, ec)) {
        m_gitMetaWatcher =
            std::make_unique<FsWatcher>(ToWxDirName(gitDir), std::bind_front(&MainFrame::ScheduleRefresh, this));
    }
}

void MainFrame::UpdateWindowTitle() {
    if (!m_repoInfo.isGitRepo) {
        SetTitle(kApplicationTitle);
        return;
    }
    const wxString repoName = PathToWxString(m_repoInfo.repoRoot.filename());
    wxString title = repoName + " (" + m_repoInfo.branchName + ")";
    if (m_selectedFilePath) {
        title = wxString::FromUTF8(*m_selectedFilePath) + wxString::FromUTF8(" — ") + title;
    }
    SetTitle(title + wxString::FromUTF8(" — ") + kApplicationTitle);
}

void MainFrame::UpdateStatusBar() {
    if (!m_repoInfo.isGitRepo) {
        m_statusBar->SetStatusText(_("No Git repository"), 0);
        m_statusBar->SetStatusText(wxEmptyString, 1);
        m_statusBar->SetStatusText(wxEmptyString, 2);
        return;
    }

    const wxString repoName = PathToWxString(m_repoInfo.repoRoot.filename());
    m_statusBar->SetStatusText(
        wxString::Format(wxString::FromUTF8("%s (%s)  •  %s"), repoName.c_str(), m_repoInfo.branchName.c_str(),
                         GitRepository::GetScopeDescription(m_compareScope).c_str()),
        0);

    const std::size_t reviewedCount = static_cast<std::size_t>(std::ranges::count_if(
        m_changedFiles, [this](const GitChangedFile& file) { return m_reviewedPaths.contains(file.path); }));
    m_statusBar->SetStatusText(wxString::Format(_("%zu changed  (%zu reviewed)"), m_changedFiles.size(), reviewedCount),
                               1);

    const DiffSplitPanel::Stats stats = m_diffSplitPanel->GetStats();
    if (!stats.showingDiff) {
        m_statusBar->SetStatusText(wxEmptyString, 2);
    } else if (stats.hunkCount == 0) {
        m_statusBar->SetStatusText(_("0 hunks"), 2);
    } else {
        m_statusBar->SetStatusText(wxString::Format(_("Hunk %d / %d   (+%d -%d)"), stats.currentHunkIndex + 1,
                                                    stats.hunkCount, stats.addedLines, stats.deletedLines),
                                   2);
    }
}

void MainFrame::ScheduleRefresh() {
    m_refreshTimer.StartOnce(kRefreshDebounceMs);
}

const GitChangedFile* MainFrame::FindChangedFileByPath(const std::string& path) const {
    const auto it =
        std::ranges::find_if(m_changedFiles, [&path](const GitChangedFile& file) { return file.path == path; });
    return it == m_changedFiles.end() ? nullptr : &(*it);
}

std::optional<std::string> MainFrame::GetRelativeFilePath(int offset) const {
    const std::vector<std::string> paths = m_changedFilesPanel->GetAllFilePaths();
    if (paths.empty()) {
        return std::nullopt;
    }
    if (!m_selectedFilePath) {
        return paths.front();
    }
    const auto it = std::ranges::find(paths, *m_selectedFilePath);
    if (it == paths.end()) {
        return paths.front();
    }
    const int count = static_cast<int>(paths.size());
    const int currentIdx = static_cast<int>(it - paths.begin());
    const int nextIdx = ((currentIdx + offset) % count + count) % count;
    return paths[static_cast<std::size_t>(nextIdx)];
}

void MainFrame::SelectRelativeFile(int offset) {
    const auto nextPath = GetRelativeFilePath(offset);
    if (!nextPath) {
        return;
    }
    (void)m_changedFilesPanel->SelectFile(*nextPath, true);
}

void MainFrame::HandleOpenRepoMenuItemClick(wxCommandEvent&) {
    const wxString defaultDir =
        m_repoInfo.isGitRepo ? PathToWxString(m_repoInfo.repoRoot) : m_requestedDirectory.GetFullPath();
    wxDirDialog dialog(this, _("Open Git Repository"), defaultDir, wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
    if (dialog.ShowModal() == wxID_OK) {
        OpenRepository(wxFileName::DirName(dialog.GetPath()));
    }
}

void MainFrame::HandleNewWindowMenuItemClick(wxCommandEvent&) {
    const wxFileName dir = m_repoInfo.isGitRepo ? ToWxDirName(m_repoInfo.repoRoot) : m_requestedDirectory;
    (new MainFrame(nullptr, dir))->Show(true);
}

void MainFrame::HandleRefreshMenuItemClick(wxCommandEvent&) {
    m_changedFilesPanel->ClearChangedFiles();
    RefreshRepository(true);
}

void MainFrame::HandleOpenExternalMenuItemClick(wxCommandEvent&) {
    if (m_selectedFilePath) {
        HandleOpenExternalFileRequested(*m_selectedFilePath);
    }
}

void MainFrame::HandleCloseMenuItemClick(wxCommandEvent&) {
    Close();
}

void MainFrame::HandleAboutMenuItemClick(wxCommandEvent&) {
    wxAboutDialogInfo info;
    info.SetName(kApplicationTitle);
    info.SetVersion(ROTDIFF_VERSION_STRING);
    info.SetDescription(_("A native Git split-diff code review prototype") + wxS("\n\n") +
                        wxString::Format(_("Built with %s"), wxGetLibraryVersionInfo().GetVersionString()));
    wxAboutBox(info, this);
}

void MainFrame::HandleCopyMenuItemClick(wxCommandEvent&) {
    if (ContainsFocus(m_changedFilesPanel)) {
        m_changedFilesPanel->Copy();
    } else {
        m_diffSplitPanel->Copy();
    }
}

void MainFrame::HandleSelectAllMenuItemClick(wxCommandEvent&) {
    m_diffSplitPanel->SelectAll();
}

void MainFrame::HandleFindMenuItemClick(wxCommandEvent&) {
    const bool treeFocus = (m_changedFilesPanel != nullptr && m_changedFilesPanel->HasFindFocus()) ||
                           (m_searchTarget == SearchTarget::FileTree && ContainsFocus(m_findDialog));
    const SearchTarget target = treeFocus ? SearchTarget::FileTree : SearchTarget::DiffView;

    if (m_findDialog != nullptr) {
        if (m_searchTarget == target) {
            m_findDialog->Raise();
            m_findDialog->SetFocus();
            return;
        }
        m_findDialog->Destroy();
        m_findDialog = nullptr;
    }

    m_searchTarget = target;
    if (target == SearchTarget::DiffView) {
        const wxString selection = m_diffSplitPanel->GetSelectedText();
        if (!selection.IsEmpty() && selection.length() <= 150 && selection.Find('\n') == wxNOT_FOUND &&
            selection.Find('\r') == wxNOT_FOUND) {
            m_findData.SetFindString(selection);
        }
    }

    wxFindReplaceData* data = (target == SearchTarget::FileTree) ? &m_treeFindData : &m_findData;
    const wxString title = (target == SearchTarget::FileTree) ? _("Find in Changed Files") : _("Find in Diff");
    m_findDialog = new wxFindReplaceDialog(this, data, title, 0);
    m_findDialog->Show();
}

void MainFrame::HandleUpdateCopyMenuItem(wxUpdateUIEvent& event) {
    event.Enable(ContainsFocus(m_changedFilesPanel) ? m_changedFilesPanel->CanCopy() : m_diffSplitPanel->CanCopy());
}

void MainFrame::HandleUpdateSelectAllMenuItem(wxUpdateUIEvent& event) {
    event.Enable(m_diffSplitPanel->CanSelectAll());
}

void MainFrame::HandleUpdateFindMenuItem(wxUpdateUIEvent& event) {
    event.Enable((m_changedFilesPanel != nullptr && m_changedFilesPanel->HasFindFocus()) ||
                 m_diffSplitPanel->CanSelectAll() || m_findDialog != nullptr);
}

void MainFrame::HandleFindDialogFind(wxFindDialogEvent& event) {
    if (event.GetDialog() != m_findDialog) {
        return;
    }
    const TextSearchOptions options = GetTextSearchOptions(event);
    if (m_searchTarget == SearchTarget::FileTree) {
        (void)m_changedFilesPanel->FindName(event.GetFindString(), options);
    } else {
        (void)m_diffSplitPanel->FindText(event.GetFindString(), options);
    }
}

void MainFrame::HandleFindDialogClose(wxFindDialogEvent& event) {
    if (event.GetDialog() == m_findDialog) {
        m_findDialog->Destroy();
        m_findDialog = nullptr;
        if (m_searchTarget == SearchTarget::FileTree) {
            m_changedFilesPanel->FocusTree();
        } else {
            m_diffSplitPanel->FocusEditor();
        }
    }
}

void MainFrame::HandleToggleSidebarMenuItemClick(wxCommandEvent& event) {
    if (!event.IsChecked()) {
        if (m_mainSplitter->IsSplit()) {
            const int sash = m_mainSplitter->GetSashPosition();
            if (sash > 0) {
                m_sidebarWidth = sash;
            }
            m_mainSplitter->Unsplit(m_changedFilesPanel);
        }
        m_diffSplitPanel->FocusEditor();
    } else if (!m_mainSplitter->IsSplit()) {
        m_mainSplitter->SplitVertically(m_changedFilesPanel, m_diffSplitPanel, m_sidebarWidth);
    }
}

void MainFrame::HandleTreeViewMenuItemClick(wxCommandEvent&) {
    if (m_treeLayout != FileTreeViewPanel::LayoutMode::Tree) {
        m_treeLayout = FileTreeViewPanel::LayoutMode::Tree;
        m_treeViewMenuItem->Check(true);
        m_changedFilesPanel->SetLayout(m_treeLayout);
    }
}

void MainFrame::HandleFlatViewMenuItemClick(wxCommandEvent&) {
    if (m_treeLayout != FileTreeViewPanel::LayoutMode::FlatList) {
        m_treeLayout = FileTreeViewPanel::LayoutMode::FlatList;
        m_flatViewMenuItem->Check(true);
        m_changedFilesPanel->SetLayout(m_treeLayout);
    }
}

void MainFrame::HandleExpandAllMenuItemClick(wxCommandEvent&) {
    m_changedFilesPanel->ExpandAll();
}

void MainFrame::HandleCollapseAllMenuItemClick(wxCommandEvent&) {
    m_changedFilesPanel->CollapseAll();
}

void MainFrame::HandleScopeMenuItemClick(wxCommandEvent& event) {
    if (event.GetId() == kIdScopeAll) {
        SetCompareScope(CompareScope::AllChanges);
    } else if (event.GetId() == kIdScopeUnstaged) {
        SetCompareScope(CompareScope::Unstaged);
    } else if (event.GetId() == kIdScopeStaged) {
        SetCompareScope(CompareScope::Staged);
    }
}

void MainFrame::HandleScopeChoiceChanged(wxCommandEvent&) {
    if (m_suppressScopeChoiceEvent) {
        return;
    }
    const int selection = m_scopeChoice->GetSelection();
    if (selection == 1) {
        SetCompareScope(CompareScope::Unstaged);
    } else if (selection == 2) {
        SetCompareScope(CompareScope::Staged);
    } else {
        SetCompareScope(CompareScope::AllChanges);
    }
}

void MainFrame::SetCompareScope(CompareScope scope) {
    m_compareScope = scope;
    m_scopeAllMenuItem->Check(scope == CompareScope::AllChanges);
    m_scopeUnstagedMenuItem->Check(scope == CompareScope::Unstaged);
    m_scopeStagedMenuItem->Check(scope == CompareScope::Staged);

    m_suppressScopeChoiceEvent = true;
    int choiceIndex = 0;
    if (scope == CompareScope::Unstaged) {
        choiceIndex = 1;
    } else if (scope == CompareScope::Staged) {
        choiceIndex = 2;
    }
    m_scopeChoice->SetSelection(choiceIndex);
    m_suppressScopeChoiceEvent = false;

    RefreshRepository(true);
}

void MainFrame::HandleWordWrapMenuItemClick(wxCommandEvent& event) {
    m_diffSplitPanel->SetWordWrap(event.IsChecked());
}

void MainFrame::HandleNextChangeMenuItemClick(wxCommandEvent&) {
    m_diffSplitPanel->NextHunk();
}

void MainFrame::HandlePreviousChangeMenuItemClick(wxCommandEvent&) {
    m_diffSplitPanel->PreviousHunk();
}

void MainFrame::HandleNextFileMenuItemClick(wxCommandEvent&) {
    SelectRelativeFile(1);
}

void MainFrame::HandlePreviousFileMenuItemClick(wxCommandEvent&) {
    SelectRelativeFile(-1);
}

void MainFrame::HandleToggleReviewedMenuItemClick(wxCommandEvent&) {
    if (!m_selectedFilePath) {
        return;
    }
    if (m_reviewedPaths.contains(*m_selectedFilePath)) {
        m_reviewedPaths.erase(*m_selectedFilePath);
    } else {
        m_reviewedPaths.insert(*m_selectedFilePath);
    }
    PopulateChangedFilesTree(m_selectedFilePath);
    UpdateStatusBar();
}

void MainFrame::HandleClearReviewedMenuItemClick(wxCommandEvent&) {
    if (m_reviewedPaths.empty()) {
        return;
    }
    m_reviewedPaths.clear();
    PopulateChangedFilesTree(m_selectedFilePath);
    UpdateStatusBar();
}

void MainFrame::HandleUpdateChangeNavMenuItem(wxUpdateUIEvent& event) {
    event.Enable(m_diffSplitPanel->HasHunks());
}

void MainFrame::HandleUpdateFileNavMenuItem(wxUpdateUIEvent& event) {
    event.Enable(!m_changedFiles.empty());
}

void MainFrame::HandleUpdateSelectedFileMenuItem(wxUpdateUIEvent& event) {
    event.Enable(m_selectedFilePath.has_value());
}

void MainFrame::HandleFontMenuItemClick(wxCommandEvent&) {
    wxFontData fontData;
    fontData.SetInitialFont(m_diffSplitPanel->GetEditorFont());
    wxFontDialog dialog(this, fontData);
    if (dialog.ShowModal() == wxID_OK) {
        const wxFont chosen = dialog.GetFontData().GetChosenFont();
        if (chosen.IsOk()) {
            m_diffSplitPanel->SetEditorFont(chosen);
            rottools::SaveEditorFont(chosen);
        }
    }
}

#if defined(wxMAJOR_VERSION) && ((wxMAJOR_VERSION > 3) || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION >= 3))
void MainFrame::HandleAppearanceMenuItemClick(wxCommandEvent& event) {
    rottools::AppAppearance appearance = rottools::AppAppearance::System;
    if (event.GetId() == kIdAppearanceLight) {
        appearance = rottools::AppAppearance::Light;
    } else if (event.GetId() == kIdAppearanceDark) {
        appearance = rottools::AppAppearance::Dark;
    }

    const wxApp::AppearanceResult result = ApplyWxAppearance(appearance);
    if (result == wxApp::AppearanceResult::Failure) {
        wxMessageBox(_("This platform does not support overriding the system appearance."), _("Appearance"),
                     wxOK | wxICON_WARNING, this);
        return;
    }

    ActiveAppearanceStorage() = appearance;
    rottools::SaveAppAppearance(appearance);
    if (result == wxApp::AppearanceResult::CannotChange) {
        wxMessageBox(_("The new appearance setting has been saved and will take effect next time ROT Diff starts."),
                     _("Appearance"), wxOK | wxICON_INFORMATION, this);
        return;
    }

    CallAfter([this]() {
        SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
        SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW));
        m_changedFilesPanel->RefreshAppearance();
        Refresh();
    });
}

void MainFrame::HandleUpdateAppearanceMenuItem(wxUpdateUIEvent& event) {
    const rottools::AppAppearance current = ActiveAppearanceStorage();
    bool checked = current == rottools::AppAppearance::System;
    if (event.GetId() == kIdAppearanceLight) {
        checked = current == rottools::AppAppearance::Light;
    } else if (event.GetId() == kIdAppearanceDark) {
        checked = current == rottools::AppAppearance::Dark;
    }
    event.Check(checked);
}
#endif

void MainFrame::HandleFileBrowserKeyboardLayout(wxCommandEvent& event) {
    const bool macOsStyle = m_macFileBrowserKeys != nullptr && event.GetId() == m_macFileBrowserKeys->GetId();
    SetFileBrowserKeyboardLayout(macOsStyle);
    rottools::SaveMacOsStyleFileBrowserKeys(macOsStyle);
}

void MainFrame::HandleChangedFileSelected(const std::string& path) {
    if (m_selectedFilePath && *m_selectedFilePath == path) {
        return;
    }
    m_selectedFilePath = path;
    LoadSelectedFileDiff();
    UpdateSelectedFileWatcher();
    UpdateWindowTitle();
    UpdateStatusBar();
}

void MainFrame::HandleChangedFileActivated(const std::string& path) {
    HandleChangedFileSelected(path);
    m_diffSplitPanel->FocusEditor();
}

void MainFrame::HandleToggleReviewedForPaths(const std::vector<std::string>& paths) {
    for (const std::string& path : paths) {
        if (m_reviewedPaths.contains(path)) {
            m_reviewedPaths.erase(path);
        } else {
            m_reviewedPaths.insert(path);
        }
    }
    PopulateChangedFilesTree(m_selectedFilePath);
    UpdateStatusBar();
}

void MainFrame::HandleOpenExternalFileRequested(const std::string& path) {
    if (!m_repoInfo.isGitRepo) {
        return;
    }
    const wxFileName fileName = ToWxFileName(m_repoInfo.repoRoot / ToFilesystemPath(wxString::FromUTF8(path)));
    if (fileName.FileExists()) {
        wxLaunchDefaultApplication(fileName.GetFullPath());
    }
}

void MainFrame::HandleChangedFilesLayoutChanged(FileTreeViewPanel::LayoutMode layout) {
    m_treeLayout = layout;
    if (m_treeViewMenuItem != nullptr) {
        m_treeViewMenuItem->Check(layout == FileTreeViewPanel::LayoutMode::Tree);
    }
    if (m_flatViewMenuItem != nullptr) {
        m_flatViewMenuItem->Check(layout == FileTreeViewPanel::LayoutMode::FlatList);
    }
}

void MainFrame::HandleChangedFilesCloseRequested() {
    m_toggleSidebarMenuItem->Check(false);
    if (m_mainSplitter->IsSplit()) {
        const int sash = m_mainSplitter->GetSashPosition();
        if (sash > 0) {
            m_sidebarWidth = sash;
        }
        m_mainSplitter->Unsplit(m_changedFilesPanel);
    }
    m_diffSplitPanel->FocusEditor();
}

void MainFrame::HandleDiffStatsChanged(const DiffSplitPanel::Stats&) {
    UpdateStatusBar();
}

void MainFrame::HandleRefreshTimer(wxTimerEvent&) {
    RefreshRepository(true);
}

void MainFrame::HandleFrameActivate(wxActivateEvent& event) {
    if (event.GetActive() && m_repoInfo.isGitRepo && !m_refreshTimer.IsRunning()) {
        ScheduleRefresh();
    }
    event.Skip();
}

void MainFrame::HandleSystemColourChanged(wxSysColourChangedEvent& event) {
    SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
    SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW));
    m_changedFilesPanel->RefreshAppearance();
    event.Skip();
}

#ifdef __WXOSX__
void MainFrame::HandleMenuHighlight(wxMenuEvent& event) {
    if (event.GetMenuId() == wxID_NONE) {
        wxFrame::DoGiveHelp(wxString{}, false);
        return;
    }
    event.Skip();
}
#endif
