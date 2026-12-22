#include "MainFrame.h"

#include <wx/aboutdlg.h>
#include <wx/artprov.h>
#include <wx/filedlg.h>
#include <wx/fontdlg.h>
#include <wx/intl.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stc/stc.h>
#include <wx/stockitem.h>
#include <wx/textdlg.h>
#include <wx/utils.h>

#include <algorithm>
#include <functional>
#include <limits>
#include <utility>

#if !defined(__WXOSX__) && __has_include("AppIconData.h")
#include "AppIcon.h"
#include "AppIconData.h"
#define ROTCSV_HAS_APP_ICON_DATA 1
#endif
#include "AppConfigFunctions.h"
#include "FileDropTarget.h"
#include "FsWatcher.h"
#include "HelperFunctions.h"
#include "version.h"

namespace {
constexpr auto kCsvFileWildcard = "CSV files (*.csv)|*.csv|All files (*.*)|*.*";
constexpr auto kApplicationTitle = "ROT Csv";
constexpr std::size_t kMaximumSearchSeedLength = 150;
constexpr int kSourceSyncDelayMs = 180;
constexpr int kFindDialogMarginDip = 12;

enum {
    kFirstRowAsHeaderMenuId = wxID_HIGHEST + 1,
    kInsertRowAboveMenuId,
    kInsertRowBelowMenuId,
    kDeleteRowsMenuId,
    kInsertColLeftMenuId,
    kInsertColRightMenuId,
    kDeleteColsMenuId,
    kAutoSizeColsMenuId,
};
}  // namespace

MainFrame::MainFrame(wxWindow* parent, const wxFileName& initialDirectory) : MainFrameWx(parent) {
    SetTitle(kApplicationTitle);
    m_fileBrowserWidth = FromDIP(260);

#ifdef ROTCSV_HAS_APP_ICON_DATA
    SetIcons(rottools::MakeIconBundle(kAppIconPngs, kAppIconPngCount));
#endif

    ConfigureMenusAndToolbar();

    m_sourceSyncTimer.SetOwner(this);

    m_mainSplitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_3D | wxSP_LIVE_UPDATE);

    m_fileBrowserPanel = new FileBrowserTreePanel(
        m_mainSplitter,
        {.onFileOpened = std::bind_front(&MainFrame::HandleOpenFile, this),
         .onDirectoryChanged = std::bind_front(&MainFrame::HandleDirectoryChanged, this),
         .onHomeRequested = std::bind_front(&MainFrame::HandleFileBrowserHomeRequested, this),
         .onCloseRequested = std::bind_front(&MainFrame::HandleFileBrowserCloseRequested, this),
         .selectNewFileName = std::bind_front(&MainFrame::HandleSelectBrowserFileName, this),
         .onCreateFileError = std::bind_front(&MainFrame::HandleBrowserCreateFileError, this),
         .selectNewFolderName = std::bind_front(&MainFrame::HandleSelectBrowserFolderName, this),
         .onCreateFolderError = std::bind_front(&MainFrame::HandleBrowserCreateFolderError, this),
         .onConfirmMoveToTrash = std::bind_front(&MainFrame::HandleConfirmBrowserMoveToTrash, this),
         .onConfirmPermanentlyDelete = std::bind_front(&MainFrame::HandleConfirmBrowserPermanentlyDelete, this),
         .onPathDeleted = std::bind_front(&MainFrame::HandleBrowserPathDeleted, this),
         .onDeleteError = std::bind_front(&MainFrame::HandleBrowserDeleteError, this),
         .onMoveError = std::bind_front(&MainFrame::HandleFileTreeBrowserMoveError, this),
         .onBeforeMove = std::bind_front(&MainFrame::HandleFileTreeBrowserBeforeMove, this),
         .onPathMoved = std::bind_front(&MainFrame::HandleFileTreeBrowserPathMoved, this),
         .onCopyError = std::bind_front(&MainFrame::HandleFileTreeBrowserCopyError, this),
         .onConfirmOverwrite = std::bind_front(&MainFrame::HandleFileTreeBrowserConfirmOverwrite, this),
         .onPathCopied = std::bind_front(&MainFrame::HandleFileTreeBrowserDestinationUpdated, this),
         .onRenameError = std::bind_front(&MainFrame::HandleFileTreeBrowserRenameError, this)},
        {{_("CSV files"), {"csv"}}, {_("All files"), {FileBrowserTreePanel::kFilterAllFiles}}});

    PopulateFileBrowserKeyboardLayoutMenu();
    PopulateDefaultFileBrowserDirectoryMenu();

    m_rightSplitter =
        new wxSplitterWindow(m_mainSplitter, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_3D | wxSP_LIVE_UPDATE);

    m_csvEditor = new CsvEditor(
        m_rightSplitter,
        {.documentChanged = std::bind_front(&MainFrame::HandleCsvDocumentChanged, this),
         .statusChanged = std::bind_front(&MainFrame::HandleCsvStatusChanged, this),
         .confirmSaveBeforeDiscard = std::bind_front(&MainFrame::HandleConfirmSaveBeforeDiscard, this),
         .confirmOverwriteExternalChanges = std::bind_front(&MainFrame::HandleConfirmOverwriteExternalChanges, this),
         .onError = std::bind_front(&MainFrame::HandleCsvError, this),
         .documentWatchRequested = std::bind_front(&MainFrame::HandleDocumentWatchRequested, this),
         .selectOpenFile = std::bind_front(&MainFrame::HandleSelectOpenFile, this),
         .selectSaveFile = std::bind_front(&MainFrame::HandleSelectSaveFile, this),
         .firstRowAsHeaderChanged = std::bind_front(&MainFrame::HandleFirstRowAsHeaderChanged, this)});

    m_csvSourcePanel = new ScintillaTextEditorPanel(
        m_rightSplitter, {.syntax = Syntax::None, .lineNumbers = true, .wordWrap = false, .readOnly = false},
        {.onEditorContextMenuOpening = std::bind_front(&MainFrame::HandleCsvSourceContextMenuOpening, this)});

    const wxFont savedFont = rottools::LoadEditorFont(m_csvSourcePanel->GetEditorFont());
    m_csvSourcePanel->SetEditorFont(savedFont);
    m_csvEditor->SetTableFont(savedFont);
    m_csvSourcePanel->Hide();

    m_rightSplitter->SetMinimumPaneSize(100);
    m_rightSplitter->Initialize(m_csvEditor);

    m_mainSplitter->SetMinimumPaneSize(100);
    m_mainSplitter->Initialize(m_rightSplitter);
    m_fileBrowserPanel->Hide();

    m_viewMenu->Check(wxID_TOGGLE_FILE_BROWSER_MENU_ITEM, false);
    m_viewMenu->Check(wxID_TOGGLE_MARKDOWN_EDITOR_PANEL_MENU_ITEM, false);
    m_viewMenu->Check(wxID_WORDWRAP, false);

    wxSizer* mainSizer = GetSizer();
    mainSizer->Add(m_mainSplitter, 1, wxEXPAND | wxALL, 0);

    Bind(wxEVT_MENU, &MainFrame::HandleNewFileMenuItemClick, this, wxID_NEW_FILE);
    Bind(wxEVT_MENU, &MainFrame::HandleNewWindowMenuItemClick, this, wxID_NEW_WINDOW_MENU_ITEM);
    Bind(wxEVT_CLOSE_WINDOW, &MainFrame::HandleCloseWindow, this);
    Bind(wxEVT_MENU, &MainFrame::HandleCloseMenuItemClick, this, wxID_CLOSE);
    Bind(wxEVT_MENU, &MainFrame::HandleAboutMenuItemClick, this, wxID_ABOUT);
    Bind(wxEVT_MENU, &MainFrame::HandleOpenFileMenuItemClick, this, wxID_OPEN);
    Bind(wxEVT_UPDATE_UI, &FileBrowserTreePanel::HandleUpdateOpenMenuItem, m_fileBrowserPanel, wxID_OPEN);
    Bind(wxEVT_MENU, &MainFrame::HandleSaveMenuItemClick, this, wxID_SAVE);
    Bind(wxEVT_MENU, &MainFrame::HandleSaveAsMenuItemClick, this, wxID_SAVEAS);

    Bind(wxEVT_MENU, &MainFrame::HandleUndoMenuItemClick, this, wxID_UNDO);
    Bind(wxEVT_MENU, &MainFrame::HandleRedoMenuItemClick, this, wxID_REDO);
    Bind(wxEVT_MENU, &MainFrame::HandleCopyMenuItemClick, this, wxID_COPY);
    Bind(wxEVT_MENU, &MainFrame::HandleCutMenuItemClick, this, wxID_CUT);
    Bind(wxEVT_MENU, &MainFrame::HandlePasteMenuItemClick, this, wxID_PASTE);
    Bind(wxEVT_MENU, &MainFrame::HandleSelectAllMenuItemClick, this, wxID_SELECTALL);
    Bind(wxEVT_MENU, &MainFrame::HandleFindMenuItemClick, this, wxID_FIND);
    Bind(wxEVT_MENU, &MainFrame::HandleReplaceMenuItemClick, this, wxID_REPLACE);

    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateUndoMenuItem, this, wxID_UNDO);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateRedoMenuItem, this, wxID_REDO);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateCopyMenuItem, this, wxID_COPY);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateCutMenuItem, this, wxID_CUT);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdatePasteMenuItem, this, wxID_PASTE);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateSelectAllMenuItem, this, wxID_SELECTALL);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateFindMenuItem, this, wxID_FIND);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateReplaceMenuItem, this, wxID_REPLACE);

    Bind(wxEVT_FIND, &MainFrame::HandleFindDialogFind, this);
    Bind(wxEVT_FIND_NEXT, &MainFrame::HandleFindDialogFind, this);
    Bind(wxEVT_FIND_REPLACE, &MainFrame::HandleFindDialogReplace, this);
    Bind(wxEVT_FIND_REPLACE_ALL, &MainFrame::HandleFindDialogReplaceAll, this);
    Bind(wxEVT_FIND_CLOSE, &MainFrame::HandleFindDialogClose, this);

    Bind(wxEVT_MENU, &MainFrame::HandleFirstRowAsHeaderMenuItemClick, this, kFirstRowAsHeaderMenuId);
    Bind(wxEVT_MENU, &MainFrame::HandleInsertRowAboveMenuItemClick, this, kInsertRowAboveMenuId);
    Bind(wxEVT_MENU, &MainFrame::HandleInsertRowBelowMenuItemClick, this, kInsertRowBelowMenuId);
    Bind(wxEVT_MENU, &MainFrame::HandleDeleteRowsMenuItemClick, this, kDeleteRowsMenuId);
    Bind(wxEVT_MENU, &MainFrame::HandleInsertColumnLeftMenuItemClick, this, kInsertColLeftMenuId);
    Bind(wxEVT_MENU, &MainFrame::HandleInsertColumnRightMenuItemClick, this, kInsertColRightMenuId);
    Bind(wxEVT_MENU, &MainFrame::HandleDeleteColumnsMenuItemClick, this, kDeleteColsMenuId);
    Bind(wxEVT_MENU, &MainFrame::HandleAutoSizeColumnsMenuItemClick, this, kAutoSizeColsMenuId);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateFirstRowAsHeaderMenuItem, this, kFirstRowAsHeaderMenuId);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateDeleteRowsMenuItem, this, kDeleteRowsMenuId);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateDeleteColumnsMenuItem, this, kDeleteColsMenuId);

    Bind(wxEVT_MENU, &MainFrame::HandleToggleFileBrowserMenuItemClick, this, wxID_TOGGLE_FILE_BROWSER_MENU_ITEM);
    Bind(wxEVT_MENU, &MainFrame::HandleToggleCsvSourceMenuItemClick, this, wxID_TOGGLE_MARKDOWN_EDITOR_PANEL_MENU_ITEM);
    Bind(wxEVT_MENU, &MainFrame::HandleWordWrapMenuItemClick, this, wxID_WORDWRAP);
    Bind(wxEVT_MENU, &MainFrame::HandleFontMenuItemClick, this, wxID_FONT);
    Bind(wxEVT_MENU_OPEN, &MainFrame::HandleBookmarksMenuOpen, this);
