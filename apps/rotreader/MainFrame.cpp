#include "MainFrame.h"

#include <wx/aboutdlg.h>
#include <wx/artprov.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/dnd.h>  // Required for wxFileDropTarget
#include <wx/filedlg.h>
#include <wx/fontdlg.h>
#include <wx/intl.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>  // Required for wxMessageBox
#include <wx/stockitem.h>
#include <wx/textdlg.h>
#include <wx/utils.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

#include "AgentPrompts.h"
#include "AppConfigFunctions.h"
#include "AppIcon.h"
#include "AppIconData.h"  // generated: the icon PNGs compiled into the binary
#include "BookmarkStore.h"
#include "CsvFilePreviewDialog.h"
#include "FileDropTarget.h"
#include "HelperFunctions.h"
#include "HtmlSourcePanel.h"
#include "PrintLayoutDialog.h"
#include "PrintPreviewCss.h"
#include "SyntaxHighlighter.h"
#include "TextFilePreviewDialog.h"
#include "version.h"

namespace {
constexpr auto kMarkdownFileWildcard = "Markdown files (*.md;*.markdown)|*.md;*.markdown";
constexpr auto kOpenFileWildcard = "All files (*)|*";
constexpr auto kApplicationTitle = "ROT Reader";
constexpr std::size_t kMaximumSearchSeedLength = 150;
constexpr std::size_t kMaximumReferenceBytes = 50 * 1024 * 1024;
constexpr int kFindDialogMarginDip = 12;

PrintLayoutValues ToDialogLayout(const rottools::PrintLayoutSettings& settings) {
    return {
        .fontSizePt = settings.fontSizePt,
    };
}

rottools::PrintLayoutSettings ToConfigLayout(const PrintLayoutValues& layout) {
    return {
        .fontSizePt = layout.fontSizePt,
    };
}

bool IsTransferOperation(AsyncFileManager::OperationKind operation) {
    switch (operation) {
        case AsyncFileManager::OperationKind::Copy:
        case AsyncFileManager::OperationKind::Move:
        case AsyncFileManager::OperationKind::Trash:
        case AsyncFileManager::OperationKind::DeletePermanent:
            return true;
        case AsyncFileManager::OperationKind::CreateDirectory:
        case AsyncFileManager::OperationKind::CreateFile:
        case AsyncFileManager::OperationKind::Rename:
        case AsyncFileManager::OperationKind::ListDirectory:
        case AsyncFileManager::OperationKind::ScanTreeSize:
        case AsyncFileManager::OperationKind::ListVolumes:
        case AsyncFileManager::OperationKind::QueryVolume:
            return false;
    }
    return false;
}

wxString TransferActionLabel(AsyncFileManager::OperationKind operation) {
    switch (operation) {
        case AsyncFileManager::OperationKind::Copy:
            return _("Copying");
        case AsyncFileManager::OperationKind::Move:
            return _("Moving");
        case AsyncFileManager::OperationKind::Trash:
            return wxString::Format(_("Moving to %s"), FileManagerTreePanel::GetTrashName().c_str());
        case AsyncFileManager::OperationKind::DeletePermanent:
            return _("Deleting");
        case AsyncFileManager::OperationKind::CreateDirectory:
        case AsyncFileManager::OperationKind::CreateFile:
        case AsyncFileManager::OperationKind::Rename:
        case AsyncFileManager::OperationKind::ListDirectory:
        case AsyncFileManager::OperationKind::ScanTreeSize:
        case AsyncFileManager::OperationKind::ListVolumes:
        case AsyncFileManager::OperationKind::QueryVolume:
            return {};
    }
    return {};
}

wxString FormatTransferProgress(const AsyncFileManager::TransferProgress& progress) {
    const wxString action = TransferActionLabel(progress.operation);
    if (progress.phase == AsyncFileManager::TransferPhase::ScanningPreflight) {
        return wxString::Format(_("%s: preparing..."), action.c_str());
    }
    if (progress.totalItems > 0) {
        return wxString::Format(_("%s: %zu/%zu item(s)..."), action.c_str(), progress.itemsCompleted,
                                progress.totalItems);
    }
    return wxString::Format(_("%s..."), action.c_str());
}
}  // namespace

MainFrame::MainFrame(wxWindow* parent, AsyncFileManager::Manager& fileManager, const wxFileName& initialDirectory)
    : MainFrameWx(parent), m_fileManager(fileManager) {
    // Keep an ASCII fallback in the native window-title property. Some Linux
    // taskbars fall back to "Untitled Window" when the generated stylized
    // Unicode title cannot be represented in the legacy X11 property.
    SetTitle(kApplicationTitle);

#ifndef __WXOSX__
    // macOS takes the window and Dock icon from AppIcon.icns in the .app bundle,
    // where SetIcons does nothing. Windows and X11 need it set explicitly.
    SetIcons(rottools::MakeIconBundle(kAppIconPngs, kAppIconPngCount));
#endif

    m_bookmarkCurrentDirectoryMenuItem =
        m_bookmarksMenu->Append(wxWindow::NewControlId(), _("Bookmark Current Directory\tCtrl+Shift+D"));
    m_bookmarkCurrentDocumentMenuItem =
        m_bookmarksMenu->Append(wxWindow::NewControlId(), _("Bookmark Current Document\tCtrl+D"));
    m_bookmarkMenuBaseId = wxWindow::NewControlId(static_cast<int>(BookmarkStore::MaximumBookmarks));

    toolBar->EnableTool(m_editTool->GetId(), false);

    Bind(wxEVT_MENU, &MainFrame::HandleNewWindowMenuItemClick, this, wxID_NEW_WINDOW_MENU_ITEM);
    Bind(wxEVT_MENU, &MainFrame::HandleNewFileMenuItemClick, this, wxID_NEW_FILE);
    Bind(wxEVT_CLOSE_WINDOW, &MainFrame::HandleCloseWindow, this);
    Bind(wxEVT_MENU, &MainFrame::HandleOpenFileMenuItemClick, this, wxID_OPEN);
    Bind(wxEVT_MENU, &MainFrame::HandleSaveMenuItemClick, this, wxID_SAVE);
    Bind(wxEVT_MENU, &MainFrame::HandleSaveAsMenuItemClick, this, wxID_SAVEAS);
    Bind(wxEVT_MENU, &MainFrame::HandlePrintMenuItemClick, this, wxID_PRINT);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdatePrintMenuItem, this, wxID_PRINT);
    Bind(wxEVT_MENU, &MainFrame::HandleUndoMenuItemClick, this, wxID_UNDO);
    Bind(wxEVT_MENU, &MainFrame::HandleRedoMenuItemClick, this, wxID_REDO);
    Bind(wxEVT_MENU, &MainFrame::HandleCopyMenuItemClick, this, wxID_COPY);
    Bind(wxEVT_MENU, &MainFrame::HandleCutMenuItemClick, this, wxID_CUT);
    Bind(wxEVT_MENU, &MainFrame::HandlePasteMenuItemClick, this, wxID_PASTE);
    Bind(wxEVT_MENU, &MainFrame::HandleFindMenuItemClick, this, wxID_FIND);
    Bind(wxEVT_MENU, &MainFrame::HandleReplaceMenuItemClick, this, wxID_REPLACE);
    Bind(wxEVT_FIND, &MainFrame::HandleFindDialogFind, this);
    Bind(wxEVT_FIND_NEXT, &MainFrame::HandleFindDialogFind, this);
    Bind(wxEVT_FIND_REPLACE, &MainFrame::HandleFindDialogReplace, this);
    Bind(wxEVT_FIND_REPLACE_ALL, &MainFrame::HandleFindDialogReplaceAll, this);
    Bind(wxEVT_FIND_CLOSE, &MainFrame::HandleFindDialogClose, this);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateUndoMenuItem, this, wxID_UNDO);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateRedoMenuItem, this, wxID_REDO);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateCopyMenuItem, this, wxID_COPY);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateCutMenuItem, this, wxID_CUT);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdatePasteMenuItem, this, wxID_PASTE);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateFindMenuItem, this, wxID_FIND);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateReplaceMenuItem, this, wxID_REPLACE);
    Bind(wxEVT_MENU, &MainFrame::HandleSoloMarkdownPreviewPanelMenuItemClick, this, wxID_SOLO_WEB_VIEW_PANEL_MENU_ITEM);
    Bind(wxEVT_MENU, &MainFrame::HandleToggleFileTreeBrowserMenuItemClick, this, wxID_TOGGLE_FILE_BROWSER_MENU_ITEM);
    Bind(wxEVT_MENU, &MainFrame::HandleToggleHtmlSourcePanelMenuItemClick, this,
         wxID_TOGGLE_HTML_SOURCE_PANEL_MENU_ITEM);
    Bind(wxEVT_MENU, &MainFrame::HandleToggleMarkdownEditorPanelMenuItemClick, this,
         wxID_TOGGLE_MARKDOWN_EDITOR_PANEL_MENU_ITEM);
    Bind(wxEVT_MENU, &MainFrame::HandleWordWrapMenuItemClick, this, wxID_WORDWRAP);
    Bind(wxEVT_MENU, &MainFrame::HandleFontMenuItemClick, this, wxID_FONT);
    Bind(wxEVT_MENU, &MainFrame::HandleCopyEnglishReviewPromptMenuItemClick, this,
         wxID_COPY_ENGLISH_REVIEW_PROMPT_MENU_ITEM);
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateCopyEnglishReviewPromptMenuItem, this,
         wxID_COPY_ENGLISH_REVIEW_PROMPT_MENU_ITEM);
    Bind(wxEVT_MENU, &MainFrame::HandleAboutMenuItemClick, this, wxID_ABOUT);
    Bind(wxEVT_TOOL, &MainFrame::HandleNewFileMenuItemClick, this, m_newFileTool->GetId());
    Bind(wxEVT_TOOL, &MainFrame::HandleOpenFileMenuItemClick, this, m_fileOpenTool->GetId());
    Bind(wxEVT_TOOL, &MainFrame::HandleEditToolClick, this, m_editTool->GetId());
    Bind(wxEVT_TOOL, &MainFrame::HandleSaveMenuItemClick, this, m_saveTool->GetId());
    Bind(wxEVT_TOOL, &MainFrame::HandleSaveAsMenuItemClick, this, m_saveAsTool->GetId());
    Bind(wxEVT_MENU_OPEN, &MainFrame::HandleBookmarksMenuOpen, this);
