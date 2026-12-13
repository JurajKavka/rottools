#include "MainFrame.h"

#include <wx/aboutdlg.h>
#include <wx/app.h>
#include <wx/button.h>
#include <wx/dirdlg.h>
#include <wx/intl.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/statline.h>
#include <wx/statusbr.h>
#include <wx/stockitem.h>
#include <wx/textentry.h>
#include <wx/utils.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <utility>

#if !defined(__WXOSX__) && __has_include("AppIconData.h")
#include "AppIcon.h"
#include "AppIconData.h"
#define ROTFM_HAS_APP_ICON_DATA 1
#endif

#include "AppConfigFunctions.h"
#include "FileCommanderDialogs.h"
#include "HelperFunctions.h"
#include "SyntaxHighlighter.h"
#include "TextFilePreviewDialog.h"
#include "version.h"

namespace {

constexpr auto kApplicationTitle = "ROT FM";
constexpr std::size_t kMaxTextPreviewBytes = 2U * 1024U * 1024U;

enum {
    kIdNewWindow = wxID_HIGHEST + 1,
    kIdViewFile,
    kIdOpenItem,
    kIdCopyAcross,
    kIdMoveAcross,
    kIdNewFolder,
    kIdNewFile,
    kIdRenameItem,
    kIdMoveToTrash,
    kIdDeletePermanently,
    kIdCalculateFolderSize,
    kIdItemProperties,
    kIdRefreshAll,
    kIdSwitchPane,
    kIdSwapPanes,
    kIdMatchTargetToSource,
    kIdPauseResumeJob,
    kIdCancelJob,
    kIdViewList,
    kIdViewTree,
    kIdExpandAll,
    kIdCollapseAll,
    kIdShowMetadataColumns,
    kIdShowCreatedColumn,
    kIdShowAttributesColumn,
    kIdShowHiddenFiles,
    kIdSortByName,
    kIdSortBySize,
    kIdSortByModified,
    kIdSortByCreated,
    kIdSortByExtension,
    kIdSortAscending,
    kIdSortDescending,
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

std::shared_ptr<FileManagerTreePanel::SharedClipboard> SharedFileClipboard() {
    static auto clipboard = std::make_shared<FileManagerTreePanel::SharedClipboard>();
    return clipboard;
}

wxTextEntry* FindFocusedTextEntry() {
    return dynamic_cast<wxTextEntry*>(wxWindow::FindFocus());
}

}  // namespace

void MainFrame::ApplyConfiguredAppearance() {
#if defined(wxMAJOR_VERSION) && ((wxMAJOR_VERSION > 3) || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION >= 3))
    const rottools::AppAppearance configured = rottools::LoadAppAppearance();
    if (ApplyWxAppearance(configured) == wxApp::AppearanceResult::Ok) {
        ActiveAppearanceStorage() = configured;
    }
#endif
}

MainFrame::MainFrame(wxWindow* parent, const wxFileName& initialLeftDir, const wxFileName& initialRightDir)
    : wxFrame(parent, wxID_ANY, kApplicationTitle, wxDefaultPosition, wxSize(1280, 780)),
      m_fileManager(this),
      m_sharedClipboard(SharedFileClipboard()) {
#ifdef ROTFM_HAS_APP_ICON_DATA
    SetIcons(rottools::MakeIconBundle(kAppIconPngs, kAppIconPngCount));
#endif

    SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
    SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW));

    BuildMenuBar();

    m_statusBar = CreateStatusBar(3, wxSTB_SIZEGRIP, wxID_ANY);
    const int statusWidths[] = {-2, -2, -1};
    m_statusBar->SetStatusWidths(3, statusWidths);

    auto* rootSizer = new wxBoxSizer(wxVERTICAL);

    m_paneSplitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_3D | wxSP_LIVE_UPDATE);
    m_paneSplitter->SetMinimumPaneSize(FromDIP(280));
    m_paneSplitter->SetSashGravity(0.5);

    auto makePaneCallbacks = [this](PaneSide side) {
        return FilePanePanel::Callbacks{
            .onPaneActivated = [this, side]() { SetActivePane(side, false); },
            .onSwitchPaneRequested = [this]() { SwitchActivePane(); },
            .onDirectoryChanged =
                [this, side](const wxFileName&) {
                    if (m_activeSide == side) {
                        UpdateWindowTitle();
                    }
                    UpdateStatusBar();
                },
            .onSelectionChanged = [this]() { UpdateStatusBar(); },
            .onClipboardChanged = []() { BroadcastClipboardDimmingRefresh(); },
            .onFileOpened = [this](const wxFileName& path) { OpenItemInSystemOrPane(path); },
            .onPreviewFileRequested = [this](const wxFileName& path) { PreviewFile(path); },
            .onCalculateSizeRequested =
                [this](const std::vector<wxFileName>& dirs) { StartCalculateFolderSizes(dirs); },
            .onPropertiesRequested = [this](const wxFileName& path) { ShowDetailsForPath(path); },
            .onAsyncJobSubmitted =
                [this, side](AsyncFileManager::JobId jobId, AsyncFileManager::OperationKind kind,
                             const wxString& selectName) {
                    HandlePaneAsyncJobSubmitted(side, jobId, kind, selectName);
                },
        };
    };

    m_leftPane = new FilePanePanel(m_paneSplitter, _("Left"), m_fileManager, this, m_sharedClipboard,
                                   makePaneCallbacks(PaneSide::Left));
    m_rightPane = new FilePanePanel(m_paneSplitter, _("Right"), m_fileManager, this, m_sharedClipboard,
                                    makePaneCallbacks(PaneSide::Right));

    m_paneSplitter->SplitVertically(m_leftPane, m_rightPane, FromDIP(630));
    rootSizer->Add(m_paneSplitter, 1, wxEXPAND);

    m_operationBar =
        new AsyncOperationBar(this, {
                                        .onTogglePause = std::bind_front(&MainFrame::HandleTogglePauseJob, this),
                                        .onCancelJob = std::bind_front(&MainFrame::HandleCancelJob, this),
                                    });
    rootSizer->Add(m_operationBar, 0, wxEXPAND);

    wxPanel* fnBar = BuildFunctionKeyBar(this);
    rootSizer->Add(fnBar, 0, wxEXPAND);

    SetSizer(rootSizer);
    SetMinSize(wxSize(FromDIP(860), FromDIP(520)));
    PopulateFileBrowserKeyboardLayoutMenu();
    PopulateDefaultDirectoryMenu();
    Layout();
    Centre(wxBOTH);

    // AsyncFileManager event bindings
    Bind(wxEVT_ASYNC_FM_STARTED, &MainFrame::HandleAsyncJobStarted, this);
    Bind(wxEVT_ASYNC_FM_PROGRESS, &MainFrame::HandleAsyncJobProgress, this);
    Bind(wxEVT_ASYNC_FM_PROMPT, &MainFrame::HandleAsyncJobPrompt, this);
    Bind(wxEVT_ASYNC_FM_COMPLETED, &MainFrame::HandleAsyncJobCompleted, this);

    // File & Command actions
    Bind(wxEVT_MENU, &MainFrame::HandleViewFileAction, this, kIdViewFile);
    Bind(wxEVT_MENU, &MainFrame::HandleOpenAction, this, kIdOpenItem);
    Bind(wxEVT_MENU, &MainFrame::HandleCopyAcrossAction, this, kIdCopyAcross);
    Bind(wxEVT_MENU, &MainFrame::HandleMoveAcrossAction, this, kIdMoveAcross);
    Bind(wxEVT_MENU, &MainFrame::HandleNewFolderAction, this, kIdNewFolder);
    Bind(wxEVT_MENU, &MainFrame::HandleNewFileAction, this, kIdNewFile);
    Bind(wxEVT_MENU, &MainFrame::HandleRenameAction, this, kIdRenameItem);
    Bind(wxEVT_MENU, &MainFrame::HandleTrashAction, this, kIdMoveToTrash);
    Bind(wxEVT_MENU, &MainFrame::HandlePermanentDeleteAction, this, kIdDeletePermanently);
    Bind(wxEVT_MENU, &MainFrame::HandleCalculateSizeAction, this, kIdCalculateFolderSize);
    Bind(wxEVT_MENU, &MainFrame::HandlePropertiesAction, this, kIdItemProperties);
    Bind(wxEVT_MENU, &MainFrame::HandleRefreshAllAction, this, kIdRefreshAll);
    Bind(wxEVT_MENU, &MainFrame::HandleSwitchPaneAction, this, kIdSwitchPane);
    Bind(wxEVT_MENU, &MainFrame::HandleSwapPanesAction, this, kIdSwapPanes);
    Bind(wxEVT_MENU, &MainFrame::HandleMatchTargetToSourceAction, this, kIdMatchTargetToSource);
    Bind(wxEVT_MENU, &MainFrame::HandlePauseResumeMenuAction, this, kIdPauseResumeJob);
    Bind(wxEVT_MENU, &MainFrame::HandleCancelOperationMenuAction, this, kIdCancelJob);

    Bind(wxEVT_MENU, &MainFrame::HandleNewWindowMenuItemClick, this, kIdNewWindow);
    Bind(wxEVT_MENU, &MainFrame::HandleCloseMenuItemClick, this, wxID_CLOSE);
    Bind(wxEVT_MENU, &MainFrame::HandleAboutMenuItemClick, this, wxID_ABOUT);

    // Edit menu
    Bind(wxEVT_MENU, &MainFrame::HandleCutMenuItemClick, this, wxID_CUT);
    Bind(wxEVT_MENU, &MainFrame::HandleCopyClipboardMenuItemClick, this, wxID_COPY);
    Bind(wxEVT_MENU, &MainFrame::HandlePasteClipboardMenuItemClick, this, wxID_PASTE);
    Bind(wxEVT_MENU, &MainFrame::HandleSelectAllMenuItemClick, this, wxID_SELECTALL);
    Bind(wxEVT_MENU, &MainFrame::HandleFindMenuItemClick, this, wxID_FIND);
    Bind(wxEVT_FIND, &MainFrame::HandleFindDialogFind, this);
    Bind(wxEVT_FIND_NEXT, &MainFrame::HandleFindDialogFind, this);
    Bind(wxEVT_FIND_CLOSE, &MainFrame::HandleFindDialogClose, this);

    // View menu
    Bind(wxEVT_MENU, &MainFrame::HandleViewLayoutMenuItemClick, this, kIdViewList);
    Bind(wxEVT_MENU, &MainFrame::HandleViewLayoutMenuItemClick, this, kIdViewTree);
    Bind(wxEVT_MENU, &MainFrame::HandleExpandAllMenuItemClick, this, kIdExpandAll);
    Bind(wxEVT_MENU, &MainFrame::HandleCollapseAllMenuItemClick, this, kIdCollapseAll);
    Bind(wxEVT_MENU, &MainFrame::HandleToggleMetadataColumnsClick, this, kIdShowMetadataColumns);
    Bind(wxEVT_MENU, &MainFrame::HandleToggleCreatedColumnClick, this, kIdShowCreatedColumn);
    Bind(wxEVT_MENU, &MainFrame::HandleToggleAttributesColumnClick, this, kIdShowAttributesColumn);
    Bind(wxEVT_MENU, &MainFrame::HandleToggleHiddenFilesClick, this, kIdShowHiddenFiles);
    Bind(wxEVT_MENU, &MainFrame::HandleSortFieldMenuItemClick, this, kIdSortByName);
    Bind(wxEVT_MENU, &MainFrame::HandleSortFieldMenuItemClick, this, kIdSortBySize);
    Bind(wxEVT_MENU, &MainFrame::HandleSortFieldMenuItemClick, this, kIdSortByModified);
    Bind(wxEVT_MENU, &MainFrame::HandleSortFieldMenuItemClick, this, kIdSortByCreated);
    Bind(wxEVT_MENU, &MainFrame::HandleSortFieldMenuItemClick, this, kIdSortByExtension);
    Bind(wxEVT_MENU, &MainFrame::HandleSortDirectionMenuItemClick, this, kIdSortAscending);
    Bind(wxEVT_MENU, &MainFrame::HandleSortDirectionMenuItemClick, this, kIdSortDescending);

    // UpdateUI bindings
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateSelectionAction, this, kIdCopyAcross);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateSelectionAction, this, kIdMoveAcross);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateSelectionAction, this, kIdMoveToTrash);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateSelectionAction, this, kIdDeletePermanently);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateSelectionAction, this, kIdRenameItem);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateCutMenuItem, this, wxID_CUT);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateCopyMenuItem, this, wxID_COPY);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdatePasteMenuItem, this, wxID_PASTE);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdViewList);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdViewTree);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdExpandAll);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdCollapseAll);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdShowMetadataColumns);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdShowCreatedColumn);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdShowAttributesColumn);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdShowHiddenFiles);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdSortByName);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdSortBySize);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdSortByModified);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdSortByCreated);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdSortByExtension);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdSortAscending);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewMenuItems, this, kIdSortDescending);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateActiveJobMenuItems, this, kIdPauseResumeJob);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateActiveJobMenuItems, this, kIdCancelJob);