#ifdef __WXOSX__
    Bind(wxEVT_MENU_HIGHLIGHT, &MainFrame::HandleMenuHighlight, this);
#endif
    Bind(wxEVT_MENU, &MainFrame::HandleAddOrRemoveDirectoryBookmark, this, m_bookmarkCurrentDirectoryMenuItem->GetId());
    Bind(wxEVT_MENU, &MainFrame::HandleAddOrRemoveDocumentBookmark, this, m_bookmarkCurrentDocumentMenuItem->GetId());
    Bind(wxEVT_MENU, &MainFrame::HandleOpenBookmark, this, m_bookmarkMenuBaseId,
         m_bookmarkMenuBaseId + static_cast<int>(BookmarkStore::MaximumBookmarks) - 1);

    Bind(wxEVT_TOOL, &MainFrame::HandleNewFileMenuItemClick, this, m_newFileTool->GetId());
    Bind(wxEVT_TOOL, &MainFrame::HandleOpenToolClick, this, m_fileOpenTool->GetId());
    Bind(wxEVT_TOOL, &MainFrame::HandleEditToolClick, this, m_editTool->GetId());
    Bind(wxEVT_TOOL, &MainFrame::HandleSaveMenuItemClick, this, m_saveTool->GetId());
    Bind(wxEVT_TOOL, &MainFrame::HandleSaveAsMenuItemClick, this, m_saveAsTool->GetId());

    m_csvSourcePanel->Bind(wxEVT_STC_CHANGE, &MainFrame::HandleSourcePanelTextChanged, this);
    Bind(wxEVT_TIMER, &MainFrame::HandleSourceSyncTimer, this, m_sourceSyncTimer.GetId());

    wxFileName directory = initialDirectory;
    if (!directory.IsOk() || !directory.DirExists()) {
        directory = rottools::ResolveDefaultFileBrowserDirectory();
    }
    m_fileBrowserPanel->ListDir(directory);

    m_bookmarkStore = std::make_unique<BookmarkStore>(std::bind_front(&MainFrame::HandleBookmarksChanged, this));
    m_bookmarkStore->Initialize();

    m_csvEditor->DiscardDocument();
    Layout();

    SetDropTarget(new FileDropTarget(std::bind_front(&MainFrame::HandleOpenFile, this)));
    m_csvEditor->FocusGrid();
}

MainFrame::~MainFrame() {
    m_sourceSyncTimer.Stop();
    if (m_csvSourcePanel != nullptr) {
        m_csvSourcePanel->Unbind(wxEVT_STC_CHANGE, &MainFrame::HandleSourcePanelTextChanged, this);
    }
    m_documentWatcher.reset();
    m_browserWatcher.reset();
    if (m_findDialog != nullptr) {
        m_findDialog->Destroy();
        m_findDialog = nullptr;
    }
}

void MainFrame::ConfigureMenusAndToolbar() {
    const long stockLabelFlags = wxSTOCK_WITH_MNEMONIC | wxSTOCK_WITH_ACCELERATOR;

    if (m_fileMenu->FindItem(wxID_CLOSE) == nullptr) {
        m_fileMenu->AppendSeparator();
        m_fileMenu->Append(wxID_CLOSE, _("&Close\tCtrl+W"));
    }

    m_editMenu->FindItem(wxID_UNDO)->SetItemLabel(wxGetStockLabel(wxID_UNDO, stockLabelFlags));
    m_editMenu->FindItem(wxID_REDO)->SetItemLabel(wxGetStockLabel(wxID_REDO, stockLabelFlags));
    m_editMenu->FindItem(wxID_COPY)->SetItemLabel(wxGetStockLabel(wxID_COPY, stockLabelFlags));
    m_editMenu->FindItem(wxID_CUT)->SetItemLabel(wxGetStockLabel(wxID_CUT, stockLabelFlags));
    m_editMenu->FindItem(wxID_PASTE)->SetItemLabel(wxGetStockLabel(wxID_PASTE, stockLabelFlags));
    if (wxMenuItem* findItem = m_editMenu->FindItem(wxID_FIND)) {
        findItem->SetItemLabel(wxGetStockLabel(wxID_FIND, stockLabelFlags));
    }
    if (wxMenuItem* replaceItem = m_editMenu->FindItem(wxID_REPLACE)) {
        replaceItem->SetItemLabel(wxGetStockLabel(wxID_REPLACE, stockLabelFlags));
    }
    if (m_editMenu->FindItem(wxID_SELECTALL) == nullptr) {
        std::size_t pastePosition = 0;
        if (m_editMenu->FindChildItem(wxID_PASTE, &pastePosition) != nullptr) {
            m_editMenu->Insert(pastePosition + 1, wxID_SELECTALL, wxGetStockLabel(wxID_SELECTALL, stockLabelFlags));
        } else {
            m_editMenu->Append(wxID_SELECTALL, wxGetStockLabel(wxID_SELECTALL, stockLabelFlags));
        }
    }

    m_tableMenu = new wxMenu();
    m_tableMenu->AppendCheckItem(kFirstRowAsHeaderMenuId, _("First Row As Header"));
    m_tableMenu->AppendSeparator();
    m_tableMenu->Append(kInsertRowAboveMenuId, _("Insert Row Above"));
    m_tableMenu->Append(kInsertRowBelowMenuId, _("Insert Row Below"));
    m_tableMenu->Append(kDeleteRowsMenuId, _("Delete Selected Row(s)"));
    m_tableMenu->AppendSeparator();
    m_tableMenu->Append(kInsertColLeftMenuId, _("Insert Column Left"));
    m_tableMenu->Append(kInsertColRightMenuId, _("Insert Column Right"));
    m_tableMenu->Append(kDeleteColsMenuId, _("Delete Selected Column(s)"));
    m_tableMenu->AppendSeparator();
    m_tableMenu->Append(kAutoSizeColsMenuId, _("Auto-Size Columns"));
    MenuBar->Insert(2, m_tableMenu, _("Table"));

    if (wxMenuItem* soloItem = m_viewMenu->FindItem(wxID_SOLO_WEB_VIEW_PANEL_MENU_ITEM)) {
        m_viewMenu->Destroy(soloItem);
    }
    if (wxMenuItem* htmlSourceItem = m_viewMenu->FindItem(wxID_TOGGLE_HTML_SOURCE_PANEL_MENU_ITEM)) {
        m_viewMenu->Destroy(htmlSourceItem);
    }
    if (wxMenuItem* csvSourceItem = m_viewMenu->FindItem(wxID_TOGGLE_MARKDOWN_EDITOR_PANEL_MENU_ITEM)) {
        csvSourceItem->SetItemLabel(_("CSV Source"));
    }
    const wxMenuItemList& viewItems = m_viewMenu->GetMenuItems();
    const auto themeItemIt = std::find_if(viewItems.begin(), viewItems.end(), [this](const wxMenuItem* item) {
        return item->GetSubMenu() == m_themeSubmenu;
    });
    if (themeItemIt != viewItems.end()) {
        m_viewMenu->Destroy(*themeItemIt);
        m_themeSubmenu = nullptr;
    }

    m_bookmarkCurrentDirectoryMenuItem =
        m_bookmarksMenu->Append(wxWindow::NewControlId(), _("Bookmark Current Directory\tCtrl+Shift+D"));
    m_bookmarkCurrentDocumentMenuItem =
        m_bookmarksMenu->Append(wxWindow::NewControlId(), _("Bookmark Current Document\tCtrl+D"));
    m_bookmarkMenuBaseId = wxWindow::NewControlId(static_cast<int>(BookmarkStore::MaximumBookmarks));

    toolBar->SetToolShortHelp(m_fileOpenTool->GetId(), _("Open"));
    toolBar->SetToolLongHelp(m_fileOpenTool->GetId(), _("Open a CSV file"));
    toolBar->SetToolShortHelp(m_newFileTool->GetId(), _("New File"));
    toolBar->SetToolLongHelp(m_newFileTool->GetId(), _("Create a new CSV document"));
    toolBar->SetToolShortHelp(m_saveTool->GetId(), _("Save"));
    toolBar->SetToolLongHelp(m_saveTool->GetId(), _("Save the current CSV file"));
    toolBar->SetToolShortHelp(m_saveAsTool->GetId(), _("Save As"));
    toolBar->SetToolLongHelp(m_saveAsTool->GetId(), _("Save the current CSV file with a new name"));
    toolBar->SetToolShortHelp(m_editTool->GetId(), _("CSV Source"));
    toolBar->SetToolLongHelp(m_editTool->GetId(), _("Show or hide the CSV source editor"));
}