#ifdef __WXOSX__
    Bind(wxEVT_MENU_HIGHLIGHT, &MainFrame::HandleMenuHighlight, this);
#endif
    Bind(wxEVT_MENU, &MainFrame::HandleAddOrRemoveDirectoryBookmark, this, m_bookmarkCurrentDirectoryMenuItem->GetId());
    Bind(wxEVT_MENU, &MainFrame::HandleAddOrRemoveDocumentBookmark, this, m_bookmarkCurrentDocumentMenuItem->GetId());
    Bind(wxEVT_MENU, &MainFrame::HandleOpenBookmark, this, m_bookmarkMenuBaseId,
         m_bookmarkMenuBaseId + static_cast<int>(BookmarkStore::MaximumBookmarks) - 1);

    // Let the active wxWidgets port supply its standard labels and accelerators.
    const long stockLabelFlags = wxSTOCK_WITH_MNEMONIC | wxSTOCK_WITH_ACCELERATOR;
    m_fileMenu->FindItem(wxID_PRINT)->SetItemLabel(wxGetStockLabel(wxID_PRINT, stockLabelFlags));
    m_editMenu->FindItem(wxID_UNDO)->SetItemLabel(wxGetStockLabel(wxID_UNDO, stockLabelFlags));
    m_editMenu->FindItem(wxID_REDO)->SetItemLabel(wxGetStockLabel(wxID_REDO, stockLabelFlags));
    m_editMenu->FindItem(wxID_COPY)->SetItemLabel(wxGetStockLabel(wxID_COPY, stockLabelFlags));
    m_editMenu->FindItem(wxID_CUT)->SetItemLabel(wxGetStockLabel(wxID_CUT, stockLabelFlags));
    m_editMenu->FindItem(wxID_PASTE)->SetItemLabel(wxGetStockLabel(wxID_PASTE, stockLabelFlags));
    m_editMenu->FindItem(wxID_FIND)->SetItemLabel(wxGetStockLabel(wxID_FIND, stockLabelFlags));
    m_editMenu->FindItem(wxID_REPLACE)->SetItemLabel(wxGetStockLabel(wxID_REPLACE, stockLabelFlags));

    PopulateThemeMenu();

    // 1. Instantiate the panels: file browser on the left, and on the right a
    // nested splitter holding the rendered preview and the source/editor area
    m_mainSplitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_3D | wxSP_LIVE_UPDATE);
    m_savedShowFileBrowserDetails = rottools::LoadShowFileBrowserDetails();
    m_fileBrowserPanel = CreateFileBrowserPanel(m_savedShowFileBrowserDetails);
    PopulateViewFileBrowserDetailsMenu();
    PopulateShowFileBrowserDetailsMenu();
    PopulateFileBrowserKeyboardLayoutMenu();
    PopulateDefaultFileBrowserDirectoryMenu();
    PopulatePrintLayoutMenu();
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateOpenMenuItem, this, wxID_OPEN);

    m_rightSplitter =
        new wxSplitterWindow(m_mainSplitter, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_3D | wxSP_LIVE_UPDATE);
    m_markdownPreviewPanel =
        new MarkdownPreviewPanel(m_rightSplitter, std::bind_front(&MainFrame::HandleMarkdownReady, this),
                                 std::bind_front(&MainFrame::HandleMarkdownError, this));
    m_sourceSplitter =
        new wxSplitterWindow(m_rightSplitter, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_3D | wxSP_LIVE_UPDATE);
    m_htmlSourcePanel =
        new HtmlSourcePanel(m_sourceSplitter, std::bind_front(&MainFrame::HandleHtmlSourcePanelClose, this));
    m_markdownEditorPanel = new MarkdownEditorPanel(
        m_sourceSplitter,
        {.documentChanged = std::bind_front(&MainFrame::HandleMarkdownDocumentChanged, this),
         .statusMessageChanged = std::bind_front(&MainFrame::HandleMarkdownEditorStatusChanged, this),
         .confirmSaveBeforeDiscard = std::bind_front(&MainFrame::HandleConfirmSaveBeforeDiscard, this),
         .confirmOverwriteExternalChanges = std::bind_front(&MainFrame::HandleConfirmOverwriteExternalChanges, this),
         .error = std::bind_front(&MainFrame::HandleMarkdownEditorError, this),
         .selectSaveFile = std::bind_front(&MainFrame::HandleSelectSaveFile, this),
         .onCloseRequested = std::bind_front(&MainFrame::HandleMarkdownEditorPanelClose, this)});
    m_markdownEditorPanel->SetEditorFont(rottools::LoadEditorFont(m_markdownEditorPanel->GetEditorFont()));
    m_viewMenu->Check(wxID_WORDWRAP, m_markdownEditorPanel->IsWordWrapEnabled());
    m_rightSplitter->SetMinimumPaneSize(100);
    m_sourceSplitter->SetMinimumPaneSize(100);

    // Start with the HTML source and Markdown editor hidden; their View menu
    // items split them in when requested.
    m_rightSplitter->Initialize(m_markdownPreviewPanel);
    m_sourceSplitter->Hide();
    m_htmlSourcePanel->Hide();
    m_markdownEditorPanel->Hide();

    wxSizer* mainSizer = this->GetSizer();
    mainSizer->Add(m_mainSplitter, 1, wxEXPAND | wxALL, 0);
    Layout();

    m_mainSplitter->SetMinimumPaneSize(100);
    const int splitterWidth = m_mainSplitter->GetClientSize().GetWidth();
    const int availableWidth = splitterWidth > 0 ? splitterWidth : GetSize().GetWidth();
    if (availableWidth > 0) {
        m_fileBrowserWidth = std::max(100, availableWidth / 3);
    }
    m_mainSplitter->SplitVertically(m_fileBrowserPanel, m_rightSplitter, m_fileBrowserWidth);
    m_mainSplitter->UpdateSize();
    m_viewMenu->Check(wxID_TOGGLE_FILE_BROWSER_MENU_ITEM, true);
    m_viewMenu->Check(wxID_TOGGLE_HTML_SOURCE_PANEL_MENU_ITEM, false);
    m_viewMenu->Check(wxID_TOGGLE_MARKDOWN_EDITOR_PANEL_MENU_ITEM, false);

    wxFileName directoryToList = initialDirectory;
    if (!directoryToList.IsOk() || !directoryToList.DirExists()) {
        directoryToList = rottools::ResolveDefaultFileBrowserDirectory();
    }
    m_fileBrowserPanel->ListDir(directoryToList);

    m_bookmarkStore = std::make_unique<BookmarkStore>(std::bind_front(&MainFrame::HandleBookmarksChanged, this));
    m_bookmarkStore->Initialize();

    // The browser watcher is created lazily by RefreshBrowserWatcher, which
    // runs once the initial ListDir scan completes (via HandleFileTreeBrowserDirectoryChanged).

    Layout();

    // 4. Register drag and drop targets
    this->SetDropTarget(new FileDropTarget(std::bind_front(&MainFrame::HandleOpenFile, this)));
}

MainFrame::~MainFrame() {
    // Tear the browser watcher down while the panel its callback references is
    // still alive. The editor owns and tears down its document watcher.
    m_fileBrowserWatcher.reset();
}

// Each window is a fully independent MainFrame (own parser, watcher, panels);
// wx keeps the app running until the last top-level window closes
void MainFrame::HandleNewWindowMenuItemClick(wxCommandEvent& event) {
    (new MainFrame(nullptr, m_fileManager, m_fileBrowserPanel->GetCurrentDirectory()))->Show(true);
}

void MainFrame::HandleNewFileMenuItemClick(wxCommandEvent& event) {
    if (!m_markdownEditorPanel->NewDocument()) {
        return;
    }

    wxWindow* focusedWindow = wxWindow::FindFocus();
    m_markdownEditorPanel->Show();
    ApplySourcePanelVisibility(focusedWindow);
    m_markdownEditorPanel->FocusEditor();
}

void MainFrame::HandleCloseWindow(wxCloseEvent& event) {
    if (event.CanVeto() && !m_markdownEditorPanel->ConfirmSaveBeforeDiscard()) {
        event.Veto();
        return;
    }

    event.Skip();
}