#if defined(wxMAJOR_VERSION) && ((wxMAJOR_VERSION > 3) || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION >= 3))
    Bind(wxEVT_MENU, &MainFrame::HandleAppearanceMenuItemClick, this, kIdAppearanceSystem);
    Bind(wxEVT_MENU, &MainFrame::HandleAppearanceMenuItemClick, this, kIdAppearanceLight);
    Bind(wxEVT_MENU, &MainFrame::HandleAppearanceMenuItemClick, this, kIdAppearanceDark);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateAppearanceMenuItem, this, kIdAppearanceSystem);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateAppearanceMenuItem, this, kIdAppearanceLight);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateAppearanceMenuItem, this, kIdAppearanceDark);
#endif

    Bind(wxEVT_CLOSE_WINDOW, &MainFrame::HandleCloseWindow, this);
    Bind(wxEVT_SYS_COLOUR_CHANGED, &MainFrame::HandleSystemColourChanged, this);
#ifdef __WXOSX__
    Bind(wxEVT_MENU_HIGHLIGHT, &MainFrame::HandleMenuHighlight, this);
#endif

    wxFileName leftStart = initialLeftDir;
    if (!leftStart.IsOk() || !leftStart.DirExists()) {
        leftStart = rottools::ResolveDefaultFileBrowserDirectory();
    }
    wxFileName rightStart = initialRightDir;
    if (!rightStart.IsOk() || !rightStart.DirExists()) {
        rightStart = wxFileName::DirName(wxGetCwd());
        if (!rightStart.IsOk() || !rightStart.DirExists()) {
            rightStart = leftStart;
        }
    }

    RefreshVolumes();
    m_leftPane->NavigateToDirectory(leftStart);
    m_rightPane->NavigateToDirectory(rightStart);
    SetActivePane(PaneSide::Left, true);
    UpdateStatusBar();
}

MainFrame::~MainFrame() {
    if (m_findDialog != nullptr) {
        m_findDialog->Destroy();
        m_findDialog = nullptr;
    }
    m_fileManager.CancelAll();
    m_fileManager.DetachEventTarget(this);
    // Destroy child panes before m_fileManager is torn down so their destructors detach safely.
    DestroyChildren();
    m_leftPane = nullptr;
    m_rightPane = nullptr;
    m_operationBar = nullptr;
}