void MainFrame::HandleNewFileMenuItemClick(wxCommandEvent&) {
    if (!ConfirmSaveAllBeforeDiscard()) {
        return;
    }

    m_csvEditor->DiscardDocument();
    m_csvEditor->FocusGrid();
}

void MainFrame::HandleNewWindowMenuItemClick(wxCommandEvent&) {
    (new MainFrame(nullptr, m_fileBrowserPanel->GetCurrentDirectory()))->Show(true);
}

void MainFrame::HandleCloseWindow(wxCloseEvent& event) {
    if (event.CanVeto() && !ConfirmSaveAllBeforeDiscard()) {
        event.Veto();
        return;
    }
    event.Skip();
}

void MainFrame::HandleCloseMenuItemClick(wxCommandEvent&) {
    Close();
}

void MainFrame::HandleAboutMenuItemClick(wxCommandEvent&) {
    wxAboutDialogInfo info;
    info.SetName(kApplicationTitle);
    info.SetVersion(ROTCSV_VERSION_STRING);
    info.SetDescription(_("A native CSV table and source editor") + wxS("\n\n") +
                        wxString::Format(_("Built with %s"), wxGetLibraryVersionInfo().GetVersionString()));
    wxAboutBox(info, this);
}

void MainFrame::HandleOpenFileMenuItemClick(wxCommandEvent& event) {
    if (event.GetId() == wxID_OPEN && m_fileBrowserPanel && m_fileBrowserPanel->HandleOpenMenuCommand()) {
        return;
    }
    HandleOpenToolClick(event);
}

void MainFrame::HandleOpenToolClick(wxCommandEvent&) {
    const std::optional<wxFileName> selected = HandleSelectOpenFile();
    if (selected && selected->IsOk()) {
        HandleOpenFile(*selected);
    }
}

void MainFrame::HandleEditToolClick(wxCommandEvent&) {
    if (m_rightSplitter->IsSplit()) {
        HideCsvSourcePanel();
    } else {
        ShowCsvSourcePanel(true);
    }
}

void MainFrame::HandleSaveMenuItemClick(wxCommandEvent&) {
    (void)SaveDocument();
}

void MainFrame::HandleSaveAsMenuItemClick(wxCommandEvent&) {
    (void)SaveDocumentAs();
}

void MainFrame::HandleOpenFile(const wxFileName& filePath) {
    wxFileName absolutePath(filePath);
    absolutePath.MakeAbsolute();

    if (IsSameFilePath(m_csvEditor->GetCurrentFile(), absolutePath)) {
        if (m_sourceHasSyntaxError && m_csvSourcePanel->IsShown()) {
            m_csvSourcePanel->FocusEditor();
        } else {
            m_csvEditor->FocusGrid();
        }
        return;
    }

    FlushSourceSync();
    if (!absolutePath.FileExists() || !absolutePath.IsFileReadable()) {
        (void)m_csvEditor->OpenFile(absolutePath, false);
        return;
    }

    if (!ConfirmSaveAllBeforeDiscard()) {
        return;
    }

    if (m_csvEditor->OpenFile(absolutePath, false)) {
        m_csvEditor->FocusGrid();
    }
}

void MainFrame::HandleUndoMenuItemClick(wxCommandEvent&) {
    if (ContainsFocus(m_csvSourcePanel)) {
        m_csvSourcePanel->Undo();
    } else if (ContainsFocus(m_csvEditor)) {
        m_csvEditor->Undo();
        m_csvEditor->FocusGrid();
    }
}

void MainFrame::HandleRedoMenuItemClick(wxCommandEvent&) {
    if (ContainsFocus(m_csvSourcePanel)) {
        m_csvSourcePanel->Redo();
    } else if (ContainsFocus(m_csvEditor)) {
        m_csvEditor->Redo();
        m_csvEditor->FocusGrid();
    }
}

void MainFrame::HandleCopyMenuItemClick(wxCommandEvent&) {
    if (ContainsFocus(m_fileBrowserPanel)) {
        m_fileBrowserPanel->Copy();
    } else if (ContainsFocus(m_csvSourcePanel)) {
        m_csvSourcePanel->Copy();
    } else if (ContainsFocus(m_csvEditor)) {
        m_csvEditor->Copy();
        m_csvEditor->FocusGrid();
    }
}

void MainFrame::HandleCutMenuItemClick(wxCommandEvent&) {
    if (ContainsFocus(m_fileBrowserPanel)) {
        m_fileBrowserPanel->Cut();
    } else if (ContainsFocus(m_csvSourcePanel)) {
        m_csvSourcePanel->Cut();
    } else if (ContainsFocus(m_csvEditor)) {
        m_csvEditor->Cut();
        m_csvEditor->FocusGrid();
    }
}

void MainFrame::HandlePasteMenuItemClick(wxCommandEvent&) {
    if (ContainsFocus(m_fileBrowserPanel)) {
        m_fileBrowserPanel->Paste();
    } else if (ContainsFocus(m_csvSourcePanel)) {
        m_csvSourcePanel->Paste();
    } else if (ContainsFocus(m_csvEditor)) {
        m_csvEditor->Paste();
        m_csvEditor->FocusGrid();
    }
}

void MainFrame::HandleSelectAllMenuItemClick(wxCommandEvent&) {
    if (ContainsFocus(m_csvSourcePanel)) {
        m_csvSourcePanel->SelectAll();
    } else if (ContainsFocus(m_csvEditor)) {
        m_csvEditor->SelectAll();
        m_csvEditor->FocusGrid();
    }
}

void MainFrame::HandleUpdateUndoMenuItem(wxUpdateUIEvent& event) {
    if (ContainsFocus(m_csvSourcePanel)) {
        event.Enable(m_csvSourcePanel->CanUndo());
    } else if (ContainsFocus(m_csvEditor)) {
        event.Enable(m_csvEditor->CanUndo());
    } else {
        event.Enable(false);
    }
}

void MainFrame::HandleUpdateRedoMenuItem(wxUpdateUIEvent& event) {
    if (ContainsFocus(m_csvSourcePanel)) {
        event.Enable(m_csvSourcePanel->CanRedo());
    } else if (ContainsFocus(m_csvEditor)) {
        event.Enable(m_csvEditor->CanRedo());
    } else {
        event.Enable(false);
    }
}

void MainFrame::HandleUpdateCopyMenuItem(wxUpdateUIEvent& event) {
    if (ContainsFocus(m_fileBrowserPanel)) {
        event.Enable(m_fileBrowserPanel->CanCopy());
    } else if (ContainsFocus(m_csvSourcePanel)) {
        event.Enable(m_csvSourcePanel->CanCopy());
    } else if (ContainsFocus(m_csvEditor)) {
        event.Enable(m_csvEditor->CanCopy());
    } else {
        event.Enable(false);
    }
}

void MainFrame::HandleUpdateCutMenuItem(wxUpdateUIEvent& event) {
    if (ContainsFocus(m_fileBrowserPanel)) {
        event.Enable(m_fileBrowserPanel->CanCut());
    } else if (ContainsFocus(m_csvSourcePanel)) {
        event.Enable(m_csvSourcePanel->CanCut());
    } else if (ContainsFocus(m_csvEditor)) {
        event.Enable(m_csvEditor->CanCut());
    } else {
        event.Enable(false);
    }
}

void MainFrame::HandleUpdatePasteMenuItem(wxUpdateUIEvent& event) {
    if (ContainsFocus(m_fileBrowserPanel)) {
        event.Enable(m_fileBrowserPanel->CanPaste());
    } else if (ContainsFocus(m_csvSourcePanel)) {
        event.Enable(m_csvSourcePanel->CanPaste());
    } else if (ContainsFocus(m_csvEditor)) {
        event.Enable(m_csvEditor->CanPaste());
    } else {
        event.Enable(false);
    }
}

void MainFrame::HandleUpdateSelectAllMenuItem(wxUpdateUIEvent& event) {
    if (ContainsFocus(m_csvSourcePanel)) {
        event.Enable(true);
    } else {
        event.Enable(ContainsFocus(m_csvEditor));
    }
}

std::optional<MainFrame::SearchTarget> MainFrame::GetFocusedSearchTarget() const {
    if (ContainsFocus(m_csvSourcePanel)) {
        return SearchTarget::CsvSource;
    }
    if (ContainsFocus(m_csvEditor)) {
        return SearchTarget::CsvGrid;
    }
    if (m_fileBrowserPanel && m_fileBrowserPanel->HasFindFocus()) {
        return SearchTarget::FileBrowser;
    }
    return std::nullopt;
}

void MainFrame::HandleFindMenuItemClick(wxCommandEvent&) {
    ShowFindDialog(false);
}

void MainFrame::HandleReplaceMenuItemClick(wxCommandEvent&) {
    ShowFindDialog(true);
}

void MainFrame::ShowFindDialog(bool replace) {
    std::optional<SearchTarget> target = GetFocusedSearchTarget();
    if (!target && m_findDialog != nullptr) {
        target = m_searchTarget;
    }
    if (!target) {
        target = SearchTarget::CsvGrid;
    }
    if (replace && *target == SearchTarget::FileBrowser) {
        return;
    }

    switch (*target) {
        case SearchTarget::FileBrowser:
            OpenFindDialog(SearchTarget::FileBrowser, false, m_browserFindData, _("Find in File Browser"));
            break;
        case SearchTarget::CsvSource: {
            const wxString selection = m_csvSourcePanel->GetSelectedText();
            if (!selection.IsEmpty() && selection.length() <= kMaximumSearchSeedLength &&
                selection.Find('\n') == wxNOT_FOUND && selection.Find('\r') == wxNOT_FOUND) {
                m_findData.SetFindString(selection);
            }
            OpenFindDialog(SearchTarget::CsvSource, replace, m_findData,
                           replace ? _("Replace in CSV Source") : _("Find in CSV Source"));
            break;
        }
        case SearchTarget::CsvGrid: {
            const wxString selection = m_csvEditor->GetSelectedText();
            if (!selection.IsEmpty() && selection.length() <= kMaximumSearchSeedLength &&
                selection.Find('\n') == wxNOT_FOUND && selection.Find('\r') == wxNOT_FOUND) {
                m_findData.SetFindString(selection);
            }
            OpenFindDialog(SearchTarget::CsvGrid, replace, m_findData,
                           replace ? _("Replace in Table") : _("Find in Table"));
            break;
        }
    }
}