void MainFrame::HandleOpenFileMenuItemClick(wxCommandEvent& event) {
    if (event.GetId() == wxID_OPEN && m_fileBrowserPanel && m_fileBrowserPanel->HandleOpenMenuCommand()) {
        return;
    }
    const std::optional<wxFileName> selectedFile = HandleSelectOpenFile();
    if (selectedFile) {
        HandleOpenFile(*selectedFile);
    }
}

void MainFrame::HandleUpdateOpenMenuItem(wxUpdateUIEvent& event) {
    if (m_fileBrowserPanel != nullptr) {
        m_fileBrowserPanel->HandleUpdateOpenMenuItem(event);
        return;
    }
    event.Skip();
}

void MainFrame::HandleEditToolClick(wxCommandEvent& event) {
    wxWindow* focusedWindow = wxWindow::FindFocus();
    m_markdownEditorPanel->Show();
    ApplySourcePanelVisibility(focusedWindow);
    m_markdownEditorPanel->FocusEditor();
}

void MainFrame::HandleSaveMenuItemClick(wxCommandEvent& event) {
    (void)m_markdownEditorPanel->Save();
}

void MainFrame::HandleSaveAsMenuItemClick(wxCommandEvent& event) {
    (void)m_markdownEditorPanel->SaveAs();
}

void MainFrame::HandlePrintMenuItemClick(wxCommandEvent& event) {
    (void)event;
    if (m_markdownPreviewPanel == nullptr || !m_markdownPreviewPanel->CanPrint()) {
        return;
    }

    const PrintLayoutValues defaultLayout = ToDialogLayout(rottools::LoadPrintLayoutSettings());
    PrintLayoutDialog layoutDialog(this, defaultLayout, PrintLayoutDialog::Mode::PrintOnce);
    if (layoutDialog.ShowModal() != wxID_OK) {
        return;
    }

    m_markdownPreviewPanel->PrintWithStyle(print_preview_css::Build(layoutDialog.GetLayout()));
}

void MainFrame::HandleUpdatePrintMenuItem(wxUpdateUIEvent& event) {
    event.Enable(m_markdownPreviewPanel != nullptr && m_markdownPreviewPanel->CanPrint());
}

void MainFrame::HandleUndoMenuItemClick(wxCommandEvent& event) {
    if (ContainsFocus(m_markdownEditorPanel)) {
        m_markdownEditorPanel->Undo();
    }
}

void MainFrame::HandleRedoMenuItemClick(wxCommandEvent& event) {
    if (ContainsFocus(m_markdownEditorPanel)) {
        m_markdownEditorPanel->Redo();
    }
}

void MainFrame::HandleCopyMenuItemClick(wxCommandEvent& event) {
    if (ContainsFocus(m_markdownEditorPanel)) {
        m_markdownEditorPanel->Copy();
    } else if (ContainsFocus(m_htmlSourcePanel)) {
        m_htmlSourcePanel->Copy();
    } else if (ContainsFocus(m_markdownPreviewPanel)) {
        m_markdownPreviewPanel->Copy();
    } else if (ContainsFocus(m_fileBrowserPanel)) {
        m_fileBrowserPanel->Copy();
    }
}

void MainFrame::HandleCutMenuItemClick(wxCommandEvent& event) {
    if (ContainsFocus(m_markdownEditorPanel)) {
        m_markdownEditorPanel->Cut();
    } else if (ContainsFocus(m_fileBrowserPanel)) {
        m_fileBrowserPanel->Cut();
    }
}

void MainFrame::HandlePasteMenuItemClick(wxCommandEvent& event) {
    if (ContainsFocus(m_markdownEditorPanel)) {
        m_markdownEditorPanel->Paste();
    } else if (ContainsFocus(m_fileBrowserPanel)) {
        m_fileBrowserPanel->Paste();
    }
}

void MainFrame::HandleFindMenuItemClick(wxCommandEvent& event) {
    ShowFindDialog(false);
}

void MainFrame::HandleReplaceMenuItemClick(wxCommandEvent& event) {
    ShowFindDialog(true);
}

void MainFrame::HandleFindDialogFind(wxFindDialogEvent& event) {
    if (event.GetDialog() != m_findDialog) {
        return;
    }

    const TextSearchOptions options = GetTextSearchOptions(event);
    const wxString text = event.GetFindString();
    switch (m_searchTarget) {
        case SearchTarget::MarkdownEditor:
            m_markdownEditorPanel->FindText(text, options);
            break;
        case SearchTarget::MarkdownPreview:
            m_markdownPreviewPanel->FindText(text, options);
            break;
        case SearchTarget::FileBrowser:
            (void)m_fileBrowserPanel->FindName(text, options);
            break;
    }
}

void MainFrame::HandleFindDialogReplace(wxFindDialogEvent& event) {
    if (event.GetDialog() == m_findDialog && m_searchTarget == SearchTarget::MarkdownEditor) {
        (void)m_markdownEditorPanel->ReplaceText(event.GetFindString(), event.GetReplaceString(),
                                                 GetTextSearchOptions(event));
    }
}

void MainFrame::HandleFindDialogReplaceAll(wxFindDialogEvent& event) {
    if (event.GetDialog() == m_findDialog && m_searchTarget == SearchTarget::MarkdownEditor) {
        (void)m_markdownEditorPanel->ReplaceAllText(event.GetFindString(), event.GetReplaceString(),
                                                    GetTextSearchOptions(event));
    }
}

void MainFrame::HandleFindDialogClose(wxFindDialogEvent& event) {
    if (event.GetDialog() != m_findDialog) {
        return;
    }

    if (m_searchTarget == SearchTarget::MarkdownPreview) {
        m_markdownPreviewPanel->ClearSearch();
    }

    m_findDialog->Destroy();
    m_findDialog = nullptr;
    m_findDialogIsReplace = false;
    if (m_searchTarget == SearchTarget::FileBrowser) {
        m_fileBrowserPanel->FocusTree();
    }
}

std::optional<MainFrame::SearchTarget> MainFrame::GetFocusedSearchTarget() const {
    if (ContainsFocus(m_markdownEditorPanel)) {
        return SearchTarget::MarkdownEditor;
    }
    if (ContainsFocus(m_markdownPreviewPanel)) {
        return SearchTarget::MarkdownPreview;
    }
    if (m_fileBrowserPanel && m_fileBrowserPanel->HasFindFocus()) {
        return SearchTarget::FileBrowser;
    }
    return std::nullopt;
}

void MainFrame::ShowFindDialog(bool replace) {
    std::optional<SearchTarget> target = GetFocusedSearchTarget();
    if (!target && m_findDialog != nullptr) {
        target = m_searchTarget;
    }
    if (!target || (replace && *target != SearchTarget::MarkdownEditor)) {
        return;
    }

    switch (*target) {
        case SearchTarget::FileBrowser:
            ShowFileBrowserFindDialog();
            break;
        case SearchTarget::MarkdownEditor:
            ShowMarkdownEditorFindDialog(replace);
            break;
        case SearchTarget::MarkdownPreview:
            ShowMarkdownPreviewFindDialog();
            break;
    }
}

void MainFrame::ShowFileBrowserFindDialog() {
    OpenFindDialog(SearchTarget::FileBrowser, false, m_browserFindData, _("Find in File Browser"));
}

void MainFrame::ShowMarkdownEditorFindDialog(bool replace) {
    const wxString selection = m_markdownEditorPanel->GetSelectedText();
    if (!selection.IsEmpty() && selection.length() <= kMaximumSearchSeedLength && !ContainsLineBreak(selection)) {
        m_findData.SetFindString(selection);
    }
    OpenFindDialog(SearchTarget::MarkdownEditor, replace, m_findData,
                   replace ? _("Replace in Markdown") : _("Find in Markdown"));
}

void MainFrame::ShowMarkdownPreviewFindDialog() {
    const wxString selection = m_markdownPreviewPanel->GetSelectedText();
    if (!selection.IsEmpty() && selection.length() <= kMaximumSearchSeedLength && !ContainsLineBreak(selection)) {
        m_findData.SetFindString(selection);
    }
    OpenFindDialog(SearchTarget::MarkdownPreview, false, m_findData, _("Find in Preview"));
}