void MainFrame::BuildMenuBar() {
    auto* menuBar = new wxMenuBar();
    const long stockLabelFlags = wxSTOCK_WITH_MNEMONIC | wxSTOCK_WITH_ACCELERATOR;

    auto* fileMenu = new wxMenu();
    fileMenu->Append(kIdViewFile, _("Quick Preview\tF3"));
    fileMenu->Append(kIdOpenItem, _("Open Selected\tF4"));
    fileMenu->AppendSeparator();
    fileMenu->Append(kIdNewFile, _("New Empty File\tShift+F4"));
    fileMenu->Append(kIdNewFolder, _("New Folder...\tF7"));
    m_renameMenuItem = fileMenu->Append(kIdRenameItem, _("Rename\tF2"));
#ifdef __WXOSX__
    fileMenu->Append(kIdItemProperties, _("Properties / Details...\tCtrl+I"));
#else
    fileMenu->Append(kIdItemProperties, _("Properties / Details...\tAlt+Return"));
#endif
    fileMenu->AppendSeparator();
    fileMenu->Append(kIdNewWindow, _("New Window\tCtrl+Shift+N"));
    fileMenu->Append(wxID_CLOSE, _("&Close\tCtrl+W"));
    menuBar->Append(fileMenu, _("File"));

    auto* editMenu = new wxMenu();
    editMenu->Append(wxID_CUT, wxGetStockLabel(wxID_CUT, stockLabelFlags));
    editMenu->Append(wxID_COPY, wxGetStockLabel(wxID_COPY, stockLabelFlags));
    editMenu->Append(wxID_PASTE, wxGetStockLabel(wxID_PASTE, stockLabelFlags));
    editMenu->AppendSeparator();
    editMenu->Append(wxID_SELECTALL, wxGetStockLabel(wxID_SELECTALL, stockLabelFlags));
    editMenu->AppendSeparator();
    editMenu->Append(wxID_FIND, wxGetStockLabel(wxID_FIND, stockLabelFlags));
    menuBar->Append(editMenu, _("Edit"));

    auto* commandsMenu = new wxMenu();
    commandsMenu->Append(kIdCopyAcross, _("Copy to Other Pane...\tF5"));
    commandsMenu->Append(kIdMoveAcross, _("Move to Other Pane...\tF6"));
    commandsMenu->Append(kIdMoveToTrash,
                         wxString::Format(_("Move to %s\tF8"), FileManagerTreePanel::GetTrashName().c_str()));
    commandsMenu->Append(kIdDeletePermanently, _("Delete Permanently\tShift+F8"));
    commandsMenu->AppendSeparator();
    commandsMenu->Append(kIdCalculateFolderSize, _("Calculate Folder Size\tCtrl+L"));
    commandsMenu->Append(kIdRefreshAll, _("Refresh Panes & Volumes\tCtrl+R"));
    commandsMenu->AppendSeparator();
    commandsMenu->Append(kIdSwitchPane, _("Switch Active Pane"));
    commandsMenu->Append(kIdSwapPanes, _("Swap Left && Right Panes\tCtrl+U"));
    commandsMenu->Append(kIdMatchTargetToSource, _("Target Pane = Source Pane\tCtrl+E"));
    commandsMenu->AppendSeparator();
    commandsMenu->Append(kIdPauseResumeJob, _("Pause / Resume Active Operation"));
    commandsMenu->Append(kIdCancelJob, _("Cancel Active Operation"));
    menuBar->Append(commandsMenu, _("Commands"));

    auto* viewMenu = new wxMenu();
    viewMenu->AppendRadioItem(kIdViewList, _("Active Pane as List"));
    viewMenu->AppendRadioItem(kIdViewTree, _("Active Pane as Tree"));
    viewMenu->Append(kIdExpandAll, _("Expand All Folders"));
    viewMenu->Append(kIdCollapseAll, _("Collapse All Folders"));
    viewMenu->AppendSeparator();
    viewMenu->AppendCheckItem(kIdShowMetadataColumns, _("Show Detail Columns (Size && Dates)"));
    viewMenu->AppendCheckItem(kIdShowCreatedColumn, _("Show Created Date Column"));
    viewMenu->AppendCheckItem(kIdShowAttributesColumn, _("Show Attributes Column"));
#ifdef __WXOSX__
    viewMenu->AppendCheckItem(kIdShowHiddenFiles, _("Show Hidden Files\tCtrl+Shift+."));
#else
    viewMenu->AppendCheckItem(kIdShowHiddenFiles, _("Show Hidden Files\tCtrl+H"));
#endif
    viewMenu->AppendSeparator();

    auto* sortMenu = new wxMenu();
    sortMenu->AppendRadioItem(kIdSortByName, _("Name"));
    sortMenu->AppendRadioItem(kIdSortBySize, _("Size"));
    sortMenu->AppendRadioItem(kIdSortByModified, _("Modified Date"));
    sortMenu->AppendRadioItem(kIdSortByCreated, _("Created Date"));
    sortMenu->AppendRadioItem(kIdSortByExtension, _("Extension"));
    sortMenu->AppendSeparator();
    sortMenu->AppendRadioItem(kIdSortAscending, _("Ascending"));
    sortMenu->AppendRadioItem(kIdSortDescending, _("Descending"));
    viewMenu->AppendSubMenu(sortMenu, _("Sort Active Pane By"));
    menuBar->Append(viewMenu, _("View"));

    m_settingsMenu = new wxMenu();
#if defined(wxMAJOR_VERSION) && ((wxMAJOR_VERSION > 3) || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION >= 3))
    auto* appearanceMenu = new wxMenu();
    appearanceMenu->AppendRadioItem(kIdAppearanceSystem, _("Follow System"));
    appearanceMenu->AppendRadioItem(kIdAppearanceLight, _("Light"));
    appearanceMenu->AppendRadioItem(kIdAppearanceDark, _("Dark"));
    m_settingsMenu->AppendSubMenu(appearanceMenu, _("Appearance"));
#endif
    menuBar->Append(m_settingsMenu, _("Settings"));

    auto* helpMenu = new wxMenu();
    helpMenu->Append(wxID_ABOUT, _("About ROT FM"));
    menuBar->Append(helpMenu, _("Help"));

    SetMenuBar(menuBar);
}

wxPanel* MainFrame::BuildFunctionKeyBar(wxWindow* parent) {
    auto* barPanel = new wxPanel(parent, wxID_ANY);
    auto* outerSizer = new wxBoxSizer(wxVERTICAL);
    outerSizer->Add(new wxStaticLine(barPanel, wxID_ANY), 0, wxEXPAND);

    auto* rowSizer = new wxBoxSizer(wxHORIZONTAL);

    struct FnAction {
        wxString label;
        wxString tooltip;
        int commandId = wxID_NONE;
    };

    const FnAction actions[] = {
        {_("F3 View"), _("Quick preview selected file (F3)"), kIdViewFile},
        {_("F4 Open"), _("Open selected item (F4)"), kIdOpenItem},
        {_("F5 Copy"), _("Copy selected items to other pane (F5)"), kIdCopyAcross},
        {_("F6 Move"), _("Move selected items to other pane (F6)"), kIdMoveAcross},
        {_("F7 New Folder"), _("Create new folder in active pane (F7)"), kIdNewFolder},
        {_("New File"), _("Create new empty file in active pane (Shift+F4)"), kIdNewFile},
        {wxString::Format(_("F8 %s"), FileManagerTreePanel::GetTrashName().c_str()),
         _("Move selected items to Trash (F8)"), kIdMoveToTrash},
        {_("Delete"), _("Permanently delete selected items (Shift+F8)"), kIdDeletePermanently},
        {_("Folder Size"), _("Calculate recursive size of selected folders (Ctrl+L)"), kIdCalculateFolderSize},
        {_("Details"), _("Show detailed file/folder and volume properties"), kIdItemProperties},
    };

    const std::size_t count = std::size(actions);
    for (std::size_t i = 0; i < count; ++i) {
        auto* btn = new wxButton(barPanel, wxID_ANY, actions[i].label);
        btn->SetToolTip(actions[i].tooltip);
        const int cmdId = actions[i].commandId;
        btn->Bind(wxEVT_BUTTON, [this, cmdId](wxCommandEvent&) {
            wxCommandEvent evt(wxEVT_MENU, cmdId);
            wxPostEvent(this, evt);
        });
        rowSizer->Add(btn, 1, wxEXPAND | (i + 1 < count ? wxRIGHT : 0), FromDIP(4));
    }

    outerSizer->Add(rowSizer, 0, wxEXPAND | wxALL, FromDIP(5));
    barPanel->SetSizer(outerSizer);
    return barPanel;
}