void MainFrame::OpenFindDialog(SearchTarget target, bool replace, wxFindReplaceData& findData, const wxString& title) {
    if (m_findDialog != nullptr) {
        if (target == m_searchTarget && replace == m_findDialogIsReplace) {
            m_findDialog->Raise();
            m_findDialog->SetFocus();
            return;
        }
        m_findDialog->Destroy();
        m_findDialog = nullptr;
    }

    m_searchTarget = target;
    m_findDialogIsReplace = replace;
    m_findDialog = new wxFindReplaceDialog(this, &findData, title, replace ? wxFR_REPLACEDIALOG : 0);
    m_findDialog->Show();

    const int margin = FromDIP(kFindDialogMarginDip);
    const wxPoint clientTopRight = ClientToScreen(wxPoint(GetClientSize().GetWidth(), 0));
    m_findDialog->Move(clientTopRight.x - m_findDialog->GetSize().GetWidth() - margin, clientTopRight.y + margin);
}

void MainFrame::HandleFindDialogFind(wxFindDialogEvent& event) {
    if (event.GetDialog() != m_findDialog) {
        return;
    }

    const TextSearchOptions options = GetTextSearchOptions(event);
    const wxString text = event.GetFindString();
    switch (m_searchTarget) {
        case SearchTarget::CsvGrid:
            (void)m_csvEditor->FindText(text, options);
            break;
        case SearchTarget::CsvSource:
            (void)m_csvSourcePanel->FindText(text, options);
            break;
        case SearchTarget::FileBrowser:
            (void)m_fileBrowserPanel->FindName(text, options);
            break;
    }
}

void MainFrame::HandleFindDialogReplace(wxFindDialogEvent& event) {
    if (event.GetDialog() != m_findDialog) {
        return;
    }

    const TextSearchOptions options = GetTextSearchOptions(event);
    if (m_searchTarget == SearchTarget::CsvSource) {
        (void)m_csvSourcePanel->ReplaceText(event.GetFindString(), event.GetReplaceString(), options);
    } else if (m_searchTarget == SearchTarget::CsvGrid) {
        (void)m_csvEditor->ReplaceText(event.GetFindString(), event.GetReplaceString(), options);
    }
}

void MainFrame::HandleFindDialogReplaceAll(wxFindDialogEvent& event) {
    if (event.GetDialog() != m_findDialog) {
        return;
    }

    const TextSearchOptions options = GetTextSearchOptions(event);
    if (m_searchTarget == SearchTarget::CsvSource) {
        (void)m_csvSourcePanel->ReplaceAllText(event.GetFindString(), event.GetReplaceString(), options);
    } else if (m_searchTarget == SearchTarget::CsvGrid) {
        (void)m_csvEditor->ReplaceAllText(event.GetFindString(), event.GetReplaceString(), options);
    }
}

void MainFrame::HandleFindDialogClose(wxFindDialogEvent& event) {
    if (event.GetDialog() != m_findDialog) {
        return;
    }

    m_findDialog->Destroy();
    m_findDialog = nullptr;
    m_findDialogIsReplace = false;
    switch (m_searchTarget) {
        case SearchTarget::FileBrowser:
            m_fileBrowserPanel->FocusTree();
            break;
        case SearchTarget::CsvSource:
            m_csvSourcePanel->FocusEditor();
            break;
        case SearchTarget::CsvGrid:
            m_csvEditor->FocusGrid();
            break;
    }
}

void MainFrame::HandleUpdateFindMenuItem(wxUpdateUIEvent& event) {
    event.Enable(m_findDialog != nullptr || GetFocusedSearchTarget().has_value() || m_csvEditor != nullptr);
}

void MainFrame::HandleUpdateReplaceMenuItem(wxUpdateUIEvent& event) {
    const bool browserHasFocus = m_fileBrowserPanel && m_fileBrowserPanel->HasFindFocus();
    const bool browserDialogIsOpen = m_findDialog != nullptr && m_searchTarget == SearchTarget::FileBrowser;
    event.Enable(!browserHasFocus && !browserDialogIsOpen);
}

void MainFrame::HandleFirstRowAsHeaderMenuItemClick(wxCommandEvent& event) {
    m_csvEditor->SetFirstRowAsHeader(event.IsChecked());
}

void MainFrame::HandleInsertRowAboveMenuItemClick(wxCommandEvent&) {
    m_csvEditor->InsertRowBefore();
    m_csvEditor->FocusGrid();
}

void MainFrame::HandleInsertRowBelowMenuItemClick(wxCommandEvent&) {
    m_csvEditor->InsertRowAfter();
    m_csvEditor->FocusGrid();
}

void MainFrame::HandleDeleteRowsMenuItemClick(wxCommandEvent&) {
    m_csvEditor->DeleteSelectedRows();
    m_csvEditor->FocusGrid();
}

void MainFrame::HandleInsertColumnLeftMenuItemClick(wxCommandEvent&) {
    m_csvEditor->InsertColumnBefore();
    m_csvEditor->FocusGrid();
}

void MainFrame::HandleInsertColumnRightMenuItemClick(wxCommandEvent&) {
    m_csvEditor->InsertColumnAfter();
    m_csvEditor->FocusGrid();
}

void MainFrame::HandleDeleteColumnsMenuItemClick(wxCommandEvent&) {
    m_csvEditor->DeleteSelectedColumns();
    m_csvEditor->FocusGrid();
}

void MainFrame::HandleAutoSizeColumnsMenuItemClick(wxCommandEvent&) {
    m_csvEditor->AutoSizeColumns();
    m_csvEditor->FocusGrid();
}

void MainFrame::HandleUpdateFirstRowAsHeaderMenuItem(wxUpdateUIEvent& event) {
    event.Enable(m_csvEditor->GetRowCount() > 0);
    event.Check(m_csvEditor->IsFirstRowAsHeader());
}

void MainFrame::HandleUpdateDeleteRowsMenuItem(wxUpdateUIEvent& event) {
    event.Enable(m_csvEditor->CanDeleteRows());
}

void MainFrame::HandleUpdateDeleteColumnsMenuItem(wxUpdateUIEvent& event) {
    event.Enable(m_csvEditor->CanDeleteColumns());
}

void MainFrame::HandleToggleFileBrowserMenuItemClick(wxCommandEvent& event) {
    if (!event.IsChecked()) {
        HideFileBrowser();
    } else {
        ShowFileBrowser();
    }
}

void MainFrame::ShowFileBrowser() {
    m_viewMenu->Check(wxID_TOGGLE_FILE_BROWSER_MENU_ITEM, true);
    if (!m_mainSplitter->IsSplit()) {
        m_mainSplitter->SplitVertically(m_fileBrowserPanel, m_rightSplitter, m_fileBrowserWidth);
    }
}

void MainFrame::HideFileBrowser() {
    const bool browserHadFocus = ContainsFocus(m_fileBrowserPanel);
    if (m_findDialog && m_searchTarget == SearchTarget::FileBrowser) {
        m_findDialog->Destroy();
        m_findDialog = nullptr;
    }
    m_viewMenu->Check(wxID_TOGGLE_FILE_BROWSER_MENU_ITEM, false);
    if (m_mainSplitter->IsSplit()) {
        const int sashPosition = m_mainSplitter->GetSashPosition();
        if (sashPosition > 0) {
            m_fileBrowserWidth = sashPosition;
        }
        m_mainSplitter->Unsplit(m_fileBrowserPanel);
    }
    if (browserHadFocus) {
        m_csvEditor->FocusGrid();
    }
}

void MainFrame::HandleToggleCsvSourceMenuItemClick(wxCommandEvent& event) {
    if (event.IsChecked()) {
        ShowCsvSourcePanel(true);
    } else {
        HideCsvSourcePanel();
    }
}

void MainFrame::ShowCsvSourcePanel(bool focusSource) {
    if (m_sourcePanelNeedsRefresh && !m_sourceHasSyntaxError) {
        SyncSourcePanelFromEditor(ScintillaTextEditorPanel::LoadBehavior::ResetToTop);
        m_sourcePanelNeedsRefresh = false;
    }

    m_viewMenu->Check(wxID_TOGGLE_MARKDOWN_EDITOR_PANEL_MENU_ITEM, true);

    if (!m_rightSplitter->IsSplit()) {
        if (m_editorWidth <= 0) {
            const int available = m_rightSplitter->GetClientSize().GetWidth();
            m_editorWidth = available > FromDIP(400) ? (available * 3) / 5 : -FromDIP(320);
        }
        m_csvSourcePanel->Show();
        m_rightSplitter->SplitVertically(m_csvEditor, m_csvSourcePanel, m_editorWidth);
        m_rightSplitter->UpdateSize();
        Layout();
    }

    if (focusSource) {
        m_csvSourcePanel->FocusEditor();
    }
}

void MainFrame::HideCsvSourcePanel() {
    FlushSourceSync();
    const bool sourceHadFocus = ContainsFocus(m_csvSourcePanel);
    if (m_findDialog && m_searchTarget == SearchTarget::CsvSource) {
        m_findDialog->Destroy();
        m_findDialog = nullptr;
    }

    m_viewMenu->Check(wxID_TOGGLE_MARKDOWN_EDITOR_PANEL_MENU_ITEM, false);

    if (m_rightSplitter->IsSplit()) {
        const int sashPosition = m_rightSplitter->GetSashPosition();
        if (sashPosition > 0) {
            m_editorWidth = sashPosition;
        }
        m_rightSplitter->Unsplit(m_csvSourcePanel);
    }
    m_csvSourcePanel->Hide();

    if (sourceHadFocus) {
        m_csvEditor->FocusGrid();
    }
}

void MainFrame::HandleCsvSourceContextMenuOpening(wxMenu& menu) {
    if (menu.GetMenuItemCount() != 0) {
        menu.PrependSeparator();
    }
    wxMenuItem* closeItem = rottools::ui::PrependCloseMenuItem(menu);
    menu.Bind(wxEVT_MENU, &MainFrame::HandleCsvSourceCloseMenuClick, this, closeItem->GetId());
}

void MainFrame::HandleCsvSourceCloseMenuClick(wxCommandEvent&) {
    HideCsvSourcePanel();
}

void MainFrame::HandleWordWrapMenuItemClick(wxCommandEvent& event) {
    m_csvSourcePanel->SetWordWrap(event.IsChecked());
}