void MainFrame::OpenFindDialog(SearchTarget target, bool replace, wxFindReplaceData& findData, const wxString& title) {
    if (m_findDialog != nullptr) {
        if (target == m_searchTarget && replace == m_findDialogIsReplace) {
            m_findDialog->Raise();
            m_findDialog->SetFocus();
            return;
        }

        if (m_searchTarget == SearchTarget::MarkdownPreview) {
            m_markdownPreviewPanel->ClearSearch();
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

void MainFrame::HandleUpdateUndoMenuItem(wxUpdateUIEvent& event) {
    event.Enable(ContainsFocus(m_markdownEditorPanel) && m_markdownEditorPanel->CanUndo());
}

void MainFrame::HandleUpdateRedoMenuItem(wxUpdateUIEvent& event) {
    event.Enable(ContainsFocus(m_markdownEditorPanel) && m_markdownEditorPanel->CanRedo());
}

void MainFrame::HandleUpdateCopyMenuItem(wxUpdateUIEvent& event) {
    const bool canCopy = (ContainsFocus(m_markdownEditorPanel) && m_markdownEditorPanel->CanCopy()) ||
                         (ContainsFocus(m_htmlSourcePanel) && m_htmlSourcePanel->CanCopy()) ||
                         (ContainsFocus(m_markdownPreviewPanel) && m_markdownPreviewPanel->CanCopy()) ||
                         (ContainsFocus(m_fileBrowserPanel) && m_fileBrowserPanel->CanCopy());
    event.Enable(canCopy);
}

void MainFrame::HandleUpdateCutMenuItem(wxUpdateUIEvent& event) {
    event.Enable((ContainsFocus(m_markdownEditorPanel) && m_markdownEditorPanel->CanCut()) ||
                 (ContainsFocus(m_fileBrowserPanel) && m_fileBrowserPanel->CanCut()));
}

void MainFrame::HandleUpdatePasteMenuItem(wxUpdateUIEvent& event) {
    event.Enable((ContainsFocus(m_markdownEditorPanel) && m_markdownEditorPanel->CanPaste()) ||
                 (ContainsFocus(m_fileBrowserPanel) && m_fileBrowserPanel->CanPaste()));
}

void MainFrame::HandleUpdateFindMenuItem(wxUpdateUIEvent& event) {
    event.Enable(m_findDialog != nullptr || GetFocusedSearchTarget().has_value());
}

void MainFrame::HandleUpdateReplaceMenuItem(wxUpdateUIEvent& event) {
    const bool browserHasFocus = m_fileBrowserPanel && m_fileBrowserPanel->HasFindFocus();
    const bool editorDialogIsOpen = m_findDialog != nullptr && m_searchTarget == SearchTarget::MarkdownEditor;
    event.Enable(!browserHasFocus && (ContainsFocus(m_markdownEditorPanel) || editorDialogIsOpen));
}

// Collapses every panel except the always-visible markdown preview so it fills
// the window. The individual toggle items then bring the others back one by one.
void MainFrame::HandleSoloMarkdownPreviewPanelMenuItemClick(wxCommandEvent& event) {
    wxWindow* focusedWindow = wxWindow::FindFocus();
    HideFileBrowser();
    m_htmlSourcePanel->Hide();
    m_markdownEditorPanel->Hide();
    ApplySourcePanelVisibility(focusedWindow);
}

void MainFrame::HandleToggleFileTreeBrowserMenuItemClick(wxCommandEvent& event) {
    if (!event.IsChecked()) {
        HideFileBrowser();
    } else {
        ShowFileBrowser();
    }
}

void MainFrame::HideFileBrowser() {
    const bool browserHadFocus = ContainsFocus(m_fileBrowserPanel);
    if (m_findDialog && m_searchTarget == SearchTarget::FileBrowser) {
        m_findDialog->Destroy();
        m_findDialog = nullptr;
    }
    m_viewMenu->Check(wxID_TOGGLE_FILE_BROWSER_MENU_ITEM, false);
    if (!m_mainSplitter->IsSplit()) {
        if (browserHadFocus) {
            m_markdownPreviewPanel->FocusContent();
        }
        return;
    }

    int sashPosition = m_mainSplitter->GetSashPosition();
    if (sashPosition > 0) {
        m_fileBrowserWidth = sashPosition;
    }
    m_mainSplitter->Unsplit(m_fileBrowserPanel);
    if (browserHadFocus) {
        m_markdownPreviewPanel->FocusContent();
    }
}

void MainFrame::ShowFileBrowser() {
    m_viewMenu->Check(wxID_TOGGLE_FILE_BROWSER_MENU_ITEM, true);
    if (!m_mainSplitter->IsSplit()) {
        // The right pane is the nested preview/source splitter, not the web
        // view itself, which is no longer a direct child of m_mainSplitter.
        m_mainSplitter->SplitVertically(m_fileBrowserPanel, m_rightSplitter, m_fileBrowserWidth);
    }
}

void MainFrame::HandleToggleHtmlSourcePanelMenuItemClick(wxCommandEvent& event) {
    wxWindow* focusedWindow = wxWindow::FindFocus();
    m_htmlSourcePanel->Show(event.IsChecked());
    ApplySourcePanelVisibility(focusedWindow);
}

void MainFrame::HandleToggleMarkdownEditorPanelMenuItemClick(wxCommandEvent& event) {
    wxWindow* focusedWindow = wxWindow::FindFocus();
    const bool showEditor = event.IsChecked();
    m_markdownEditorPanel->Show(showEditor);
    ApplySourcePanelVisibility(focusedWindow);
    if (showEditor) {
        m_markdownEditorPanel->FocusEditor();
    }
}

void MainFrame::HandleHtmlSourcePanelClose() {
    wxWindow* focusedWindow = wxWindow::FindFocus();
    m_htmlSourcePanel->Hide();
    m_viewMenu->Check(wxID_TOGGLE_HTML_SOURCE_PANEL_MENU_ITEM, false);
    ApplySourcePanelVisibility(focusedWindow);
}

void MainFrame::HandleMarkdownEditorPanelClose() {
    wxWindow* focusedWindow = wxWindow::FindFocus();
    m_markdownEditorPanel->Hide();
    m_viewMenu->Check(wxID_TOGGLE_MARKDOWN_EDITOR_PANEL_MENU_ITEM, false);
    ApplySourcePanelVisibility(focusedWindow);
}

void MainFrame::HandleWordWrapMenuItemClick(wxCommandEvent& event) {
    m_markdownEditorPanel->SetWordWrap(event.IsChecked());
}

void MainFrame::PopulateViewFileBrowserDetailsMenu() {
    std::size_t fileBrowserPos = 0;
    if (m_viewMenu->FindChildItem(wxID_TOGGLE_FILE_BROWSER_MENU_ITEM, &fileBrowserPos) != nullptr) {
        m_viewFileBrowserDetailsMenuItem =
            m_viewMenu->InsertCheckItem(fileBrowserPos + 1, wxID_ANY, _("Details in File Browser"));
    } else {
        m_viewFileBrowserDetailsMenuItem = m_viewMenu->AppendCheckItem(wxID_ANY, _("Details in File Browser"));
    }
    m_viewFileBrowserDetailsMenuItem->Check(m_fileBrowserPanel->GetShowMetadataColumns());
    Bind(wxEVT_MENU, &MainFrame::HandleViewFileBrowserDetails, this, m_viewFileBrowserDetailsMenuItem->GetId());
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateViewFileBrowserDetails, this,
         m_viewFileBrowserDetailsMenuItem->GetId());
}

void MainFrame::PopulateShowFileBrowserDetailsMenu() {
    m_showFileBrowserDetailsMenuItem = m_settingsMenu->AppendCheckItem(wxID_ANY, _("Show File Browser Details"));
    m_showFileBrowserDetailsMenuItem->Check(m_savedShowFileBrowserDetails);
    Bind(wxEVT_MENU, &MainFrame::HandleShowFileBrowserDetails, this, m_showFileBrowserDetailsMenuItem->GetId());
    Bind(wxEVT_UPDATE_UI, &MainFrame::HandleUpdateShowFileBrowserDetails, this,
         m_showFileBrowserDetailsMenuItem->GetId());
}

bool MainFrame::HasActiveBrowserMutations() {
    for (auto* window : wxTopLevelWindows) {
        if (const auto* frame = dynamic_cast<const MainFrame*>(window);
            frame != nullptr && !frame->IsBeingDeleted() && frame->m_fileBrowserPanel != nullptr &&
            frame->m_fileBrowserPanel->HasActiveMutationJobs()) {
            return true;
        }
    }
    return false;
}

void MainFrame::SetShowFileBrowserDetails(bool showDetails) {
    if (m_viewFileBrowserDetailsMenuItem != nullptr) {
        m_viewFileBrowserDetailsMenuItem->Check(showDetails);
    }
    if (m_fileBrowserPanel == nullptr || m_fileBrowserPanel->GetShowMetadataColumns() == showDetails) {
        return;
    }

    const wxFileName currentDir = m_fileBrowserPanel->GetCurrentDirectory();
    const bool showHiddenFiles = m_fileBrowserPanel->GetShowHiddenFiles();
    const int fileTypeSelection = m_fileBrowserPanel->GetFileTypeSelection();
    const bool hadFocus = ContainsFocus(m_fileBrowserPanel);
    const bool wasSplit = m_mainSplitter->IsSplit();
    const int sashPosition = wasSplit ? m_mainSplitter->GetSashPosition() : m_fileBrowserWidth;

    FileManagerTreePanel* oldPanel = m_fileBrowserPanel;
    FileManagerTreePanel* newPanel = CreateFileBrowserPanel(showDetails, showHiddenFiles, fileTypeSelection);
    m_fileBrowserPanel = newPanel;

#ifdef __WXOSX__
    if (m_macFileBrowserKeys != nullptr) {
        SetFileBrowserKeyboardLayout(m_macFileBrowserKeys->IsChecked());
    }
#endif

    if (wasSplit) {
        m_mainSplitter->ReplaceWindow(oldPanel, newPanel);
        if (sashPosition > 0) {
            m_mainSplitter->SetSashPosition(sashPosition);
        }
    } else {
        newPanel->Hide();
    }

    oldPanel->Hide();
    oldPanel->Destroy();
    Layout();

    if (currentDir.IsOk() && currentDir.DirExists()) {
        m_fileBrowserPanel->ListDir(currentDir);
    } else {
        m_fileBrowserPanel->ListDir(rottools::ResolveDefaultFileBrowserDirectory());
    }

    if (hadFocus && wasSplit) {
        m_fileBrowserPanel->FocusTree();
    }
}

void MainFrame::HandleViewFileBrowserDetails(wxCommandEvent& event) {
    if (m_fileBrowserPanel == nullptr || m_fileBrowserPanel->HasActiveMutationJobs()) {
        if (m_viewFileBrowserDetailsMenuItem != nullptr && m_fileBrowserPanel != nullptr) {
            m_viewFileBrowserDetailsMenuItem->Check(m_fileBrowserPanel->GetShowMetadataColumns());
        }
        return;
    }
    SetShowFileBrowserDetails(event.IsChecked());
}

void MainFrame::HandleUpdateViewFileBrowserDetails(wxUpdateUIEvent& event) {
    const bool canToggle = m_fileBrowserPanel != nullptr && !m_fileBrowserPanel->HasActiveMutationJobs();
    event.Enable(canToggle);
    if (m_fileBrowserPanel != nullptr) {
        event.Check(m_fileBrowserPanel->GetShowMetadataColumns());
    }
}

void MainFrame::HandleShowFileBrowserDetails(wxCommandEvent& event) {
    if (HasActiveBrowserMutations()) {
        if (m_showFileBrowserDetailsMenuItem != nullptr) {
            m_showFileBrowserDetailsMenuItem->Check(m_savedShowFileBrowserDetails);
        }
        return;
    }

    const bool showDetails = event.IsChecked();
    rottools::SaveShowFileBrowserDetails(showDetails);
    for (auto* window : wxTopLevelWindows) {
        if (auto* frame = dynamic_cast<MainFrame*>(window); frame != nullptr && !frame->IsBeingDeleted()) {
            frame->m_savedShowFileBrowserDetails = showDetails;
            if (frame->m_showFileBrowserDetailsMenuItem != nullptr) {
                frame->m_showFileBrowserDetailsMenuItem->Check(showDetails);
            }
            frame->SetShowFileBrowserDetails(showDetails);
        }
    }
}

void MainFrame::HandleUpdateShowFileBrowserDetails(wxUpdateUIEvent& event) {
    event.Enable(!HasActiveBrowserMutations());
    event.Check(m_savedShowFileBrowserDetails);
}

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
    const auto fileBrowserlayout =
        macOsStyle ? FileBrowserKeyboardLayout::MacOsStyle : FileBrowserKeyboardLayout::LinuxStyle;
    m_fileBrowserPanel->SetKeyboardLayout(fileBrowserlayout);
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

void MainFrame::HandleChooseDefaultFileBrowserDirectory(wxCommandEvent& event) {
    wxDirDialog dialog(this, _("Choose Default File Browser Directory"),
                       rottools::ResolveDefaultFileBrowserDirectory().GetFullPath(),
                       wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
    if (dialog.ShowModal() == wxID_OK) {
        rottools::SaveDefaultFileBrowserDirectory(wxFileName::DirName(dialog.GetPath()));
    }
}

void MainFrame::HandleResetDefaultFileBrowserDirectory(wxCommandEvent& event) {
    rottools::SaveDefaultFileBrowserDirectory(wxFileName{});
}

void MainFrame::PopulatePrintLayoutMenu() {
    auto* printLayoutItem = m_settingsMenu->Append(wxID_ANY, _("Print Layout..."));
    Bind(wxEVT_MENU, &MainFrame::HandleDefaultPrintLayoutMenuItemClick, this, printLayoutItem->GetId());
}

void MainFrame::HandleDefaultPrintLayoutMenuItemClick(wxCommandEvent& event) {
    (void)event;
    PrintLayoutDialog layoutDialog(this, ToDialogLayout(rottools::LoadPrintLayoutSettings()),
                                   PrintLayoutDialog::Mode::DefaultSettings);
    if (layoutDialog.ShowModal() != wxID_OK) {
        return;
    }

    rottools::SavePrintLayoutSettings(ToConfigLayout(layoutDialog.GetLayout()));
    if (m_markdownPreviewPanel != nullptr) {
        m_markdownPreviewPanel->Render(GetPreviewOptions(ScrollBehavior::KeepPosition));
    }
}

void MainFrame::HandleFontMenuItemClick(wxCommandEvent& event) {
    const bool editorHadFocus = ContainsFocus(m_markdownEditorPanel);
    wxFontData fontData;
    fontData.EnableEffects(false);
    fontData.SetInitialFont(m_markdownEditorPanel->GetEditorFont());

    wxFontDialog dialog(this, fontData);
    if (dialog.ShowModal() == wxID_OK) {
        const wxFont selectedFont = dialog.GetFontData().GetChosenFont();
        if (selectedFont.IsOk()) {
            rottools::SaveEditorFont(selectedFont);
            m_markdownEditorPanel->SetEditorFont(selectedFont);
        }
    }

    if (editorHadFocus) {
        m_markdownEditorPanel->FocusEditor();
    }
}

void MainFrame::HandleCopyEnglishReviewPromptMenuItemClick(wxCommandEvent&) {
    if (!m_currentDocument.IsOk() || !m_currentDocument.FileExists() || m_markdownEditorPanel->HasUnsavedChanges()) {
        wxMessageBox(_("The document has not been saved. Save it before copying an English review prompt."),
                     _("Document Not Saved"), wxOK | wxICON_ERROR, this);
        return;
    }

    wxMessageDialog confirmation(
        this,
        _("The agent will be instructed to overwrite the file in place. External changes cannot be reversed with "
          "ROT Reader's Undo command.\n\nCopy the English review prompt to the clipboard?"),
        _("External Agent Will Overwrite Document"), wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_WARNING);
    confirmation.SetOKCancelLabels(_("Copy Prompt"), wxGetStockLabel(wxID_CANCEL));
    if (confirmation.ShowModal() != wxID_OK) {
        return;
    }

    wxClipboardLocker clipboard;
    if (!clipboard ||
        !wxTheClipboard->SetData(new wxTextDataObject(agent_prompts::MakeEnglishReview(m_currentDocument)))) {
        wxMessageBox(_("Could not copy the English review prompt to the clipboard."), _("Error"), wxOK | wxICON_ERROR,
                     this);
        return;
    }

    statusBar->SetStatusText(_("English review prompt copied. Paste it into Codex or Claude Code."));
    m_activeTransferJobId.reset();
    m_replaceEditorStatusOnPreviewReady = false;
}

void MainFrame::HandleUpdateCopyEnglishReviewPromptMenuItem(wxUpdateUIEvent& event) {
    event.Enable(m_currentDocument.IsOk());
}

void MainFrame::HandleAboutMenuItemClick(wxCommandEvent&) {
    const wxString wxWidgetsVersion = wxGetLibraryVersionInfo().GetVersionString();

    wxAboutDialogInfo info;
    info.SetName(kApplicationTitle);
    info.SetVersion(ROTREADER_VERSION_STRING);
    info.SetDescription(_("A native Markdown reader and editor") + wxS("\n\n") +
                        wxString::Format(_("Built with %s"), wxWidgetsVersion));
    wxAboutBox(info, this);
}

// Lays the right-hand side out as columns: the always-visible preview, then
// the HTML source and Markdown editor columns, according to which panels
// are currently shown. The panels' own IsShown() state is the source of truth.
// Rebuilds from a collapsed state so every combination takes the same single
// code path.
void MainFrame::ApplySourcePanelVisibility(wxWindow* focusedWindowBeforeChange) {
    // Capture the desired state before the collapse below clears it: Unsplit()
    // hides the pane it removes.
    const bool showHtml = m_htmlSourcePanel->IsShown();
    const bool showMarkdown = m_markdownEditorPanel->IsShown();
    wxWindow* focusedWindow = focusedWindowBeforeChange != nullptr ? focusedWindowBeforeChange : wxWindow::FindFocus();
    const bool htmlHadFocus = IsWindowOrDescendant(m_htmlSourcePanel, focusedWindow);
    const bool editorHadFocus = IsWindowOrDescendant(m_markdownEditorPanel, focusedWindow);
    m_viewMenu->Check(wxID_TOGGLE_HTML_SOURCE_PANEL_MENU_ITEM, showHtml);
    m_viewMenu->Check(wxID_TOGGLE_MARKDOWN_EDITOR_PANEL_MENU_ITEM, showMarkdown);

    if (m_sourceSplitter->IsSplit()) {
        const int sashPosition = m_sourceSplitter->GetSashPosition();
        if (sashPosition > 0) {
            m_htmlSourceWidth = sashPosition;
        }
        m_sourceSplitter->Unsplit(m_markdownEditorPanel);
    }
    if (m_rightSplitter->IsSplit()) {
        const int sashPosition = m_rightSplitter->GetSashPosition();
        if (sashPosition > 0) {
            m_previewWidth = sashPosition;
        }
        m_rightSplitter->Unsplit(m_sourceSplitter);
    }
    m_htmlSourcePanel->Hide();
    m_markdownEditorPanel->Hide();

    if (!showHtml && !showMarkdown) {
        Layout();
        if (htmlHadFocus || editorHadFocus) {
            m_markdownPreviewPanel->FocusContent();
        }
        return;
    }

    if (showHtml && showMarkdown) {
        m_htmlSourcePanel->Show();
        m_markdownEditorPanel->Show();
        m_sourceSplitter->SplitVertically(m_htmlSourcePanel, m_markdownEditorPanel, m_htmlSourceWidth);
    } else {
        wxWindow* sourceView =
            showHtml ? static_cast<wxWindow*>(m_htmlSourcePanel) : static_cast<wxWindow*>(m_markdownEditorPanel);
        sourceView->Show();
        m_sourceSplitter->Initialize(sourceView);
    }
    m_rightSplitter->SplitVertically(m_markdownPreviewPanel, m_sourceSplitter, m_previewWidth);

    m_rightSplitter->UpdateSize();
    m_sourceSplitter->UpdateSize();

    Layout();

    if ((htmlHadFocus && showHtml) || (editorHadFocus && showMarkdown)) {
        focusedWindow->SetFocus();
    } else if (htmlHadFocus || editorHadFocus) {
        m_markdownPreviewPanel->FocusContent();
    }
}

// Fills the (empty) Theme submenu from the CssThemes.h table, one radio item per
// theme. The ids run from m_themeMenuBaseId in CssThemeId order, so an item's id
// minus the base is the theme's index in cssThemes.
void MainFrame::PopulateThemeMenu() {
    m_themeMenuBaseId = wxWindow::NewControlId(CssThemeCount);

    for (int themeIndex = 0; themeIndex < CssThemeCount; ++themeIndex) {
        m_themeSubmenu->AppendRadioItem(m_themeMenuBaseId + themeIndex, cssThemes[themeIndex].name);
    }

    m_themeSubmenu->Check(m_themeMenuBaseId + m_themeId, true);
    Bind(wxEVT_MENU, &MainFrame::HandleThemeMenuItemClick, this, m_themeMenuBaseId,
         m_themeMenuBaseId + CssThemeCount - 1);
}

void MainFrame::HandleThemeMenuItemClick(wxCommandEvent& event) {
    m_themeId = event.GetId() - m_themeMenuBaseId;
    // The document is already parsed; only the page around it changes, so keep
    // the reader's scroll position.
    m_markdownPreviewPanel->Render(GetPreviewOptions(ScrollBehavior::KeepPosition));
}

MarkdownPreviewOptions MainFrame::GetPreviewOptions(ScrollBehavior scrollBehavior) const {
    const PrintLayoutValues printLayout = ToDialogLayout(rottools::LoadPrintLayoutSettings());
    return {.injectStyle = wxString::FromUTF8(cssThemes[m_themeId].css),
            .injectPrintStyle = print_preview_css::Build(printLayout),
            .injectScript = cssThemes[m_themeId].script,
            .scrollBehavior = scrollBehavior};
}

/** Markdown documents replace the editor document; other files open for reference only. */
void MainFrame::HandleOpenFile(const wxFileName& filePath) {
    if (IsMarkdownFile(filePath)) {
        m_markdownEditorPanel->OpenFile(filePath);
    } else {
        ShowReferenceText(filePath);
    }
}

void MainFrame::ShowReferenceText(const wxFileName& filePath) {
    wxString text;
    switch (ReadTextFileUtf8(filePath, text, kMaximumReferenceBytes)) {
        case TextFileReadResult::TooLarge:
            wxMessageBox(_("This file exceeds the 50 MiB quick-view limit. Use a search or chunked viewer instead."),
                         _("File Too Large"), wxOK | wxICON_INFORMATION, this);
            return;
        case TextFileReadResult::NotUtf8Text:
            wxMessageBox(_("This file is not UTF-8 text."), _("Cannot Preview File"), wxOK | wxICON_ERROR, this);
            return;
        case TextFileReadResult::IoError:
            wxMessageBox(wxString::Format(_("Could not read file: %s"), filePath.GetFullPath().c_str()),
                         _("Cannot Preview File"), wxOK | wxICON_ERROR, this);
            return;
        case TextFileReadResult::Ok:
            break;
    }

    const wxString title = filePath.GetFullName();
    const ReferenceFormat format = SyntaxHighlighter::GetReferenceFormat(filePath);
    if (format == ReferenceFormat::Csv) {
        CsvFilePreviewDialog csvDialog(this, title);
        csvDialog.ShowCsvModal(text,
                               std::bind_front(&MainFrame::HandleCsvError, this, std::cref(title), std::cref(text)));
    } else {
        TextFilePreviewDialog dialog(this, title);
        if (format == ReferenceFormat::PlainText) {
            dialog.ShowText(text);
        } else {
            dialog.ShowCode(text, SyntaxHighlighter::GetReferenceSyntax(format));
        }
        dialog.ShowModal();
    }
}

void MainFrame::HandleCsvError(const wxString& title, const wxString& text, const CsvError& error) {
    if (error.code == CsvError::Code::InvalidSyntax) {
        wxMessageBox(
            wxString::Format(_("CSV parsing failed at record %zu. Showing the original text."), error.recordNumber),
            _("Cannot Preview Table"), wxOK | wxICON_INFORMATION, this);
    } else {
        wxMessageBox(_("This table exceeds the display limit (256 columns, 10,000 rows, or 200,000 cells). "
                       "Showing the original text."),
                     _("Table Too Large"), wxOK | wxICON_INFORMATION, this);
    }

    TextFilePreviewDialog textDialog(this, title);
    textDialog.ShowText(text);
    textDialog.ShowModal();
}

FileManagerTreePanel* MainFrame::CreateFileBrowserPanel(bool showMetadataColumns, bool showHiddenFiles,
                                                        int fileTypeSelection) {
    return new FileManagerTreePanel(
        m_mainSplitter, m_fileManager,
        {.onFileOpened = std::bind_front(&MainFrame::HandleOpenFile, this),
         .onDirectoryChanged = std::bind_front(&MainFrame::HandleFileTreeBrowserDirectoryChanged, this),
         .onDirectoryListError = std::bind_front(&MainFrame::HandleFileTreeBrowserDirectoryListError, this),
         .onHomeRequested = std::bind_front(&MainFrame::HandleFileTreeBrowserHomeRequested, this),
         .onCloseRequested = std::bind_front(&MainFrame::HandleFileTreeBrowserCloseRequested, this),
         .selectNewFileName = std::bind_front(&MainFrame::HandleFileTreeBrowserSelectFileName, this),
         .onCreateFileError = std::bind_front(&MainFrame::HandleFileTreeBrowserCreateFileError, this),
         .selectNewFolderName = std::bind_front(&MainFrame::HandleFileTreeBrowserSelectFolderName, this),
         .onCreateFolderError = std::bind_front(&MainFrame::HandleFileTreeBrowserCreateFolderError, this),
         .onConfirmMoveToTrash = std::bind_front(&MainFrame::HandleFileTreeBrowserConfirmMoveToTrash, this),
         .onConfirmPermanentlyDelete = std::bind_front(&MainFrame::HandleFileTreeBrowserConfirmPermanentlyDelete, this),
         .onPathDeleted = std::bind_front(&MainFrame::HandleFileTreeBrowserPathDeleted, this),
         .onDeleteError = std::bind_front(&MainFrame::HandleFileTreeBrowserDeleteError, this),
         .onMoveError = std::bind_front(&MainFrame::HandleFileTreeBrowserMoveError, this),
         .onBeforeMove = std::bind_front(&MainFrame::HandleFileTreeBrowserBeforeMove, this),
         .onPathMoved = std::bind_front(&MainFrame::HandleFileTreeBrowserPathMoved, this),
         .onCopyError = std::bind_front(&MainFrame::HandleFileTreeBrowserCopyError, this),
         .onConfirmOverwrite = std::bind_front(&MainFrame::HandleFileTreeBrowserConfirmOverwrite, this),
         .onPathCopied = std::bind_front(&MainFrame::HandleFileTreeBrowserDestinationUpdated, this),
         .onRenameError = std::bind_front(&MainFrame::HandleFileTreeBrowserRenameError, this),
         .onJobStarted = std::bind_front(&MainFrame::HandleFileTreeBrowserJobStarted, this),
         .onJobProgress = std::bind_front(&MainFrame::HandleFileTreeBrowserJobProgress, this),
         .onJobCompleted = std::bind_front(&MainFrame::HandleFileTreeBrowserJobCompleted, this)},
        {{_("All files"), {FileManagerTreePanel::kFilterAllFiles}}, {_("Markdown"), {"md", "markdown"}}},
        {.viewMode = FileManagerTreePanel::ViewMode::FlatList,
         .showMetadataColumns = showMetadataColumns,
         .allowViewModeSwitch = false,
         .showHiddenFiles = showHiddenFiles,
         .fileTypeSelection = fileTypeSelection});
}

void MainFrame::HandleFileTreeBrowserDirectoryListError(const FileManagerTreePanel::DirectoryListError& error) {
    const wxString detail = wxString::FromUTF8(error.error.message().c_str());
    const wxString message = wxString::Format(_("Could not open directory \"%s\": %s"),
                                              error.directory.GetFullPath().c_str(), detail.c_str());
    wxMessageBox(message, _("Open Directory"), wxOK | wxICON_ERROR, this);
}

void MainFrame::HandleFileTreeBrowserHomeRequested() {
    m_fileBrowserPanel->ListDir(rottools::ResolveDefaultFileBrowserDirectory());
}

void MainFrame::HandleFileTreeBrowserCloseRequested() {
    HideFileBrowser();
}

std::optional<wxString> MainFrame::HandleFileTreeBrowserSelectFileName(const std::optional<wxString>& previousName) {
    wxTextEntryDialog dialog(this, _("Name for the new file:"), _("New File"), previousName.value_or(_("Untitled.md")));
    if (dialog.ShowModal() != wxID_OK) {
        return std::nullopt;
    }
    return dialog.GetValue();
}

void MainFrame::HandleFileTreeBrowserCreateFileError(const FileManagerTreePanel::CreateFileError& error) {
    const wxString detail = wxString::FromUTF8(error.error.message().c_str());
    const wxString message =
        wxString::Format(_("Could not create file \"%s\": %s"), error.name.c_str(), detail.c_str());
    wxMessageBox(message, _("New File"), wxOK | wxICON_ERROR, this);
}

std::optional<wxString> MainFrame::HandleFileTreeBrowserSelectFolderName(const std::optional<wxString>& previousName) {
    wxTextEntryDialog dialog(this, _("Name for the new folder:"), _("New Folder"),
                             previousName.value_or(_("New Folder")));
    if (dialog.ShowModal() != wxID_OK) {
        return std::nullopt;
    }
    return dialog.GetValue();
}

void MainFrame::HandleFileTreeBrowserCreateFolderError(const FileManagerTreePanel::CreateFolderError& error) {
    const wxString detail = wxString::FromUTF8(error.error.message().c_str());
    const wxString message =
        wxString::Format(_("Could not create folder \"%s\": %s"), error.name.c_str(), detail.c_str());
    wxMessageBox(message, _("New Folder"), wxOK | wxICON_ERROR, this);
}

bool MainFrame::HandleFileTreeBrowserConfirmMoveToTrash(const std::vector<FileManagerTreePanel::DeletePrompt>& paths) {
    const wxString trashName = FileManagerTreePanel::GetTrashName();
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

bool MainFrame::HandleFileTreeBrowserConfirmPermanentlyDelete(
    const std::vector<FileManagerTreePanel::DeletePrompt>& paths) {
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

bool MainFrame::ConfirmBrowserDelete(const std::vector<FileManagerTreePanel::DeletePrompt>& paths, wxString message,
                                     const wxString& action) {
    const bool affectsCurrentDocument =
        std::ranges::any_of(paths, [this](const auto& path) { return IsCurrentDocumentAffectedByDelete(path); });
    if (affectsCurrentDocument && m_markdownEditorPanel->HasUnsavedChanges()) {
        message += _("\n\nUnsaved changes in the open document will be lost.");
    }
    wxMessageDialog dialog(this, message, action, wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_WARNING);
    dialog.SetOKCancelLabels(action, wxGetStockLabel(wxID_CANCEL));
    return dialog.ShowModal() == wxID_OK;
}

bool MainFrame::IsCurrentDocumentAffectedByDelete(const FileManagerTreePanel::DeletePrompt& deleted) const {
    return IsSameFilePath(m_currentDocument, deleted.path) ||
           (deleted.isDirectory && IsFileWithinDirectory(m_currentDocument, deleted.path));
}

void MainFrame::HandleFileTreeBrowserPathDeleted(const FileManagerTreePanel::DeletePrompt& deleted) {
    if (IsCurrentDocumentAffectedByDelete(deleted)) {
        m_markdownEditorPanel->DiscardDocument();
    }
}

void MainFrame::HandleFileTreeBrowserDeleteError(const std::vector<FileManagerTreePanel::DeleteError>& errors,
                                                 FileManagerTreePanel::DeleteMode mode) {
    const bool trash = mode == FileManagerTreePanel::DeleteMode::Trash;
    const wxString trashName = FileManagerTreePanel::GetTrashName();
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

void MainFrame::HandleFileTreeBrowserMoveError(const std::vector<FileManagerTreePanel::MoveError>& errors) {
    wxString message = _("Could not move the following items:") + "\n\n";
    for (const auto& error : errors) {
        const wxString detail = wxString::FromUTF8(error.error.message().c_str());
        message += wxString::Format("%s: %s\n", error.path.GetFullPath().c_str(), detail.c_str());
    }
    wxMessageBox(message, _("Move Files"), wxOK | wxICON_ERROR, this);
}

void MainFrame::HandleFileTreeBrowserCopyError(const std::vector<FileManagerTreePanel::CopyError>& errors) {
    wxString message = _("Could not copy the following items:") + "\n\n";
    for (const auto& error : errors) {
        const wxString detail = wxString::FromUTF8(error.error.message().c_str());
        message += wxString::Format("%s: %s\n", error.path.GetFullPath().c_str(), detail.c_str());
    }
    wxMessageBox(message, _("Copy Files"), wxOK | wxICON_ERROR, this);
}

void MainFrame::HandleFileTreeBrowserRenameError(const FileManagerTreePanel::RenameError& error) {
    const wxString detail = wxString::FromUTF8(error.error.message().c_str());
    const wxString message = wxString::Format(_("Could not rename \"%s\" to \"%s\": %s"), error.oldName.c_str(),
                                              error.newName.c_str(), detail.c_str());
    wxMessageBox(message, _("Rename"), wxOK | wxICON_ERROR, this);
}

void MainFrame::HandleFileTreeBrowserJobStarted(AsyncFileManager::JobId jobId,
                                                AsyncFileManager::OperationKind operation) {
    if (!IsTransferOperation(operation)) {
        return;
    }
    m_activeTransferJobId = jobId;
    m_replaceEditorStatusOnPreviewReady = false;
    statusBar->SetStatusText(wxString::Format(_("%s..."), TransferActionLabel(operation).c_str()));
}

void MainFrame::HandleFileTreeBrowserJobProgress(const AsyncFileManager::TransferProgress& progress) {
    if (!IsTransferOperation(progress.operation) || progress.phase == AsyncFileManager::TransferPhase::Completed) {
        return;
    }
    m_activeTransferJobId = progress.jobId;
    m_replaceEditorStatusOnPreviewReady = false;
    statusBar->SetStatusText(FormatTransferProgress(progress));
}

void MainFrame::HandleFileTreeBrowserJobCompleted(const AsyncFileManagerResultEvent& event) {
    if (!IsTransferOperation(event.operation)) {
        return;
    }
    if (!m_activeTransferJobId || *m_activeTransferJobId != event.jobId) {
        return;
    }
    m_activeTransferJobId.reset();
    if (m_currentDocument.IsOk()) {
        statusBar->SetStatusText(m_currentDocument.GetFullPath());
    } else {
        statusBar->SetStatusText(wxString{});
    }
}

bool MainFrame::HandleFileTreeBrowserConfirmOverwrite(const FileManagerTreePanel::OverwritePrompt& prompt) {
    if (IsSameFilePath(m_currentDocument, prompt.destination) && m_markdownEditorPanel->HasUnsavedChanges()) {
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
    if (IsSameFilePath(m_currentDocument, destination) && !m_markdownEditorPanel->HasUnsavedChanges()) {
        m_markdownEditorPanel->OpenFile(destination);
    }
}

bool MainFrame::IsCurrentDocumentAffectedByMove(const FileManagerTreePanel::MovePrompt& moved) const {
    return IsSameFilePath(m_currentDocument, moved.path) ||
           (moved.isDirectory && IsFileWithinDirectory(m_currentDocument, moved.path));
}

bool MainFrame::HandleFileTreeBrowserBeforeMove(const std::vector<FileManagerTreePanel::MovePrompt>& paths) {
    const bool affectsCurrentDocument =
        std::ranges::any_of(paths, [this](const auto& path) { return IsCurrentDocumentAffectedByMove(path); });
    if (affectsCurrentDocument && m_markdownEditorPanel->HasUnsavedChanges()) {
        const bool rename = paths.front().isRename;
        const wxString message =
            rename ? _("The open document has unsaved changes. Save or close it before renaming it or its folder.")
                   : _("The open document has unsaved changes. Save or close it before moving it or its folder.");
        wxMessageBox(message, rename ? _("Rename") : _("Move Files"), wxOK | wxICON_WARNING, this);
        return false;
    }
    return true;
}

void MainFrame::HandleFileTreeBrowserPathMoved(const FileManagerTreePanel::MovePrompt& moved,
                                               const wxFileName& destination) {
    if (IsCurrentDocumentAffectedByMove(moved)) {
        wxFileName relocated = destination;
        if (moved.isDirectory) {
            // Preserve the document's path within the moved folder.
            const wxArrayString& directories = m_currentDocument.GetDirs();
            for (std::size_t index = moved.path.GetDirCount(); index < directories.size(); ++index) {
                relocated.AppendDir(directories[index]);
            }
            relocated.SetFullName(m_currentDocument.GetFullName());
        }
        // Clear the old path and watcher before opening: the source no longer
        // exists, so a normal OpenFile would prompt to recreate the removed file.
        m_markdownEditorPanel->DiscardDocument();
        m_markdownEditorPanel->OpenFile(relocated);
    } else {
        // A move can replace the open destination without moving its path.
        HandleFileTreeBrowserDestinationUpdated(destination);
    }
}

#ifdef __WXOSX__
void MainFrame::HandleMenuHighlight(wxMenuEvent& event) {
    if (event.GetMenuId() == wxID_NONE) {
        // Cocoa unhighlights keyboard shortcuts later, without a menu-close
        // event. Dismiss help instead of showing empty help over a newly opened
        // file's status. wxFrame preserves text changed since help was shown.
        MainFrameWx::DoGiveHelp(wxString{}, false);
        return;
    }
    event.Skip();
}
#endif

void MainFrame::HandleBookmarksMenuOpen(wxMenuEvent& event) {
    if (event.GetMenu() == m_bookmarksMenu && m_bookmarkStore) {
        m_bookmarkStore->Refresh();
    }
    event.Skip();
}

void MainFrame::HandleAddOrRemoveDirectoryBookmark(wxCommandEvent& event) {
    (void)event;
    if (m_bookmarkStore) {
        m_bookmarkStore->AddOrRemoveBookmark(BookmarkStore::Kind::Directory, m_fileBrowserPanel->GetCurrentDirectory());
    }
}

void MainFrame::HandleAddOrRemoveDocumentBookmark(wxCommandEvent& event) {
    (void)event;
    if (m_bookmarkStore) {
        m_bookmarkStore->AddOrRemoveBookmark(BookmarkStore::Kind::Document, m_currentDocument);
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
    updateCommand(m_bookmarkCurrentDocumentMenuItem, BookmarkStore::Kind::Document, m_currentDocument);
}

void MainFrame::HandleOpenBookmarkedDirectory(const wxFileName& directory) {
    ShowFileBrowser();
    if (!m_fileBrowserPanel->IsShowingDir(directory)) {
        m_fileBrowserPanel->ListDir(directory);
    }
}

void MainFrame::HandleOpenBookmarkedDocument(const wxFileName& document) {
    if (m_currentDocument.IsOk() && m_currentDocument.SameAs(document)) {
        m_markdownPreviewPanel->FocusContent();
        return;
    }
    HandleOpenFile(document);
}

void MainFrame::HandleFileTreeBrowserDirectoryChanged(const wxFileName& filePath) {
    const wxFileName nextDirectory = wxFileName::DirName(filePath.GetFullPath());
    if (!IsSameFilePath(m_browsedDirectory, nextDirectory) || m_fileBrowserWatcher == nullptr) {
        m_browsedDirectory = nextDirectory;
        RefreshBrowserWatcher();
    }
    UpdateBookmarkCommands();
}

void MainFrame::HandleFileTreeBrowserWatcherChange() {
    m_fileBrowserPanel->ReloadCurrentDir();
}

void MainFrame::RefreshBrowserWatcher() {
    m_fileBrowserWatcher.reset();
    if (m_browsedDirectory.IsOk() && m_browsedDirectory.DirExists()) {
        m_fileBrowserWatcher = std::make_unique<FsWatcher>(
            m_browsedDirectory, std::bind_front(&MainFrame::HandleFileTreeBrowserWatcherChange, this));
    }
}

void MainFrame::HandleMarkdownDocumentChanged(const MarkdownEditorPanel::DocumentChange& change) {
    m_currentDocument = change.filePath;
    toolBar->EnableTool(m_editTool->GetId(), true);

    if (change.filePath.IsOk()) {
        SetTitle(change.filePath.GetFullName() + " - " + kApplicationTitle);
    } else {
        SetTitle(_("Untitled") + wxString(" - ") + kApplicationTitle);
        statusBar->SetStatusText(wxString{});
        m_activeTransferJobId.reset();
        m_replaceEditorStatusOnPreviewReady = false;
    }

    if (change.reason == MarkdownEditorPanel::ChangeReason::Opened || change.diskEntryChanged) {
        // Explicit navigation and Save As follow/select the active file. Live
        // reloads deliberately leave the user's browsed directory alone.
        m_fileBrowserPanel->ShowFile(change.filePath);
    } else if (change.reason == MarkdownEditorPanel::ChangeReason::Saved) {
        m_fileBrowserPanel->RefreshFile(change.filePath);
    }

    UpdateBookmarkCommands();

    const bool isNewDocument = change.reason == MarkdownEditorPanel::ChangeReason::NewDocument;
    const ScrollBehavior scrollBehavior = change.reason == MarkdownEditorPanel::ChangeReason::Opened || isNewDocument
                                              ? ScrollBehavior::ResetToTop
                                              : ScrollBehavior::KeepPosition;
    m_markdownPreviewPanel->LoadMarkdown(change.text, change.filePath, GetPreviewOptions(scrollBehavior));
}

void MainFrame::HandleMarkdownEditorStatusChanged(const MarkdownEditorPanel::StatusMessage& message) {
    statusBar->SetStatusText(message.label);
    m_activeTransferJobId.reset();
    m_replaceEditorStatusOnPreviewReady = message.replaceOnPreviewReady;
}

MarkdownEditorPanel::SavePromptDecision MainFrame::HandleConfirmSaveBeforeDiscard(
    const MarkdownEditorPanel::SavePrompt& prompt) {
    const bool fileRemoved = prompt.reason == MarkdownEditorPanel::SavePromptReason::FileRemoved;
    const wxString documentName = prompt.filePath.IsOk() ? prompt.filePath.GetFullName() : wxString("Untitled");
    const wxString message = fileRemoved
                                 ? wxString("The file \"") + documentName +
                                       "\" was removed by another application.\n\nRecreate it before continuing?"
                                 : wxString("Save changes to \"") + documentName + "\" before continuing?";
    wxMessageDialog dialog(this, message, fileRemoved ? "File Removed" : "Unsaved Changes",
                           wxYES_NO | wxCANCEL | wxCANCEL_DEFAULT | wxICON_WARNING);
    dialog.SetYesNoCancelLabels(fileRemoved ? wxString("Recreate") : wxGetStockLabel(wxID_SAVE), "Don't Save",
                                wxGetStockLabel(wxID_CANCEL));

    switch (dialog.ShowModal()) {
        case wxID_YES:
            return MarkdownEditorPanel::SavePromptDecision::Save;
        case wxID_NO:
            return MarkdownEditorPanel::SavePromptDecision::Discard;
        default:
            return MarkdownEditorPanel::SavePromptDecision::Cancel;
    }
}

MarkdownEditorPanel::OverwritePromptDecision MainFrame::HandleConfirmOverwriteExternalChanges(
    const MarkdownEditorPanel::OverwritePromptMessage& prompt) {
    wxMessageDialog dialog(this, prompt.text, prompt.title, wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_WARNING);
    dialog.SetOKCancelLabels(prompt.actionLabel, wxGetStockLabel(wxID_CANCEL));
    return dialog.ShowModal() == wxID_OK ? MarkdownEditorPanel::OverwritePromptDecision::Proceed
                                         : MarkdownEditorPanel::OverwritePromptDecision::Cancel;
}

void MainFrame::HandleMarkdownEditorError(const MarkdownEditorPanel::ErrorMessage& message) {
    wxMessageBox(message.text, _("Error"), wxOK | wxICON_ERROR, this);
}

std::optional<wxFileName> MainFrame::HandleSelectOpenFile() {
    wxString defaultDirectory;
    if (m_currentDocument.IsOk()) {
        defaultDirectory = m_currentDocument.GetPath();
    } else {
        const wxFileName browsedDirectory = m_fileBrowserPanel->GetCurrentDirectory();
        if (browsedDirectory.IsOk()) {
            defaultDirectory = browsedDirectory.GetFullPath();
        }
    }
    wxFileDialog dialog(this, "Open File", defaultDirectory, {}, kOpenFileWildcard, wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dialog.ShowModal() != wxID_OK) {
        return std::nullopt;
    }

    return wxFileName(dialog.GetPath());
}

std::optional<wxFileName> MainFrame::HandleSelectSaveFile(const wxFileName& currentFile) {
    wxString defaultDirectory;
    if (currentFile.IsOk()) {
        defaultDirectory = currentFile.GetPath();
    } else {
        const wxFileName browsedDirectory = m_fileBrowserPanel->GetCurrentDirectory();
        if (browsedDirectory.IsOk()) {
            defaultDirectory = browsedDirectory.GetFullPath();
        }
    }
    const wxString defaultFileName = currentFile.IsOk() ? currentFile.GetFullName() : wxString{};
    wxFileDialog dialog(this, "Save Markdown File", defaultDirectory, defaultFileName, kMarkdownFileWildcard,
                        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dialog.ShowModal() != wxID_OK) {
        return std::nullopt;
    }

    return wxFileName(dialog.GetPath());
}

void MainFrame::HandleMarkdownReady(const MarkdownPreviewData& markdownPreviewData) {
    m_htmlSourcePanel->ShowHtml(markdownPreviewData.html);
    // Resolve the ordinary open-progress message, but do not erase a newer
    // save confirmation or external-change warning emitted by the editor.
    if (m_replaceEditorStatusOnPreviewReady) {
        statusBar->SetStatusText(markdownPreviewData.fileName.GetFullPath());
        m_replaceEditorStatusOnPreviewReady = false;
    }
}

void MainFrame::HandleMarkdownError(const wxString& error) {
    wxString message = error.IsEmpty() ? wxString("Error parsing markdown!") : error;
    wxMessageBox(message, "Error", wxICON_ERROR);
    const bool clearProgressStatus = m_replaceEditorStatusOnPreviewReady;
    m_replaceEditorStatusOnPreviewReady = false;
    if (clearProgressStatus) {
        statusBar->SetStatusText(wxString(""));
    }
}