void MainFrame::PopulateFileBrowserKeyboardLayoutMenu() {
    auto* shortcutsMenu = new wxMenu();
    m_macFileBrowserKeys = shortcutsMenu->AppendRadioItem(wxID_ANY, _("macOS"));
    m_windowsStyleFileBrowserKeys = shortcutsMenu->AppendRadioItem(wxID_ANY, _("Windows / Linux"));
    m_settingsMenu->AppendSubMenu(shortcutsMenu, _("File Browser Shortcuts"));

    Bind(wxEVT_MENU, &MainFrame::HandleFileBrowserKeyboardLayout, this, m_macFileBrowserKeys->GetId());
    Bind(wxEVT_MENU, &MainFrame::HandleFileBrowserKeyboardLayout, this, m_windowsStyleFileBrowserKeys->GetId());

    SetFileBrowserKeyboardLayout(rottools::LoadMacOsStyleFileBrowserKeys());
}

void MainFrame::SetFileBrowserKeyboardLayout(bool macOsStyle) {
    if (m_macFileBrowserKeys != nullptr) {
        m_macFileBrowserKeys->Check(macOsStyle);
    }
    if (m_windowsStyleFileBrowserKeys != nullptr) {
        m_windowsStyleFileBrowserKeys->Check(!macOsStyle);
    }
#ifdef __WXOSX__
    if (m_renameMenuItem != nullptr) {
        m_renameMenuItem->SetItemLabel(macOsStyle ? wxString(_("Rename")) : wxString(_("Rename\tF2")));
    }
#endif
    const FileBrowserKeyboardLayout layout =
        macOsStyle ? FileBrowserKeyboardLayout::MacOsStyle : FileBrowserKeyboardLayout::LinuxStyle;
    if (m_leftPane != nullptr) {
        m_leftPane->GetTreePanel()->SetKeyboardLayout(layout);
    }
    if (m_rightPane != nullptr) {
        m_rightPane->GetTreePanel()->SetKeyboardLayout(layout);
    }
}

void MainFrame::PopulateDefaultDirectoryMenu() {
    auto* defaultDirMenu = new wxMenu();
    wxMenuItem* chooseItem = defaultDirMenu->Append(wxID_ANY, _("Choose Default Directory..."));
    wxMenuItem* resetItem = defaultDirMenu->Append(wxID_ANY, _("Reset to Home Directory"));
    m_settingsMenu->AppendSubMenu(defaultDirMenu, _("Default Directory"));

    Bind(wxEVT_MENU, &MainFrame::HandleChooseDefaultDirectory, this, chooseItem->GetId());
    Bind(wxEVT_MENU, &MainFrame::HandleResetDefaultDirectory, this, resetItem->GetId());
}

FilePanePanel* MainFrame::GetActivePane() const {
    return (m_activeSide == PaneSide::Left) ? m_leftPane : m_rightPane;
}

FilePanePanel* MainFrame::GetInactivePane() const {
    return (m_activeSide == PaneSide::Left) ? m_rightPane : m_leftPane;
}

FilePanePanel* MainFrame::GetPane(PaneSide side) const {
    return (side == PaneSide::Left) ? m_leftPane : m_rightPane;
}

void MainFrame::SetActivePane(PaneSide side, bool focusList) {
    m_activeSide = side;
    if (m_leftPane != nullptr) {
        m_leftPane->SetActivePaneVisual(side == PaneSide::Left);
    }
    if (m_rightPane != nullptr) {
        m_rightPane->SetActivePaneVisual(side == PaneSide::Right);
    }
    if (focusList) {
        if (FilePanePanel* pane = GetActivePane()) {
            pane->FocusFileList();
        }
    }
    UpdateWindowTitle();
    UpdateStatusBar();
}

void MainFrame::SwitchActivePane() {
    SetActivePane(m_activeSide == PaneSide::Left ? PaneSide::Right : PaneSide::Left, true);
}

void MainFrame::OpenPathInActivePane(const wxFileName& path) {
    FilePanePanel* pane = GetActivePane();
    if (pane == nullptr || !path.IsOk()) {
        return;
    }
    if (path.DirExists()) {
        pane->NavigateToDirectory(wxFileName::DirName(path.GetFullPath()));
    } else if (path.FileExists()) {
        pane->GetTreePanel()->ShowFile(path);
    }
}

void MainFrame::RefreshVolumes() {
    m_listVolumesJobId = m_fileManager.ListVolumesAsync(this);
}

void MainFrame::RegisterTrackedJob(AsyncFileManager::JobId jobId, AsyncFileManager::OperationKind operation,
                                   PaneSide originPane, bool refreshBothPanes, const wxString& selectName,
                                   const wxString& summaryText) {
    if (jobId == 0) {
        return;
    }
    m_trackedJobs[jobId] = TrackedJobInfo{
        .operation = operation,
        .originPane = originPane,
        .refreshBothPanes = refreshBothPanes,
        .started = false,
        .selectNameOnOrigin = selectName,
        .summaryText = summaryText,
    };
    SyncOperationBarQueueCount();
    UpdateWatcherSuppressionState();
    if (m_operationBar != nullptr) {
        bool shouldDisplay = !m_operationBar->HasActiveJob();
        if (!shouldDisplay && operation != AsyncFileManager::OperationKind::ScanTreeSize) {
            const auto currentIt = m_trackedJobs.find(m_operationBar->GetActiveJobId());
            if (currentIt != m_trackedJobs.end() &&
                currentIt->second.operation == AsyncFileManager::OperationKind::ScanTreeSize) {
                shouldDisplay = true;
            }
        }
        if (shouldDisplay) {
            m_operationBar->ShowJobStarted(jobId, operation, summaryText);
        }
    }
    UpdateStatusBar();
}

void MainFrame::SyncOperationBarQueueCount() {
    if (m_operationBar == nullptr) {
        return;
    }
    const std::size_t extraJobs = m_trackedJobs.size() > 1 ? (m_trackedJobs.size() - 1) : 0;
    m_operationBar->SetQueuedJobCount(extraJobs);
}

bool MainFrame::HasActiveMutationJob() const {
    return std::ranges::any_of(m_trackedJobs, [](const auto& pair) {
        return pair.second.operation != AsyncFileManager::OperationKind::ScanTreeSize;
    });
}

bool MainFrame::IsInlineEditingActive() const {
    const bool leftEditing = m_leftPane != nullptr && m_leftPane->GetTreePanel()->IsEditingName();
    const bool rightEditing = m_rightPane != nullptr && m_rightPane->GetTreePanel()->IsEditingName();
    return leftEditing || rightEditing;
}

void MainFrame::UpdateWatcherSuppressionState() {
    const bool hasMutationJob = HasActiveMutationJob();
    if (m_leftPane != nullptr) {
        m_leftPane->SetWatcherSuppressed(hasMutationJob);
    }
    if (m_rightPane != nullptr) {
        m_rightPane->SetWatcherSuppressed(hasMutationJob);
    }
}

void MainFrame::RefreshAllPanesClipboardDimming() {
    if (m_leftPane != nullptr) {
        m_leftPane->GetTreePanel()->RefreshClipboardDimming();
    }
    if (m_rightPane != nullptr) {
        m_rightPane->GetTreePanel()->RefreshClipboardDimming();
    }
}

void MainFrame::RefreshFrameAppearance() {
    SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
    SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW));
    if (m_leftPane != nullptr) {
        m_leftPane->RefreshAppearance();
    }
    if (m_rightPane != nullptr) {
        m_rightPane->RefreshAppearance();
    }
    Refresh();
}

void MainFrame::BroadcastClipboardDimmingRefresh() {
    for (wxWindow* window : wxTopLevelWindows) {
        if (auto* frame = dynamic_cast<MainFrame*>(window)) {
            frame->RefreshAllPanesClipboardDimming();
        }
    }
}

void MainFrame::StartNextQueuedFolderSizeScan() {
    if (m_pendingSizeScanDirs.empty()) {
        return;
    }
    const std::filesystem::path nextDir = m_pendingSizeScanDirs.front();
    m_pendingSizeScanDirs.pop_front();

    std::optional<std::filesystem::path> targetVolPath;
    if (const FilePanePanel* targetPane = GetInactivePane()) {
        const wxFileName targetDir = targetPane->GetCurrentDirectory();
        if (targetDir.IsOk()) {
            targetVolPath = ToFilesystemPath(targetDir.GetFullPath());
        }
    }

    const AsyncFileManager::JobId jobId = m_fileManager.ScanTreeSizeAsync({nextDir}, targetVolPath, this);
    RegisterTrackedJob(jobId, AsyncFileManager::OperationKind::ScanTreeSize, m_activeSide, false, wxEmptyString,
                       FromFilesystemPath(nextDir));
}