void MainFrame::HandleFontMenuItemClick(wxCommandEvent&) {
    const bool sourceHadFocus = ContainsFocus(m_csvSourcePanel);
    wxFontData fontData;
    fontData.EnableEffects(false);
    fontData.SetInitialFont(m_csvSourcePanel->GetEditorFont());

    wxFontDialog fontDialog(this, fontData);
    if (fontDialog.ShowModal() == wxID_OK) {
        const wxFont chosenFont = fontDialog.GetFontData().GetChosenFont();
        if (chosenFont.IsOk()) {
            m_csvSourcePanel->SetEditorFont(chosenFont);
            m_csvEditor->SetTableFont(chosenFont);
            rottools::SaveEditorFont(chosenFont);
        }
    }

    if (sourceHadFocus) {
        m_csvSourcePanel->FocusEditor();
    } else {
        m_csvEditor->FocusGrid();
    }
}

#ifdef __WXOSX__
void MainFrame::HandleMenuHighlight(wxMenuEvent& event) {
    if (event.GetMenuId() == wxID_NONE) {
        MainFrameWx::DoGiveHelp(wxString{}, false);
        return;
    }
    event.Skip();
}
#endif

void MainFrame::PopulateFileBrowserKeyboardLayoutMenu() {
#ifdef __WXOSX__
    auto* layoutMenu = new wxMenu;
    m_macFileBrowserKeys = layoutMenu->AppendRadioItem(wxID_ANY, _("macOS"));
    m_windowsStyleFileBrowserKeys = layoutMenu->AppendRadioItem(wxID_ANY, _("Windows-style"));
    m_settingsMenu->AppendSubMenu(layoutMenu, _("File Browser Keyboard Layout"));
    Bind(wxEVT_MENU, &MainFrame::HandleFileBrowserKeyboardLayout, this, m_macFileBrowserKeys->GetId());
    Bind(wxEVT_MENU, &MainFrame::HandleFileBrowserKeyboardLayout, this, m_windowsStyleFileBrowserKeys->GetId());
    SetFileBrowserKeyboardLayout(rottools::LoadMacOsStyleFileBrowserKeys());
#endif
}

void MainFrame::SetFileBrowserKeyboardLayout(bool macOsStyle) {
    const auto fileBrowserLayout =
        macOsStyle ? FileBrowserKeyboardLayout::MacOsStyle : FileBrowserKeyboardLayout::LinuxStyle;
    m_fileBrowserPanel->SetKeyboardLayout(fileBrowserLayout);
    (macOsStyle ? m_macFileBrowserKeys : m_windowsStyleFileBrowserKeys)->Check();
}

void MainFrame::HandleFileBrowserKeyboardLayout(wxCommandEvent& event) {
    const bool macOsStyle = event.GetId() == m_macFileBrowserKeys->GetId();
    rottools::SaveMacOsStyleFileBrowserKeys(macOsStyle);
    for (auto* window : wxTopLevelWindows) {
        if (auto* frame = dynamic_cast<MainFrame*>(window);
            frame && frame->m_macFileBrowserKeys && !frame->IsBeingDeleted()) {
            frame->SetFileBrowserKeyboardLayout(macOsStyle);
        }
    }
}

void MainFrame::PopulateDefaultFileBrowserDirectoryMenu() {
    auto* dirMenu = new wxMenu;
    auto* chooseItem = dirMenu->Append(wxID_ANY, _("Choose Directory..."));
    auto* resetItem = dirMenu->Append(wxID_ANY, _("Reset to Home Directory"));
    m_settingsMenu->AppendSubMenu(dirMenu, _("Default File Browser Directory"));
    Bind(wxEVT_MENU, &MainFrame::HandleChooseDefaultFileBrowserDirectory, this, chooseItem->GetId());
    Bind(wxEVT_MENU, &MainFrame::HandleResetDefaultFileBrowserDirectory, this, resetItem->GetId());
}

void MainFrame::HandleChooseDefaultFileBrowserDirectory(wxCommandEvent&) {
    wxDirDialog dialog(this, _("Choose Default File Browser Directory"),
                       rottools::ResolveDefaultFileBrowserDirectory().GetFullPath(),
                       wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
    if (dialog.ShowModal() == wxID_OK) {
        rottools::SaveDefaultFileBrowserDirectory(wxFileName::DirName(dialog.GetPath()));
    }
}

void MainFrame::HandleResetDefaultFileBrowserDirectory(wxCommandEvent&) {
    rottools::SaveDefaultFileBrowserDirectory(wxFileName{});
}

void MainFrame::HandleBookmarksMenuOpen(wxMenuEvent& event) {
    if (event.GetMenu() == m_bookmarksMenu && m_bookmarkStore) {
        m_bookmarkStore->Refresh();
    }
    event.Skip();
}

void MainFrame::HandleAddOrRemoveDirectoryBookmark(wxCommandEvent&) {
    if (m_bookmarkStore) {
        m_bookmarkStore->AddOrRemoveBookmark(BookmarkStore::Kind::Directory, m_fileBrowserPanel->GetCurrentDirectory());
    }
}

void MainFrame::HandleAddOrRemoveDocumentBookmark(wxCommandEvent&) {
    if (m_bookmarkStore) {
        m_bookmarkStore->AddOrRemoveBookmark(BookmarkStore::Kind::Document, m_csvEditor->GetCurrentFile());
    }
}

void MainFrame::HandleOpenBookmark(wxCommandEvent& event) {
    const std::size_t index = static_cast<std::size_t>(event.GetId() - m_bookmarkMenuBaseId);
    if (index >= m_visibleBookmarks.size()) {
        return;
    }

    const BookmarkStore::Bookmark bookmark = m_visibleBookmarks[index];
    const bool exists =
        bookmark.kind == BookmarkStore::Kind::Directory ? bookmark.path.DirExists() : bookmark.path.FileExists();
    if (!exists) {
        const wxString target = bookmark.kind == BookmarkStore::Kind::Directory ? _("directory") : _("document");
        wxMessageDialog dialog(
            this, wxString::Format(_("This bookmarked %s no longer exists.\n\nRemove the bookmark?"), target.c_str()),
            _("Missing Bookmark"), wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_WARNING);
        dialog.SetOKCancelLabels(_("Remove Bookmark"), wxGetStockLabel(wxID_CANCEL));
        if (dialog.ShowModal() == wxID_OK && m_bookmarkStore) {
            m_bookmarkStore->RemoveBookmark(bookmark);
        }
        return;
    }

    if (bookmark.kind == BookmarkStore::Kind::Directory) {
        HandleOpenBookmarkedDirectory(bookmark.path);
    } else {
        HandleOpenBookmarkedDocument(bookmark.path);
    }
}

void MainFrame::HandleBookmarksChanged(const std::vector<BookmarkStore::Bookmark>& bookmarks) {
    RebuildBookmarksMenu(bookmarks);
    UpdateBookmarkCommands();
}

void MainFrame::RebuildBookmarksMenu(const std::vector<BookmarkStore::Bookmark>& bookmarks) {
    for (wxMenuItem* item : m_dynamicBookmarkMenuItems) {
        m_bookmarksMenu->Destroy(item);
    }
    m_dynamicBookmarkMenuItems.clear();
    m_visibleBookmarks.clear();

    if (bookmarks.empty()) {
        return;
    }

    m_dynamicBookmarkMenuItems.push_back(m_bookmarksMenu->AppendSeparator());
    const auto appendKind = [&](BookmarkStore::Kind kind) {
        for (const BookmarkStore::Bookmark& bookmark : bookmarks) {
            if (bookmark.kind != kind) {
                continue;
            }

            const int id = m_bookmarkMenuBaseId + static_cast<int>(m_visibleBookmarks.size());
            wxMenuItem* item =
                m_bookmarksMenu->Append(id, m_bookmarkStore->MakeBookmarkLabel(bookmark), bookmark.path.GetFullPath());
            const wxArtID artId = kind == BookmarkStore::Kind::Directory ? wxART_FOLDER : wxART_NORMAL_FILE;
            item->SetBitmap(wxArtProvider::GetBitmap(artId, wxART_MENU));
            m_dynamicBookmarkMenuItems.push_back(item);
            m_visibleBookmarks.push_back(bookmark);
        }
    };

    const bool hasDirectories = std::ranges::any_of(bookmarks, [](const BookmarkStore::Bookmark& bookmark) {
        return bookmark.kind == BookmarkStore::Kind::Directory;
    });
    const bool hasDocuments = std::ranges::any_of(bookmarks, [](const BookmarkStore::Bookmark& bookmark) {
        return bookmark.kind == BookmarkStore::Kind::Document;
    });

    appendKind(BookmarkStore::Kind::Directory);
    if (hasDirectories && hasDocuments) {
        m_dynamicBookmarkMenuItems.push_back(m_bookmarksMenu->AppendSeparator());
    }
    appendKind(BookmarkStore::Kind::Document);
}

void MainFrame::UpdateBookmarkCommands() {
    if (!m_bookmarkStore) {
        return;
    }

    const auto updateCommand = [&](wxMenuItem* command, BookmarkStore::Kind kind, const wxFileName& currentPath) {
        const bool validPath = currentPath.IsOk();
        const bool bookmarked = validPath && m_bookmarkStore->Contains(kind, currentPath);
        const bool targetExists =
            validPath && (kind == BookmarkStore::Kind::Directory ? currentPath.DirExists() : currentPath.FileExists());
        command->Enable(bookmarked || (targetExists && !m_bookmarkStore->IsFull()));

        if (kind == BookmarkStore::Kind::Directory) {
            command->SetItemLabel(bookmarked ? _("Remove Current Directory Bookmark\tCtrl+Shift+D")
                                             : _("Bookmark Current Directory\tCtrl+Shift+D"));
            command->SetBitmap(wxArtProvider::GetBitmap(bookmarked ? wxART_MINUS : wxART_PLUS, wxART_MENU));
        } else {
            command->SetItemLabel(bookmarked ? _("Remove Current Document Bookmark\tCtrl+D")
                                             : _("Bookmark Current Document\tCtrl+D"));
        }
    };

    updateCommand(m_bookmarkCurrentDirectoryMenuItem, BookmarkStore::Kind::Directory,
                  m_fileBrowserPanel->GetCurrentDirectory());
    updateCommand(m_bookmarkCurrentDocumentMenuItem, BookmarkStore::Kind::Document, m_csvEditor->GetCurrentFile());
}

void MainFrame::HandleOpenBookmarkedDirectory(const wxFileName& directory) {
    ShowFileBrowser();
    if (!m_fileBrowserPanel->IsShowingDir(directory)) {
        m_fileBrowserPanel->ListDir(directory);
    }
}

void MainFrame::HandleOpenBookmarkedDocument(const wxFileName& document) {
    if (IsSameFilePath(m_csvEditor->GetCurrentFile(), document)) {
        m_csvEditor->FocusGrid();
        return;
    }
    HandleOpenFile(document);
}

void MainFrame::HandleSourcePanelTextChanged(wxStyledTextEvent& event) {
    event.Skip();
    if (m_syncingSourcePanel) {
        return;
    }

    m_sourcePendingSync = true;
    m_sourceSyncTimer.StartOnce(kSourceSyncDelayMs);
    UpdateDocumentTitle();
}

void MainFrame::HandleSourceSyncTimer(wxTimerEvent&) {
    ApplySourceToGrid();
}

void MainFrame::FlushSourceSync() {
    if (m_sourceSyncTimer.IsRunning()) {
        m_sourceSyncTimer.Stop();
    }
    if (m_sourcePendingSync) {
        ApplySourceToGrid();
    }
}

void MainFrame::ApplySourceToGrid() {
    m_sourcePendingSync = false;
    const wxString sourceText = m_csvSourcePanel->GetText();
    std::size_t errorRecord = 0;

    m_syncingFromSource = true;
    const bool ok = m_csvEditor->ReplaceCsvFromSource(sourceText, &errorRecord);
    m_syncingFromSource = false;

    if (ok) {
        const bool clearedError = m_sourceHasSyntaxError;
        m_sourceHasSyntaxError = false;
        m_sourceSyntaxErrorRecord = 0;
        m_csvSourcePanel->MarkSaved();
        if (clearedError) {
            const wxFileName& currentFile = m_csvEditor->GetCurrentFile();
            statusBar->SetStatusText(currentFile.IsOk() ? currentFile.GetFullPath() : wxString{});
        }
    } else {
        m_sourceHasSyntaxError = true;
        m_sourceSyntaxErrorRecord = errorRecord;
        statusBar->SetStatusText(
            wxString::Format(_("CSV syntax error at record %zu (edit source to fix)"), errorRecord));
    }
    UpdateDocumentTitle();
}

void MainFrame::SyncSourcePanelFromEditor(ScintillaTextEditorPanel::LoadBehavior loadBehavior) {
    m_syncingSourcePanel = true;
    m_sourceSyncTimer.Stop();
    m_sourcePendingSync = false;
    m_csvSourcePanel->LoadText(m_csvEditor->GetCsvText(), loadBehavior);
    m_syncingSourcePanel = false;
}

void MainFrame::HandleCsvDocumentChanged(const CsvEditor::DocumentChange& change) {
    m_sourceHasSyntaxError = false;
    m_sourceSyntaxErrorRecord = 0;

    if (!m_syncingFromSource) {
        if (m_csvSourcePanel->IsShown()) {
            const auto behavior = change.reason == CsvEditor::ChangeReason::NewDocument ||
                                          change.reason == CsvEditor::ChangeReason::Opened
                                      ? ScintillaTextEditorPanel::LoadBehavior::ResetToTop
                                      : ScintillaTextEditorPanel::LoadBehavior::KeepPosition;
            SyncSourcePanelFromEditor(behavior);
            m_sourcePanelNeedsRefresh = false;
        } else {
            m_sourcePanelNeedsRefresh = true;
        }
    }

    if (change.reason == CsvEditor::ChangeReason::NewDocument) {
        statusBar->SetStatusText(wxString{});
    } else if (change.reason == CsvEditor::ChangeReason::Opened) {
        statusBar->SetStatusText(change.filePath.GetFullPath());
    }

    if ((change.reason == CsvEditor::ChangeReason::Opened || change.diskEntryChanged) && change.filePath.IsOk()) {
        m_fileBrowserPanel->ShowFile(change.filePath);
    }

    UpdateBookmarkCommands();
    UpdateDocumentTitle();
}

void MainFrame::HandleCsvStatusChanged(CsvEditor::Status status, const wxFileName& filePath) {
    switch (status) {
        case CsvEditor::Status::Loading:
            statusBar->SetStatusText(filePath.GetFullPath());
            break;
        case CsvEditor::Status::Reloading:
            statusBar->SetStatusText(_("Reloaded ") + filePath.GetFullPath());
            break;
        case CsvEditor::Status::Saved:
            statusBar->SetStatusText(_("Saved ") + filePath.GetFullPath());
            break;
        case CsvEditor::Status::FileRemoved:
            statusBar->SetStatusText(_("File was removed on disk; your editor copy was kept."));
            break;
        case CsvEditor::Status::FileChangedWithUnsavedEdits:
            statusBar->SetStatusText(_("File changed on disk; your unsaved edits were kept."));
            break;
    }
}

CsvEditor::SavePromptDecision MainFrame::HandleConfirmSaveBeforeDiscard(const CsvEditor::SavePrompt& prompt) {
    const bool missing = prompt.reason == CsvEditor::SavePromptReason::FileRemoved;
    const wxString name = prompt.filePath.IsOk() ? prompt.filePath.GetFullName() : _("Untitled");
    const wxString message =
        missing
            ? wxString::Format(_("\"%s\" was removed on disk. Save your editor copy before continuing?"), name.c_str())
            : wxString::Format(_("Save changes to \"%s\" before continuing?"), name.c_str());

    wxMessageDialog dialog(this, message, kApplicationTitle, wxYES_NO | wxCANCEL | wxICON_QUESTION);
    dialog.SetYesNoCancelLabels(wxGetStockLabel(wxID_SAVE), _("Don't Save"), wxGetStockLabel(wxID_CANCEL));
    switch (dialog.ShowModal()) {
        case wxID_YES:
            return CsvEditor::SavePromptDecision::Save;
        case wxID_NO:
            return CsvEditor::SavePromptDecision::Discard;
        default:
            return CsvEditor::SavePromptDecision::Cancel;
    }
}

CsvEditor::OverwritePromptDecision MainFrame::HandleConfirmOverwriteExternalChanges(
    const CsvEditor::OverwritePrompt& prompt) {
    const bool missing = prompt.reason == CsvEditor::OverwritePromptReason::FileRemoved;
    const wxString message =
        missing ? _("The file was removed on disk. Recreate it with your editor contents?")
                : _("The file changed on disk. Overwrite those external changes with your editor contents?");
    wxMessageDialog dialog(this, message + "\n\n" + prompt.filePath.GetFullPath(), _("File Changed on Disk"),
                           wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_WARNING);
    dialog.SetOKCancelLabels(missing ? _("Recreate") : _("Overwrite"), wxGetStockLabel(wxID_CANCEL));
    return dialog.ShowModal() == wxID_OK ? CsvEditor::OverwritePromptDecision::Proceed
                                         : CsvEditor::OverwritePromptDecision::Cancel;
}

void MainFrame::HandleCsvError(const CsvEditor::ErrorInfo& error) {
    const wxString path = error.filePath.GetFullPath();
    switch (error.code) {
        case CsvEditor::ErrorCode::FileDoesNotExist:
            wxMessageBox(_("File does not exist: ") + path, _("Open File"), wxOK | wxICON_ERROR, this);
            break;
        case CsvEditor::ErrorCode::FileNotReadable:
            wxMessageBox(_("No permission to read file: ") + path, _("Open File"), wxOK | wxICON_ERROR, this);
            break;
        case CsvEditor::ErrorCode::FileReadFailed:
            wxMessageBox(_("Could not read the file as UTF-8 text: ") + path, _("Open File"), wxOK | wxICON_ERROR,
                         this);
            break;
        case CsvEditor::ErrorCode::FileNotWritable:
            wxMessageBox(_("No permission to write file: ") + path, _("Save File"), wxOK | wxICON_ERROR, this);
            break;
        case CsvEditor::ErrorCode::FileWriteFailed:
            wxMessageBox(_("Could not save file: ") + path, _("Save File"), wxOK | wxICON_ERROR, this);
            break;
        case CsvEditor::ErrorCode::ExternalChangeCheckFailed:
            wxMessageBox(_("Could not read the current file to check for external changes. The file was not saved."),
                         _("Save File"), wxOK | wxICON_ERROR, this);
            break;
        case CsvEditor::ErrorCode::InvalidCsvSyntax: {
            wxString rawText;
            if (ReadTextFileUtf8(error.filePath, rawText, std::numeric_limits<std::size_t>::max()) ==
                TextFileReadResult::Ok) {
                m_csvEditor->ClearTable(error.filePath, rawText);
                m_sourceHasSyntaxError = true;
                m_sourceSyntaxErrorRecord = error.csvRecordNumber;
                m_sourcePanelNeedsRefresh = false;

                m_syncingSourcePanel = true;
                m_csvSourcePanel->LoadText(rawText, ScintillaTextEditorPanel::LoadBehavior::ResetToTop);
                m_syncingSourcePanel = false;

                ShowCsvSourcePanel(true);
                m_fileBrowserPanel->ShowFile(error.filePath);
                UpdateBookmarkCommands();
                UpdateDocumentTitle();
                statusBar->SetStatusText(wxString::Format(
                    _("CSV syntax error at record %zu - edit in CSV Source to fix"), error.csvRecordNumber));

                wxMessageBox(
                    wxString::Format(
                        _("CSV parsing failed at record %zu.\n\nOpening the raw file in CSV Source so you can inspect "
                          "or fix it."),
                        error.csvRecordNumber),
                    _("Invalid CSV Syntax"), wxOK | wxICON_WARNING, this);
            } else {
                wxMessageBox(wxString::Format(_("CSV parsing failed at record %zu."), error.csvRecordNumber),
                             _("Invalid CSV Syntax"), wxOK | wxICON_ERROR, this);
            }
            break;
        }
    }
}

void MainFrame::HandleDocumentWatchRequested(const wxFileName& filePath) {
    m_documentWatcher.reset();
    if (filePath.IsOk()) {
        m_documentWatcher =
            std::make_unique<FsWatcher>(filePath, std::bind_front(&MainFrame::HandleDocumentWatcherChange, this));
    }
}

std::optional<wxFileName> MainFrame::HandleSelectOpenFile() {
    wxString defaultDirectory;
    if (m_csvEditor->GetCurrentFile().IsOk()) {
        defaultDirectory = m_csvEditor->GetCurrentFile().GetPath();
    } else if (m_fileBrowserPanel->GetCurrentDirectory().IsOk()) {
        defaultDirectory = m_fileBrowserPanel->GetCurrentDirectory().GetFullPath();
    }

    wxFileDialog openFileDialog(this, _("Open CSV File"), defaultDirectory, wxEmptyString, kCsvFileWildcard,
                                wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (openFileDialog.ShowModal() != wxID_OK) {
        return std::nullopt;
    }
    return wxFileName(openFileDialog.GetPath());
}

std::optional<wxFileName> MainFrame::HandleSelectSaveFile(const wxFileName& currentFile) {
    wxString defaultDirectory;
    wxString defaultFileName;
    if (currentFile.IsOk()) {
        defaultDirectory = currentFile.GetPath();
        defaultFileName = currentFile.GetFullName();
    } else {
        defaultDirectory = m_fileBrowserPanel->GetCurrentDirectory().GetFullPath();
        defaultFileName = _("Untitled.csv");
    }

    wxFileDialog saveFileDialog(this, _("Save CSV File"), defaultDirectory, defaultFileName, kCsvFileWildcard,
                                wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (saveFileDialog.ShowModal() != wxID_OK) {
        return std::nullopt;
    }
    return wxFileName(saveFileDialog.GetPath());
}

void MainFrame::HandleFirstRowAsHeaderChanged(bool enabled) {
    if (m_tableMenu != nullptr) {
        m_tableMenu->Check(kFirstRowAsHeaderMenuId, enabled);
    }
}

bool MainFrame::HasAnyUnsavedChanges() const {
    return m_csvEditor->HasUnsavedChanges() || m_sourcePendingSync ||
           (m_sourceHasSyntaxError && m_csvSourcePanel->HasUnsavedChanges());
}

bool MainFrame::ConfirmSaveAllBeforeDiscard() {
    FlushSourceSync();
    if (m_sourceHasSyntaxError) {
        const wxFileName& currentFile = m_csvEditor->GetCurrentFile();
        const bool fileMissing = currentFile.IsOk() && !currentFile.FileExists();
        if (!m_csvSourcePanel->HasUnsavedChanges() && !m_csvEditor->HasUnsavedChanges() && !fileMissing) {
            return true;
        }
        const wxString name = currentFile.IsOk() ? currentFile.GetFullName() : _("Untitled");
        const wxString message =
            fileMissing
                ? wxString::Format(_("\"%s\" was removed on disk and its CSV source has a syntax error at record "
                                     "%zu.\n\nSave the raw source text before continuing?"),
                                   name.c_str(), m_sourceSyntaxErrorRecord)
                : wxString::Format(_("The CSV source in \"%s\" has a syntax error at record %zu.\n\nSave the raw "
                                     "source text before continuing?"),
                                   name.c_str(), m_sourceSyntaxErrorRecord);
        wxMessageDialog dialog(this, message, kApplicationTitle, wxYES_NO | wxCANCEL | wxICON_WARNING);
        dialog.SetYesNoCancelLabels(_("Save Raw Text"), _("Don't Save"), wxGetStockLabel(wxID_CANCEL));
        switch (dialog.ShowModal()) {
            case wxID_YES:
                return SaveRawSourceDocument(!currentFile.IsOk(), fileMissing);
            case wxID_NO:
                return true;
            default:
                return false;
        }
    }
    return m_csvEditor->ConfirmSaveBeforeDiscard();
}

bool MainFrame::SaveDocument() {
    FlushSourceSync();
    if (m_sourceHasSyntaxError) {
        return SaveRawSourceDocument(!m_csvEditor->GetCurrentFile().IsOk());
    }
    return m_csvEditor->Save();
}

bool MainFrame::SaveDocumentAs() {
    FlushSourceSync();
    if (m_sourceHasSyntaxError) {
        return SaveRawSourceDocument(true);
    }
    return m_csvEditor->SaveAs();
}

bool MainFrame::SaveRawSourceDocument(bool choosePath, bool missingFileRecreationConfirmed) {
    wxMessageDialog confirm(
        this,
        wxString::Format(
            _("The CSV source currently has a syntax error at record %zu.\n\nSave the raw text from CSV Source "
              "anyway?"),
            m_sourceSyntaxErrorRecord),
        _("Invalid CSV Syntax"), wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_WARNING);
    confirm.SetOKCancelLabels(_("Save Raw Text"), wxGetStockLabel(wxID_CANCEL));
    if (confirm.ShowModal() != wxID_OK) {
        return false;
    }

    wxFileName targetPath = m_csvEditor->GetCurrentFile();
    const bool selectedNewTarget = choosePath || !targetPath.IsOk();
    if (selectedNewTarget) {
        const std::optional<wxFileName> chosen = HandleSelectSaveFile(targetPath);
        if (!chosen || !chosen->IsOk()) {
            return false;
        }
        targetPath = *chosen;
    }
    targetPath.MakeAbsolute();

    if (targetPath.FileExists() && !targetPath.IsFileWritable()) {
        wxMessageBox(_("No permission to write file: ") + targetPath.GetFullPath(), _("Save File"), wxOK | wxICON_ERROR,
                     this);
        return false;
    }
    if (!selectedNewTarget &&
        !m_csvEditor->ConfirmOverwriteExternalChanges(targetPath, missingFileRecreationConfirmed)) {
        return false;
    }

    const wxString rawText = m_csvSourcePanel->GetText();
    if (!WriteFileUtf8(targetPath, rawText)) {
        wxMessageBox(_("Could not save file: ") + targetPath.GetFullPath(), _("Save File"), wxOK | wxICON_ERROR, this);
        return false;
    }

    const bool pathChanged = !IsSameFilePath(m_csvEditor->GetCurrentFile(), targetPath);
    m_csvEditor->SetDocumentBaseline(targetPath, rawText);
    m_csvEditor->MarkSaved();
    m_csvSourcePanel->MarkSaved();
    UpdateBookmarkCommands();
    UpdateDocumentTitle();
    statusBar->SetStatusText(_("Saved ") + targetPath.GetFullPath());
    if (pathChanged) {
        m_fileBrowserPanel->ShowFile(targetPath);
    }
    return true;
}

void MainFrame::UpdateDocumentTitle() {
    const wxFileName& currentFile = m_csvEditor->GetCurrentFile();
    const wxString name = currentFile.IsOk() ? currentFile.GetFullName() : _("Untitled");
    const wxString dirtyPrefix = HasAnyUnsavedChanges() ? "*" : "";
    SetTitle(dirtyPrefix + name + " - " + kApplicationTitle);
}

void MainFrame::HandleFileBrowserHomeRequested() {
    m_fileBrowserPanel->ListDir(rottools::ResolveDefaultFileBrowserDirectory());
}

void MainFrame::HandleFileBrowserCloseRequested() {
    HideFileBrowser();
}

void MainFrame::HandleDirectoryChanged(const wxFileName& directory) {
    const wxFileName path = wxFileName::DirName(directory.GetFullPath());
    if (!IsSameFilePath(path, m_watchedDirectory)) {
        m_browserWatcher.reset();
        m_watchedDirectory = path;
        if (path.DirExists()) {
            m_browserWatcher =
                std::make_unique<FsWatcher>(path, std::bind_front(&MainFrame::HandleBrowserWatcherChange, this));
        }
    }
    UpdateBookmarkCommands();
}

void MainFrame::HandleBrowserWatcherChange() {
    m_fileBrowserPanel->ReloadCurrentDir();
}

void MainFrame::HandleDocumentWatcherChange() {
    if (!m_sourceHasSyntaxError) {
        m_csvEditor->HandleDocumentWatcherChange();
        return;
    }

    const wxFileName& currentFile = m_csvEditor->GetCurrentFile();
    if (!currentFile.IsOk()) {
        return;
    }
    if (!currentFile.FileExists()) {
        statusBar->SetStatusText(_("File was removed on disk; your editor copy was kept."));
        return;
    }
    if (m_csvSourcePanel->HasUnsavedChanges()) {
        statusBar->SetStatusText(_("File changed on disk; your unsaved edits were kept."));
        return;
    }

    wxString onDisk;
    if (ReadTextFileUtf8(currentFile, onDisk, std::numeric_limits<std::size_t>::max()) != TextFileReadResult::Ok) {
        return;
    }
    std::size_t errorRecord = 0;
    if (m_csvEditor->LoadCsvText(onDisk, CsvEditor::LoadBehavior::ResetToTop, &errorRecord)) {
        m_sourceHasSyntaxError = false;
        m_sourceSyntaxErrorRecord = 0;
        m_csvEditor->SetDocumentBaseline(currentFile, onDisk);
        SyncSourcePanelFromEditor(ScintillaTextEditorPanel::LoadBehavior::KeepPosition);
        UpdateDocumentTitle();
        statusBar->SetStatusText(_("Reloaded ") + currentFile.GetFullPath());
    } else {
        m_sourceSyntaxErrorRecord = errorRecord;
        m_csvEditor->SetDocumentBaseline(currentFile, onDisk);
        m_syncingSourcePanel = true;
        m_csvSourcePanel->LoadText(onDisk, ScintillaTextEditorPanel::LoadBehavior::KeepPosition);
        m_syncingSourcePanel = false;
        UpdateDocumentTitle();
        statusBar->SetStatusText(_("Reloaded ") + currentFile.GetFullPath());
    }
}

std::optional<wxString> MainFrame::HandleSelectBrowserFileName(const std::optional<wxString>& previousName) {
    wxTextEntryDialog dialog(this, _("Name for the new file:"), _("New File"),
                             previousName.value_or(_("Untitled.csv")));
    if (dialog.ShowModal() != wxID_OK) {
        return std::nullopt;
    }
    return dialog.GetValue();
}

void MainFrame::HandleBrowserCreateFileError(const FileBrowserTreePanel::CreateFileError& error) {
    const wxString detail = wxString::FromUTF8(error.error.message().c_str());
    const wxString message =
        wxString::Format(_("Could not create file \"%s\": %s"), error.name.c_str(), detail.c_str());
    wxMessageBox(message, _("New File"), wxOK | wxICON_ERROR, this);
}

std::optional<wxString> MainFrame::HandleSelectBrowserFolderName(const std::optional<wxString>& previousName) {
    wxTextEntryDialog dialog(this, _("Name for the new folder:"), _("New Folder"),
                             previousName.value_or(_("New Folder")));
    if (dialog.ShowModal() != wxID_OK) {
        return std::nullopt;
    }
    return dialog.GetValue();
}

void MainFrame::HandleBrowserCreateFolderError(const FileBrowserTreePanel::CreateFolderError& error) {
    const wxString detail = wxString::FromUTF8(error.error.message().c_str());
    const wxString message =
        wxString::Format(_("Could not create folder \"%s\": %s"), error.name.c_str(), detail.c_str());
    wxMessageBox(message, _("New Folder"), wxOK | wxICON_ERROR, this);
}

bool MainFrame::HandleConfirmBrowserMoveToTrash(const std::vector<FileBrowserTreePanel::DeletePrompt>& paths) {
    const wxString trashName = FileBrowserTreePanel::GetTrashName();
    wxString message;
    if (paths.size() == 1) {
        const auto& path = paths.front();
        const wxString name = path.isDirectory ? GetLastDirectoryName(path.path) : path.path.GetFullName();
        message = wxString::Format(_("Move \"%s\" to %s?"), name.c_str(), trashName.c_str());
    } else {
        message = wxString::Format(_("Move %zu selected items to %s?"), paths.size(), trashName.c_str());
    }
    const wxString action = wxString::Format(_("Move to %s"), trashName.c_str());
    return ConfirmBrowserDelete(paths, std::move(message), action);
}

bool MainFrame::HandleConfirmBrowserPermanentlyDelete(const std::vector<FileBrowserTreePanel::DeletePrompt>& paths) {
    wxString message;
    if (paths.size() == 1) {
        const auto& path = paths.front();
        const wxString name = path.isDirectory ? GetLastDirectoryName(path.path) : path.path.GetFullName();
        message = path.isDirectory
                      ? wxString::Format(_("Permanently delete the folder \"%s\" and all its contents?"), name.c_str())
                      : wxString::Format(_("Permanently delete the file \"%s\"?"), name.c_str());
        message += _("\n\nThis action cannot be undone.");
    } else {
        message = wxString::Format(_("Permanently delete %zu selected items and all folder contents?"
                                     "\n\nThis action cannot be undone."),
                                   paths.size());
    }
    const wxString action = _("Delete Permanently");
    return ConfirmBrowserDelete(paths, std::move(message), action);
}

bool MainFrame::ConfirmBrowserDelete(const std::vector<FileBrowserTreePanel::DeletePrompt>& paths, wxString message,
                                     const wxString& action) {
    message +=
        _("\n\nThis operation runs synchronously and may take some time. The application will be "
          "unresponsive until it finishes.");
    const bool affectsCurrentDocument =
        std::ranges::any_of(paths, [this](const auto& path) { return IsCurrentDocumentAffectedByDelete(path); });
    if (affectsCurrentDocument && HasAnyUnsavedChanges()) {
        message += _("\n\nUnsaved changes in the open document will be lost.");
    }
    wxMessageDialog dialog(this, message, action, wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_WARNING);
    dialog.SetOKCancelLabels(action, wxGetStockLabel(wxID_CANCEL));
    return dialog.ShowModal() == wxID_OK;
}

bool MainFrame::IsCurrentDocumentAffectedByDelete(const FileBrowserTreePanel::DeletePrompt& deleted) const {
    const wxFileName& currentFile = m_csvEditor->GetCurrentFile();
    return IsSameFilePath(currentFile, deleted.path) ||
           (deleted.isDirectory && IsFileWithinDirectory(currentFile, deleted.path));
}

void MainFrame::HandleBrowserPathDeleted(const FileBrowserTreePanel::DeletePrompt& deleted) {
    if (IsCurrentDocumentAffectedByDelete(deleted)) {
        m_sourceHasSyntaxError = false;
        m_sourceSyntaxErrorRecord = 0;
        m_csvEditor->DiscardDocument();
    }
}

void MainFrame::HandleBrowserDeleteError(const std::vector<FileBrowserTreePanel::DeleteError>& errors,
                                         FileBrowserTreePanel::DeleteMode mode) {
    const bool trash = mode == FileBrowserTreePanel::DeleteMode::Trash;
    const wxString trashName = FileBrowserTreePanel::GetTrashName();
    wxString message;
    if (errors.size() == 1) {
        const auto& error = errors.front();
        const wxString name = error.isDirectory ? GetLastDirectoryName(error.path) : error.path.GetFullName();
        const wxString detail = wxString::FromUTF8(error.error.message().c_str());
        message = trash ? wxString::Format(_("Could not move \"%s\" to %s: %s"), name.c_str(), trashName.c_str(),
                                           detail.c_str())
                        : wxString::Format(_("Could not completely delete \"%s\": %s"), name.c_str(), detail.c_str());
    } else {
        message = trash ? wxString::Format(_("Could not move %zu items to %s:"), errors.size(), trashName.c_str())
                        : wxString::Format(_("Could not completely delete %zu items:"), errors.size());
        for (const auto& error : errors) {
            const wxString name = error.isDirectory ? GetLastDirectoryName(error.path) : error.path.GetFullName();
            const wxString detail = wxString::FromUTF8(error.error.message().c_str());
            message += wxString::Format("\n%s: %s", name.c_str(), detail.c_str());
        }
    }
    const wxString title = trash ? wxString::Format(_("Move to %s"), trashName.c_str()) : _("Delete Permanently");
    wxMessageBox(message, title, wxOK | wxICON_ERROR, this);
}

void MainFrame::HandleFileTreeBrowserMoveError(const std::vector<FileBrowserTreePanel::MoveError>& errors) {
    wxString message = _("Could not move the following items:") + "\n\n";
    for (const auto& error : errors) {
        const wxString detail = wxString::FromUTF8(error.error.message().c_str());
        message += wxString::Format("%s: %s\n", error.path.GetFullPath().c_str(), detail.c_str());
    }
    wxMessageBox(message, _("Move Files"), wxOK | wxICON_ERROR, this);
}

void MainFrame::HandleFileTreeBrowserCopyError(const std::vector<FileBrowserTreePanel::CopyError>& errors) {
    wxString message = _("Could not copy the following items:") + "\n\n";
    for (const auto& error : errors) {
        const wxString detail = wxString::FromUTF8(error.error.message().c_str());
        message += wxString::Format("%s: %s\n", error.path.GetFullPath().c_str(), detail.c_str());
    }
    wxMessageBox(message, _("Copy Files"), wxOK | wxICON_ERROR, this);
}

void MainFrame::HandleFileTreeBrowserRenameError(const FileBrowserTreePanel::RenameError& error) {
    const wxString detail = wxString::FromUTF8(error.error.message().c_str());
    const wxString message = wxString::Format(_("Could not rename \"%s\" to \"%s\": %s"), error.oldName.c_str(),
                                              error.newName.c_str(), detail.c_str());
    wxMessageBox(message, _("Rename"), wxOK | wxICON_ERROR, this);
}

bool MainFrame::HandleFileTreeBrowserConfirmOverwrite(const FileBrowserTreePanel::OverwritePrompt& prompt) {
    if (IsSameFilePath(m_csvEditor->GetCurrentFile(), prompt.destination) && HasAnyUnsavedChanges()) {
        wxMessageBox(_("The destination is open with unsaved changes. Save or close it before replacing it."),
                     _("Replace File"), wxOK | wxICON_WARNING, this);
        return false;
    }
    const wxString message =
        wxString::Format(_("A file already exists at:\n%s\n\nReplace it with:\n%s?"),
                         prompt.destination.GetFullPath().c_str(), prompt.source.GetFullPath().c_str());
    wxMessageDialog dialog(this, message, _("Replace File"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
    dialog.SetYesNoLabels(_("Replace"), _("Skip"));
    return dialog.ShowModal() == wxID_YES;
}

void MainFrame::HandleFileTreeBrowserDestinationUpdated(const wxFileName& destination) {
    if (IsSameFilePath(m_csvEditor->GetCurrentFile(), destination) && !HasAnyUnsavedChanges()) {
        m_sourceHasSyntaxError = false;
        m_sourceSyntaxErrorRecord = 0;
        (void)m_csvEditor->OpenFile(destination);
    }
}

bool MainFrame::IsCurrentDocumentAffectedByMove(const FileBrowserTreePanel::MovePrompt& moved) const {
    const wxFileName& currentFile = m_csvEditor->GetCurrentFile();
    return IsSameFilePath(currentFile, moved.path) ||
           (moved.isDirectory && IsFileWithinDirectory(currentFile, moved.path));
}

bool MainFrame::HandleFileTreeBrowserBeforeMove(const std::vector<FileBrowserTreePanel::MovePrompt>& paths) {
    const bool affectsCurrentDocument =
        std::ranges::any_of(paths, [this](const auto& path) { return IsCurrentDocumentAffectedByMove(path); });
    if (affectsCurrentDocument && HasAnyUnsavedChanges()) {
        const bool rename = paths.front().isRename;
        const wxString message =
            rename ? _("The open document has unsaved changes. Save or close it before renaming it or its folder.")
                   : _("The open document has unsaved changes. Save or close it before moving it or its folder.");
        wxMessageBox(message, rename ? _("Rename") : _("Move Files"), wxOK | wxICON_WARNING, this);
        return false;
    }
    return true;
}

void MainFrame::HandleFileTreeBrowserPathMoved(const FileBrowserTreePanel::MovePrompt& moved,
                                               const wxFileName& destination) {
    if (IsCurrentDocumentAffectedByMove(moved)) {
        const wxFileName& currentFile = m_csvEditor->GetCurrentFile();
        wxFileName relocated = destination;
        if (moved.isDirectory) {
            const wxArrayString& directories = currentFile.GetDirs();
            for (std::size_t index = moved.path.GetDirCount(); index < directories.size(); ++index) {
                relocated.AppendDir(directories[index]);
            }
            relocated.SetFullName(currentFile.GetFullName());
        }
        m_csvEditor->RelocateCurrentFile(relocated);
        UpdateBookmarkCommands();
        UpdateDocumentTitle();
        statusBar->SetStatusText(relocated.GetFullPath());
        m_fileBrowserPanel->ShowFile(relocated);
    } else {
        HandleFileTreeBrowserDestinationUpdated(destination);
    }
}