void MainFrame::PreviewFile(const wxFileName& path) {
    if (!path.IsOk()) {
        return;
    }
    if (!path.FileExists() && path.DirExists()) {
        ShowDetailsForPath(path);
        return;
    }
    if (!path.FileExists()) {
        return;
    }

    wxString text;
    const TextFileReadResult readResult = ReadTextFileUtf8(path, text, kMaxTextPreviewBytes);
    if (readResult == TextFileReadResult::Ok) {
        TextFilePreviewDialog dialog(this, path.GetFullName());
        const Syntax syntax = SyntaxHighlighter::GetSyntaxForPath(path);
        if (syntax != Syntax::None) {
            dialog.ShowCode(text, syntax);
        } else {
            dialog.ShowText(text);
        }
        dialog.ShowModal();
        return;
    }

    wxString reason;
    if (readResult == TextFileReadResult::TooLarge) {
        reason = _("This file exceeds the 2 MB quick-preview text limit.");
    } else if (readResult == TextFileReadResult::NotUtf8Text) {
        reason = _("This file appears to be binary or non-UTF-8 data.");
    } else {
        reason = _("Unable to read file contents for preview.");
    }

    wxMessageDialog dlg(this, reason + "\n\n" + _("Open it in the system default application instead?"),
                        _("Quick Preview"), wxYES_NO | wxICON_INFORMATION);
    if (dlg.ShowModal() == wxID_YES) {
        wxLaunchDefaultApplication(path.GetFullPath());
    }
}

void MainFrame::OpenItemInSystemOrPane(const wxFileName& path) {
    if (!path.IsOk()) {
        return;
    }
    if (path.FileExists()) {
        wxLaunchDefaultApplication(path.GetFullPath());
    } else if (path.DirExists()) {
        if (FilePanePanel* active = GetActivePane()) {
            active->NavigateToDirectory(wxFileName::DirName(path.GetFullPath()));
        }
    }
}

void MainFrame::StartCopyOrMoveAcrossPanes(bool isMove) {
    const FilePanePanel* sourcePane = GetActivePane();
    const FilePanePanel* targetPane = GetInactivePane();
    if (sourcePane == nullptr || targetPane == nullptr) {
        return;
    }

    const std::vector<wxFileName> sources = sourcePane->GetTreePanel()->GetSelectedPaths();
    if (sources.empty()) {
        wxMessageBox(_("Select one or more files or folders first."), isMove ? _("Move") : _("Copy"),
                     wxOK | wxICON_INFORMATION, this);
        return;
    }

    const wxFileName targetDir = targetPane->GetCurrentDirectory();
    const auto choice = FileCommanderDialogs::ShowTransferTargetDialog(
        this, {.isMove = isMove, .sources = sources, .defaultTargetDirectory = targetDir});
    if (!choice.has_value()) {
        return;
    }

    const AsyncFileManager::OperationKind opKind =
        isMove ? AsyncFileManager::OperationKind::Move : AsyncFileManager::OperationKind::Copy;
    AsyncFileManager::JobId jobId = 0;

    if (choice->destinationIsExplicitItemPath && sources.size() == 1) {
        const std::filesystem::path singleSource = ToFilesystemPath(sources.front().GetFullPath());
        jobId = isMove ? m_fileManager.MoveItemAsync(singleSource, choice->destinationPath, choice->options, this)
                       : m_fileManager.CopyItemAsync(singleSource, choice->destinationPath, choice->options, this);
    } else {
        std::vector<std::filesystem::path> fsSources;
        fsSources.reserve(sources.size());
        std::ranges::transform(sources, std::back_inserter(fsSources),
                               [](const wxFileName& src) { return ToFilesystemPath(src.GetFullPath()); });
        jobId = isMove ? m_fileManager.MoveAsync(fsSources, choice->destinationPath, choice->options, this)
                       : m_fileManager.CopyAsync(fsSources, choice->destinationPath, choice->options, this);
    }

    RegisterTrackedJob(jobId, opKind, m_activeSide, true, wxEmptyString, FromFilesystemPath(choice->destinationPath));
}

void MainFrame::StartCalculateFolderSizes(const std::vector<wxFileName>& directories) {
    if (directories.empty()) {
        return;
    }
    for (const wxFileName& dir : directories) {
        if (dir.IsOk() && dir.DirExists()) {
            m_pendingSizeScanDirs.push_back(ToFilesystemPath(dir.GetFullPath()));
        }
    }
    const bool alreadyScanning = std::ranges::any_of(m_trackedJobs, [](const auto& pair) {
        return pair.second.operation == AsyncFileManager::OperationKind::ScanTreeSize;
    });
    if (!alreadyScanning) {
        StartNextQueuedFolderSizeScan();
    }
}

void MainFrame::ShowDetailsForPath(const wxFileName& path) {
    const FilePanePanel* activePane = GetActivePane();
    if (activePane == nullptr || !path.IsOk()) {
        return;
    }

    const auto cachedMeta = activePane->GetTreePanel()->GetItemMetadata(path);
    std::optional<std::filesystem::path> targetVolPath;
    if (const FilePanePanel* inactivePane = GetInactivePane()) {
        if (inactivePane->GetCurrentDirectory().IsOk()) {
            targetVolPath = ToFilesystemPath(inactivePane->GetCurrentDirectory().GetFullPath());
        }
    }

    FileCommanderDialogs::ShowItemDetailsDialog(
        this, m_fileManager, path, cachedMeta, targetVolPath,
        [this](const std::filesystem::path& dirFsPath, std::uintmax_t bytes) {
            if (m_leftPane != nullptr) {
                m_leftPane->GetTreePanel()->SetCalculatedDirectorySize(dirFsPath, bytes);
            }
            if (m_rightPane != nullptr) {
                m_rightPane->GetTreePanel()->SetCalculatedDirectorySize(dirFsPath, bytes);
            }
        });
}

void MainFrame::ApplyDetailColumnSettingsToPanes() {
    if (m_leftPane != nullptr) {
        m_leftPane->GetTreePanel()->SetDetailColumns(m_showMetadataColumns, m_showCreatedColumn,
                                                     m_showAttributesColumn);
    }
    if (m_rightPane != nullptr) {
        m_rightPane->GetTreePanel()->SetDetailColumns(m_showMetadataColumns, m_showCreatedColumn,
                                                      m_showAttributesColumn);
    }
}

void MainFrame::UpdateWindowTitle() {
    const FilePanePanel* active = GetActivePane();
    if (active != nullptr && active->GetCurrentDirectory().IsOk()) {
        SetTitle(wxString::Format("%s — %s", kApplicationTitle, active->GetCurrentDirectory().GetFullPath().c_str()));
    } else {
        SetTitle(kApplicationTitle);
    }
}

void MainFrame::UpdateStatusBar() {
    if (m_statusBar == nullptr) {
        return;
    }

    const FilePanePanel* active = GetActivePane();
    const FilePanePanel* target = GetInactivePane();
    if (active != nullptr && active->GetCurrentDirectory().IsOk()) {
        const wxString sideName = (m_activeSide == PaneSide::Left) ? _("Left") : _("Right");
        m_statusBar->SetStatusText(wxString::Format(_("Active [%s]: %s"), sideName.c_str(),
                                                    active->GetCurrentDirectory().GetFullPath().c_str()),
                                   0);
    }
    if (target != nullptr && target->GetCurrentDirectory().IsOk()) {
        m_statusBar->SetStatusText(
            wxString::Format(_("Target: %s"), target->GetCurrentDirectory().GetFullPath().c_str()), 1);
    }
    m_statusBar->SetStatusText(wxString::Format(_("Background jobs: %zu"), m_trackedJobs.size()), 2);
}

void MainFrame::HandlePaneAsyncJobSubmitted(PaneSide side, AsyncFileManager::JobId jobId,
                                            AsyncFileManager::OperationKind operation, const wxString& selectName) {
    const bool refreshBoth =
        (operation == AsyncFileManager::OperationKind::Copy || operation == AsyncFileManager::OperationKind::Move ||
         operation == AsyncFileManager::OperationKind::Trash ||
         operation == AsyncFileManager::OperationKind::DeletePermanent);
    RegisterTrackedJob(jobId, operation, side, refreshBoth, selectName);
}

void MainFrame::HandleTogglePauseJob(AsyncFileManager::JobId jobId, bool currentlyPaused) {
    if (currentlyPaused) {
        if (m_fileManager.ResumeJob(jobId) && m_operationBar != nullptr) {
            m_operationBar->SetPausedState(jobId, false);
        }
    } else {
        if (m_fileManager.PauseJob(jobId) && m_operationBar != nullptr) {
            m_operationBar->SetPausedState(jobId, true);
        }
    }
}

void MainFrame::HandleCancelJob(AsyncFileManager::JobId jobId) {
    m_pendingSizeScanDirs.clear();
    (void)m_fileManager.CancelJob(jobId);
}

void MainFrame::HandleAsyncJobStarted(AsyncFileManagerJobEvent& event) {
    const auto it = m_trackedJobs.find(event.jobId);
    if (it == m_trackedJobs.end()) {
        return;
    }
    it->second.started = true;
    SyncOperationBarQueueCount();
    if (m_operationBar != nullptr) {
        bool shouldDisplay = !m_operationBar->HasActiveJob();
        if (!shouldDisplay && event.operation != AsyncFileManager::OperationKind::ScanTreeSize) {
            const auto currentIt = m_trackedJobs.find(m_operationBar->GetActiveJobId());
            if (currentIt == m_trackedJobs.end() ||
                currentIt->second.operation == AsyncFileManager::OperationKind::ScanTreeSize) {
                shouldDisplay = true;
            }
        }
        if (shouldDisplay) {
            m_operationBar->ShowJobStarted(event.jobId, event.operation, it->second.summaryText);
        }
    }
}

void MainFrame::HandleAsyncJobProgress(AsyncFileManagerProgressEvent& event) {
    if (!m_trackedJobs.contains(event.progress.jobId)) {
        return;
    }
    SyncOperationBarQueueCount();
    if (m_operationBar != nullptr) {
        if (!m_operationBar->HasActiveJob() &&
            (event.progress.operation != AsyncFileManager::OperationKind::ScanTreeSize || !HasActiveMutationJob())) {
            m_operationBar->UpdateJobProgress(event.progress);
        } else if (m_operationBar->GetActiveJobId() == event.progress.jobId) {
            m_operationBar->UpdateJobProgress(event.progress);
        }
    }
}

void MainFrame::HandleAsyncJobPrompt(AsyncFileManagerPromptEvent& event) {
    const AsyncFileManager::PromptDecision decision = FileCommanderDialogs::ShowAsyncPromptDialog(this, event.prompt);
    (void)m_fileManager.ResolvePrompt(event.prompt.jobId, event.prompt.promptId, decision);
}

void MainFrame::HandleAsyncJobCompleted(AsyncFileManagerResultEvent& event) {
    if (event.jobId == m_listVolumesJobId) {
        m_listVolumesJobId = 0;
        if (event.Succeeded()) {
            if (m_leftPane != nullptr) {
                m_leftPane->SetVolumes(event.volumes);
            }
            if (m_rightPane != nullptr) {
                m_rightPane->SetVolumes(event.volumes);
            }
        }
        return;
    }

    const auto it = m_trackedJobs.find(event.jobId);
    if (it == m_trackedJobs.end()) {
        return;
    }

    const TrackedJobInfo info = it->second;
    m_trackedJobs.erase(it);
    SyncOperationBarQueueCount();

    if (m_operationBar != nullptr) {
        const bool wasDisplayed = !m_operationBar->HasActiveJob() || m_operationBar->GetActiveJobId() == event.jobId;
        if (wasDisplayed) {
            m_operationBar->ShowJobCompleted(event);
            if (!m_trackedJobs.empty()) {
                auto nextIt = std::ranges::find_if(m_trackedJobs, [](const auto& pair) {
                    return pair.second.started &&
                           pair.second.operation != AsyncFileManager::OperationKind::ScanTreeSize;
                });
                if (nextIt == m_trackedJobs.end()) {
                    nextIt = std::ranges::find_if(m_trackedJobs, [](const auto& pair) { return pair.second.started; });
                }
                if (nextIt == m_trackedJobs.end()) {
                    nextIt = m_trackedJobs.begin();
                }
                m_operationBar->ShowJobStarted(nextIt->first, nextIt->second.operation, nextIt->second.summaryText);
            }
        }
    }

    if (event.operation == AsyncFileManager::OperationKind::ScanTreeSize) {
        if (event.Succeeded() && event.treeSize.has_value() && event.treeSize->roots.size() == 1) {
            const std::filesystem::path& scannedRoot = event.treeSize->roots.front();
            const std::uintmax_t bytes = event.treeSize->logicalBytes;
            if (m_leftPane != nullptr) {
                m_leftPane->GetTreePanel()->SetCalculatedDirectorySize(scannedRoot, bytes);
            }
            if (m_rightPane != nullptr) {
                m_rightPane->GetTreePanel()->SetCalculatedDirectorySize(scannedRoot, bytes);
            }
        }
        StartNextQueuedFolderSizeScan();
        UpdateStatusBar();
        return;
    }

    if (event.operation == AsyncFileManager::OperationKind::Move && m_sharedClipboard &&
        m_sharedClipboard->operation == FileManagerTreePanel::SharedClipboard::Operation::Cut && event.Succeeded()) {
        m_sharedClipboard->files.clear();
        m_sharedClipboard->operation.reset();
        BroadcastClipboardDimmingRefresh();
    }

    UpdateWatcherSuppressionState();

    FilePanePanel* originPane = GetPane(info.originPane);
    FilePanePanel* otherPane = GetPane(info.originPane == PaneSide::Left ? PaneSide::Right : PaneSide::Left);

    const std::optional<wxString> selectOnOrigin = (!info.selectNameOnOrigin.IsEmpty() && event.Succeeded())
                                                       ? std::optional<wxString>(info.selectNameOnOrigin)
                                                       : std::nullopt;

    if (originPane != nullptr) {
        originPane->ReloadPane(selectOnOrigin);
    }

    if (otherPane != nullptr) {
        const bool sameDir = originPane != nullptr &&
                             IsSameFilePath(originPane->GetCurrentDirectory(), otherPane->GetCurrentDirectory());
        if (info.refreshBothPanes || sameDir) {
            otherPane->ReloadPane();
        }
    }

    if (event.outcome == AsyncFileManager::JobOutcome::Failed) {
        const wxString errMsg = !event.diagnostic.empty() ? wxString::FromUTF8(event.diagnostic)
                                                          : wxString::FromUTF8(event.error.message());
        wxMessageBox(errMsg.IsEmpty() ? wxString(_("File operation failed.")) : errMsg, _("Operation Failed"),
                     wxOK | wxICON_ERROR, this);
    }

    UpdateStatusBar();
}

void MainFrame::HandleViewFileAction(wxCommandEvent&) {
    const FilePanePanel* active = GetActivePane();
    if (active == nullptr) {
        return;
    }
    if (const auto target = active->GetTreePanel()->GetActiveItemPath(false)) {
        PreviewFile(*target);
    } else if (active->GetCurrentDirectory().IsOk()) {
        ShowDetailsForPath(active->GetCurrentDirectory());
    }
}

void MainFrame::HandleOpenAction(wxCommandEvent&) {
    FilePanePanel* active = GetActivePane();
    if (active == nullptr) {
        return;
    }
    if (const auto target = active->GetTreePanel()->GetActiveItemPath(true)) {
        if (!target->FileExists() && target->DirExists()) {
            active->NavigateToDirectory(wxFileName::DirName(target->GetFullPath()));
        } else {
            OpenItemInSystemOrPane(*target);
        }
    }
}

void MainFrame::HandleCopyAcrossAction(wxCommandEvent&) {
    StartCopyOrMoveAcrossPanes(false);
}

void MainFrame::HandleMoveAcrossAction(wxCommandEvent&) {
    StartCopyOrMoveAcrossPanes(true);
}

void MainFrame::HandleNewFolderAction(wxCommandEvent&) {
    if (const FilePanePanel* active = GetActivePane()) {
        active->GetTreePanel()->CreateFolder();
    }
}

void MainFrame::HandleNewFileAction(wxCommandEvent&) {
    if (const FilePanePanel* active = GetActivePane()) {
        active->GetTreePanel()->BeginCreateFile();
    }
}

void MainFrame::HandleRenameAction(wxCommandEvent& event) {
    if (FindFocusedTextEntry() != nullptr || IsInlineEditingActive()) {
        event.Skip();
        return;
    }
    if (const FilePanePanel* active = GetActivePane()) {
        active->GetTreePanel()->BeginRenameSelected();
    }
}

void MainFrame::HandleTrashAction(wxCommandEvent&) {
    if (const FilePanePanel* active = GetActivePane()) {
        active->GetTreePanel()->TrashSelected();
    }
}

void MainFrame::HandlePermanentDeleteAction(wxCommandEvent&) {
    if (const FilePanePanel* active = GetActivePane()) {
        active->GetTreePanel()->PermanentlyDeleteSelected();
    }
}

void MainFrame::HandleCalculateSizeAction(wxCommandEvent&) {
    const FilePanePanel* active = GetActivePane();
    if (active == nullptr) {
        return;
    }
    const auto selected = active->GetTreePanel()->GetSelectedDeletePaths();
    std::vector<wxFileName> dirs;
    for (const FileManagerTreePanel::DeletePrompt& item : selected) {
        if (item.isDirectory) {
            dirs.push_back(item.path);
        }
    }
    if (dirs.empty() && active->GetCurrentDirectory().IsOk()) {
        dirs.push_back(active->GetCurrentDirectory());
    }
    StartCalculateFolderSizes(dirs);
}

void MainFrame::HandlePropertiesAction(wxCommandEvent&) {
    const FilePanePanel* active = GetActivePane();
    if (active == nullptr) {
        return;
    }
    if (const auto item = active->GetTreePanel()->GetActiveItemPath(false)) {
        ShowDetailsForPath(*item);
    } else if (active->GetCurrentDirectory().IsOk()) {
        ShowDetailsForPath(active->GetCurrentDirectory());
    }
}

void MainFrame::HandleRefreshAllAction(wxCommandEvent&) {
    RefreshVolumes();
    if (m_leftPane != nullptr) {
        m_leftPane->ReloadPane();
    }
    if (m_rightPane != nullptr) {
        m_rightPane->ReloadPane();
    }
}

void MainFrame::HandleSwitchPaneAction(wxCommandEvent&) {
    SwitchActivePane();
}

void MainFrame::HandleSwapPanesAction(wxCommandEvent&) {
    if (m_leftPane == nullptr || m_rightPane == nullptr) {
        return;
    }
    const wxFileName leftDir = m_leftPane->GetCurrentDirectory();
    const wxFileName rightDir = m_rightPane->GetCurrentDirectory();
    if (leftDir.IsOk() && rightDir.IsOk()) {
        m_leftPane->NavigateToDirectory(rightDir);
        m_rightPane->NavigateToDirectory(leftDir);
    }
}

void MainFrame::HandleMatchTargetToSourceAction(wxCommandEvent&) {
    const FilePanePanel* source = GetActivePane();
    FilePanePanel* target = GetInactivePane();
    if (source != nullptr && target != nullptr && source->GetCurrentDirectory().IsOk()) {
        target->NavigateToDirectory(source->GetCurrentDirectory());
    }
}

void MainFrame::HandlePauseResumeMenuAction(wxCommandEvent&) {
    if (m_operationBar != nullptr && m_operationBar->HasActiveJob()) {
        HandleTogglePauseJob(m_operationBar->GetActiveJobId(), m_operationBar->IsActiveJobPaused());
    }
}

void MainFrame::HandleCancelOperationMenuAction(wxCommandEvent&) {
    if (m_operationBar != nullptr && m_operationBar->HasActiveJob()) {
        HandleCancelJob(m_operationBar->GetActiveJobId());
    }
}

void MainFrame::HandleNewWindowMenuItemClick(wxCommandEvent&) {
    const wxFileName leftDir = m_leftPane != nullptr ? m_leftPane->GetCurrentDirectory() : wxFileName{};
    const wxFileName rightDir = m_rightPane != nullptr ? m_rightPane->GetCurrentDirectory() : wxFileName{};
    auto* nextFrame = new MainFrame(nullptr, leftDir, rightDir);
    nextFrame->Show(true);
}

void MainFrame::HandleCloseMenuItemClick(wxCommandEvent&) {
    Close();
}

void MainFrame::HandleAboutMenuItemClick(wxCommandEvent&) {
    wxAboutDialogInfo info;
    info.SetName(kApplicationTitle);
    info.SetVersion(ROTFM_VERSION_STRING);
    info.SetDescription(_("A simple, native dual-pane file manager powered by AsyncFileManager."));
    info.SetCopyright("(C) 2026 Juraj Kavka");
    wxAboutBox(info, this);
}

void MainFrame::HandleCutMenuItemClick(wxCommandEvent& event) {
    if (wxTextEntry* entry = FindFocusedTextEntry()) {
        entry->Cut();
        return;
    }
    if (IsInlineEditingActive()) {
        event.Skip();
        return;
    }
    if (const FilePanePanel* active = GetActivePane()) {
        active->GetTreePanel()->Cut();
    }
}

void MainFrame::HandleCopyClipboardMenuItemClick(wxCommandEvent& event) {
    if (wxTextEntry* entry = FindFocusedTextEntry()) {
        entry->Copy();
        return;
    }
    if (IsInlineEditingActive()) {
        event.Skip();
        return;
    }
    if (const FilePanePanel* active = GetActivePane()) {
        active->GetTreePanel()->Copy();
    }
}

void MainFrame::HandlePasteClipboardMenuItemClick(wxCommandEvent& event) {
    if (wxTextEntry* entry = FindFocusedTextEntry()) {
        entry->Paste();
        return;
    }
    if (IsInlineEditingActive()) {
        event.Skip();
        return;
    }
    if (const FilePanePanel* active = GetActivePane()) {
        active->GetTreePanel()->Paste();
    }
}

void MainFrame::HandleSelectAllMenuItemClick(wxCommandEvent& event) {
    if (wxTextEntry* entry = FindFocusedTextEntry()) {
        entry->SelectAll();
        return;
    }
    if (IsInlineEditingActive()) {
        event.Skip();
        return;
    }
    if (FilePanePanel* active = GetActivePane()) {
        active->GetTreePanel()->SelectAllItems(true);
        active->FocusFileList();
    }
}

void MainFrame::HandleFindMenuItemClick(wxCommandEvent&) {
    if (m_findDialog == nullptr) {
        m_findDialog = new wxFindReplaceDialog(this, &m_findData, _("Find Item by Name"));
    }
    m_findDialog->Show(true);
    m_findDialog->Raise();
}

void MainFrame::HandleFindDialogFind(wxFindDialogEvent& event) {
    const FilePanePanel* active = GetActivePane();
    if (active == nullptr) {
        return;
    }
    if (!active->GetTreePanel()->FindName(event.GetFindString(), GetTextSearchOptions(event))) {
        wxBell();
    }
}

void MainFrame::HandleFindDialogClose(wxFindDialogEvent&) {
    if (m_findDialog != nullptr) {
        m_findDialog->Destroy();
        m_findDialog = nullptr;
    }
}

void MainFrame::HandleViewLayoutMenuItemClick(wxCommandEvent& event) {
    FilePanePanel* active = GetActivePane();
    if (active == nullptr) {
        return;
    }
    const FileTreeViewPanel::LayoutMode mode =
        (event.GetId() == kIdViewTree) ? FileTreeViewPanel::LayoutMode::Tree : FileTreeViewPanel::LayoutMode::FlatList;
    active->SetLayoutMode(mode);
}

void MainFrame::HandleExpandAllMenuItemClick(wxCommandEvent&) {
    if (const FilePanePanel* active = GetActivePane()) {
        active->GetTreePanel()->ExpandAll();
    }
}

void MainFrame::HandleCollapseAllMenuItemClick(wxCommandEvent&) {
    if (const FilePanePanel* active = GetActivePane()) {
        active->GetTreePanel()->CollapseAll();
    }
}

void MainFrame::HandleToggleMetadataColumnsClick(wxCommandEvent& event) {
    m_showMetadataColumns = event.IsChecked();
    ApplyDetailColumnSettingsToPanes();
}

void MainFrame::HandleToggleCreatedColumnClick(wxCommandEvent& event) {
    m_showCreatedColumn = event.IsChecked();
    ApplyDetailColumnSettingsToPanes();
}

void MainFrame::HandleToggleAttributesColumnClick(wxCommandEvent& event) {
    m_showAttributesColumn = event.IsChecked();
    ApplyDetailColumnSettingsToPanes();
}

void MainFrame::HandleToggleHiddenFilesClick(wxCommandEvent& event) {
    m_showHiddenFiles = event.IsChecked();
    if (m_leftPane != nullptr) {
        m_leftPane->GetTreePanel()->SetShowHiddenFiles(m_showHiddenFiles);
    }
    if (m_rightPane != nullptr) {
        m_rightPane->GetTreePanel()->SetShowHiddenFiles(m_showHiddenFiles);
    }
}

void MainFrame::HandleSortFieldMenuItemClick(wxCommandEvent& event) {
    const FilePanePanel* active = GetActivePane();
    if (active == nullptr) {
        return;
    }
    AsyncFileManager::DirectorySortField field = AsyncFileManager::DirectorySortField::Name;
    if (event.GetId() == kIdSortBySize) {
        field = AsyncFileManager::DirectorySortField::Size;
    } else if (event.GetId() == kIdSortByModified) {
        field = AsyncFileManager::DirectorySortField::ModifiedTime;
    } else if (event.GetId() == kIdSortByCreated) {
        field = AsyncFileManager::DirectorySortField::CreatedTime;
    } else if (event.GetId() == kIdSortByExtension) {
        field = AsyncFileManager::DirectorySortField::Extension;
    }
    active->GetTreePanel()->SetSortOrder(field, active->GetTreePanel()->IsSortAscending());
}

void MainFrame::HandleSortDirectionMenuItemClick(wxCommandEvent& event) {
    const FilePanePanel* active = GetActivePane();
    if (active == nullptr) {
        return;
    }
    const bool ascending = (event.GetId() == kIdSortAscending);
    active->GetTreePanel()->SetSortOrder(active->GetTreePanel()->GetSortField(), ascending);
}

void MainFrame::HandleUpdateSelectionAction(wxUpdateUIEvent& event) {
    if (event.GetId() == kIdRenameItem && (FindFocusedTextEntry() != nullptr || IsInlineEditingActive())) {
        event.Enable(false);
        return;
    }
    const FilePanePanel* active = GetActivePane();
    if (active == nullptr) {
        event.Enable(false);
        return;
    }
    const auto selected = active->GetTreePanel()->GetSelectedPaths();
    if (event.GetId() == kIdRenameItem) {
        event.Enable(selected.size() == 1);
    } else {
        event.Enable(!selected.empty());
    }
}

void MainFrame::HandleUpdateCutMenuItem(wxUpdateUIEvent& event) {
    if (const wxTextEntry* entry = FindFocusedTextEntry()) {
        event.Enable(entry->CanCut());
        return;
    }
    if (IsInlineEditingActive()) {
        event.Enable(true);
        return;
    }
    const FilePanePanel* active = GetActivePane();
    event.Enable(active != nullptr && active->GetTreePanel()->CanCut());
}

void MainFrame::HandleUpdateCopyMenuItem(wxUpdateUIEvent& event) {
    if (const wxTextEntry* entry = FindFocusedTextEntry()) {
        event.Enable(entry->CanCopy());
        return;
    }
    if (IsInlineEditingActive()) {
        event.Enable(true);
        return;
    }
    const FilePanePanel* active = GetActivePane();
    event.Enable(active != nullptr && active->GetTreePanel()->CanCopy());
}

void MainFrame::HandleUpdatePasteMenuItem(wxUpdateUIEvent& event) {
    if (const wxTextEntry* entry = FindFocusedTextEntry()) {
        event.Enable(entry->CanPaste());
        return;
    }
    if (IsInlineEditingActive()) {
        event.Enable(true);
        return;
    }
    const FilePanePanel* active = GetActivePane();
    event.Enable(active != nullptr && active->GetTreePanel()->CanPaste());
}

void MainFrame::HandleUpdateViewMenuItems(wxUpdateUIEvent& event) {
    const FilePanePanel* active = GetActivePane();
    if (active == nullptr) {
        return;
    }
    const FileManagerTreePanel* tree = active->GetTreePanel();
    const bool isTreeMode = (active->GetLayoutMode() == FileTreeViewPanel::LayoutMode::Tree);
    const AsyncFileManager::DirectorySortField sortField = tree->GetSortField();

    switch (event.GetId()) {
        case kIdViewList:
            event.Check(!isTreeMode);
            break;
        case kIdViewTree:
            event.Check(isTreeMode);
            break;
        case kIdExpandAll:
        case kIdCollapseAll:
            event.Enable(isTreeMode);
            break;
        case kIdShowMetadataColumns:
            event.Check(tree->IsShowingMetadataColumns());
            break;
        case kIdShowCreatedColumn:
            event.Enable(tree->IsShowingMetadataColumns());
            event.Check(tree->IsShowingCreatedColumn());
            break;
        case kIdShowAttributesColumn:
            event.Enable(tree->IsShowingMetadataColumns());
            event.Check(tree->IsShowingAttributesColumn());
            break;
        case kIdShowHiddenFiles:
            event.Check(tree->IsShowingHiddenFiles());
            break;
        case kIdSortByName:
            event.Check(sortField == AsyncFileManager::DirectorySortField::Name);
            break;
        case kIdSortBySize:
            event.Check(sortField == AsyncFileManager::DirectorySortField::Size);
            break;
        case kIdSortByModified:
            event.Check(sortField == AsyncFileManager::DirectorySortField::ModifiedTime);
            break;
        case kIdSortByCreated:
            event.Check(sortField == AsyncFileManager::DirectorySortField::CreatedTime);
            break;
        case kIdSortByExtension:
            event.Check(sortField == AsyncFileManager::DirectorySortField::Extension);
            break;
        case kIdSortAscending:
            event.Check(tree->IsSortAscending());
            break;
        case kIdSortDescending:
            event.Check(!tree->IsSortAscending());
            break;
        default:
            break;
    }
}

void MainFrame::HandleUpdateActiveJobMenuItems(wxUpdateUIEvent& event) {
    event.Enable(m_operationBar != nullptr && m_operationBar->HasActiveJob());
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
        wxMessageBox(_("The new appearance setting has been saved and will take effect next time ROT FM starts."),
                     _("Appearance"), wxOK | wxICON_INFORMATION, this);
        return;
    }

    CallAfter([]() {
        for (wxWindow* window : wxTopLevelWindows) {
            if (auto* frame = dynamic_cast<MainFrame*>(window)) {
                frame->RefreshFrameAppearance();
            }
        }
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

void MainFrame::HandleChooseDefaultDirectory(wxCommandEvent&) {
    const wxFileName currentDefault = rottools::ResolveDefaultFileBrowserDirectory();
    wxDirDialog dialog(this, _("Choose Default Directory"), currentDefault.GetFullPath(),
                       wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
    if (dialog.ShowModal() == wxID_OK) {
        rottools::SaveDefaultFileBrowserDirectory(wxFileName::DirName(dialog.GetPath()));
    }
}

void MainFrame::HandleResetDefaultDirectory(wxCommandEvent&) {
    rottools::SaveDefaultFileBrowserDirectory(wxFileName{});
}

void MainFrame::HandleCloseWindow(wxCloseEvent& event) {
    if (event.CanVeto() && HasActiveMutationJob()) {
        wxMessageDialog dlg(this,
                            _("A file operation is still in progress.\n\nCancel the operation and close this window?"),
                            kApplicationTitle, wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
        if (dlg.ShowModal() != wxID_YES) {
            event.Veto();
            return;
        }
    }
    event.Skip();
}

void MainFrame::HandleSystemColourChanged(wxSysColourChangedEvent& event) {
    RefreshFrameAppearance();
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
