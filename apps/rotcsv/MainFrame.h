#pragma once

#include <wx/fdrepdlg.h>
#include <wx/filename.h>
#include <wx/splitter.h>
#include <wx/timer.h>
#include <wx/windowid.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

#include "BookmarkStore.h"
#include "CsvEditor.h"
#include "FileBrowserTreePanel.h"
#include "MainFrameWx.h"
#include "ScintillaTextEditorPanel.h"

class FsWatcher;
class wxMenu;
class wxMenuEvent;
class wxMenuItem;

class MainFrame final : public MainFrameWx {
   private:
    enum class SearchTarget {
        CsvGrid,
        CsvSource,
        FileBrowser,
    };

    wxMenu* m_tableMenu = nullptr;
    wxWindowIDRef m_firstRowAsHeaderMenuId{wxWindow::NewControlId()};
    wxWindowIDRef m_insertRowAboveMenuId{wxWindow::NewControlId()};
    wxWindowIDRef m_insertRowBelowMenuId{wxWindow::NewControlId()};
    wxWindowIDRef m_deleteRowsMenuId{wxWindow::NewControlId()};
    wxWindowIDRef m_insertColLeftMenuId{wxWindow::NewControlId()};
    wxWindowIDRef m_insertColRightMenuId{wxWindow::NewControlId()};
    wxWindowIDRef m_deleteColsMenuId{wxWindow::NewControlId()};
    wxWindowIDRef m_autoSizeColsMenuId{wxWindow::NewControlId()};
    wxMenuItem* m_macFileBrowserKeys = nullptr;
    wxMenuItem* m_windowsStyleFileBrowserKeys = nullptr;
    std::unique_ptr<BookmarkStore> m_bookmarkStore;
    wxMenuItem* m_bookmarkCurrentDirectoryMenuItem = nullptr;
    wxMenuItem* m_bookmarkCurrentDocumentMenuItem = nullptr;
    std::vector<BookmarkStore::Bookmark> m_visibleBookmarks;
    std::vector<wxMenuItem*> m_dynamicBookmarkMenuItems;
    wxWindowID m_bookmarkMenuBaseId = wxID_ANY;

    wxSplitterWindow* m_mainSplitter = nullptr;
    wxSplitterWindow* m_rightSplitter = nullptr;
    FileBrowserTreePanel* m_fileBrowserPanel = nullptr;
    CsvEditor* m_csvEditor = nullptr;
    ScintillaTextEditorPanel* m_csvSourcePanel = nullptr;

    int m_fileBrowserWidth = 260;
    int m_editorWidth = 0;

    std::unique_ptr<FsWatcher> m_browserWatcher;
    std::unique_ptr<FsWatcher> m_documentWatcher;
    wxFileName m_watchedDirectory;

    wxFindReplaceData m_findData{wxFR_DOWN};
    wxFindReplaceData m_browserFindData{wxFR_DOWN};
    wxFindReplaceDialog* m_findDialog = nullptr;
    SearchTarget m_searchTarget = SearchTarget::CsvGrid;
    bool m_findDialogIsReplace = false;

    wxTimer m_sourceSyncTimer;
    bool m_syncingSourcePanel = false;
    bool m_syncingFromSource = false;
    bool m_sourcePanelNeedsRefresh = false;
    bool m_sourcePendingSync = false;
    bool m_sourceHasSyntaxError = false;
    std::size_t m_sourceSyntaxErrorRecord = 0;

    void ConfigureMenusAndToolbar();

    void HandleNewFileMenuItemClick(wxCommandEvent& event);
    void HandleNewWindowMenuItemClick(wxCommandEvent& event);
    void HandleCloseWindow(wxCloseEvent& event);
    void HandleCloseMenuItemClick(wxCommandEvent& event);
    void HandleAboutMenuItemClick(wxCommandEvent& event);
    void HandleOpenFileMenuItemClick(wxCommandEvent& event);
    void HandleOpenToolClick(wxCommandEvent& event);
    void HandleEditToolClick(wxCommandEvent& event);
    void HandleSaveMenuItemClick(wxCommandEvent& event);
    void HandleSaveAsMenuItemClick(wxCommandEvent& event);

    void HandleUndoMenuItemClick(wxCommandEvent& event);
    void HandleRedoMenuItemClick(wxCommandEvent& event);
    void HandleCopyMenuItemClick(wxCommandEvent& event);
    void HandleCutMenuItemClick(wxCommandEvent& event);
    void HandlePasteMenuItemClick(wxCommandEvent& event);
    void HandleSelectAllMenuItemClick(wxCommandEvent& event);
    void HandleFindMenuItemClick(wxCommandEvent& event);
    void HandleReplaceMenuItemClick(wxCommandEvent& event);
    void HandleFindDialogFind(wxFindDialogEvent& event);
    void HandleFindDialogReplace(wxFindDialogEvent& event);
    void HandleFindDialogReplaceAll(wxFindDialogEvent& event);
    void HandleFindDialogClose(wxFindDialogEvent& event);

    void HandleUpdateUndoMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateRedoMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateCopyMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateCutMenuItem(wxUpdateUIEvent& event);
    void HandleUpdatePasteMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateSelectAllMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateFindMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateReplaceMenuItem(wxUpdateUIEvent& event);

    void HandleFirstRowAsHeaderMenuItemClick(wxCommandEvent& event);
    void HandleInsertRowAboveMenuItemClick(wxCommandEvent& event);
    void HandleInsertRowBelowMenuItemClick(wxCommandEvent& event);
    void HandleDeleteRowsMenuItemClick(wxCommandEvent& event);
    void HandleInsertColumnLeftMenuItemClick(wxCommandEvent& event);
    void HandleInsertColumnRightMenuItemClick(wxCommandEvent& event);
    void HandleDeleteColumnsMenuItemClick(wxCommandEvent& event);
    void HandleAutoSizeColumnsMenuItemClick(wxCommandEvent& event);
    void HandleUpdateFirstRowAsHeaderMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateDeleteRowsMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateDeleteColumnsMenuItem(wxUpdateUIEvent& event);

    void HandleToggleFileBrowserMenuItemClick(wxCommandEvent& event);
    void HandleToggleCsvSourceMenuItemClick(wxCommandEvent& event);
    void HandleWordWrapMenuItemClick(wxCommandEvent& event);
    void HandleFontMenuItemClick(wxCommandEvent& event);
#ifdef __WXOSX__
    void HandleMenuHighlight(wxMenuEvent& event);
#endif

    void PopulateFileBrowserKeyboardLayoutMenu();
    void SetFileBrowserKeyboardLayout(bool macOsStyle);
    void HandleFileBrowserKeyboardLayout(wxCommandEvent& event);
    void PopulateDefaultFileBrowserDirectoryMenu();
    void HandleChooseDefaultFileBrowserDirectory(wxCommandEvent& event);
    void HandleResetDefaultFileBrowserDirectory(wxCommandEvent& event);

    void HandleBookmarksMenuOpen(wxMenuEvent& event);
    void HandleAddOrRemoveDirectoryBookmark(wxCommandEvent& event);
    void HandleAddOrRemoveDocumentBookmark(wxCommandEvent& event);
    void HandleOpenBookmark(wxCommandEvent& event);
    void HandleBookmarksChanged(const std::vector<BookmarkStore::Bookmark>& bookmarks);
    void RebuildBookmarksMenu(const std::vector<BookmarkStore::Bookmark>& bookmarks);
    void UpdateBookmarkCommands();
    void HandleOpenBookmarkedDirectory(const wxFileName& directory);
    void HandleOpenBookmarkedDocument(const wxFileName& document);

    void ShowFileBrowser();
    void HideFileBrowser();
    void ShowCsvSourcePanel(bool focusSource = false);
    void HideCsvSourcePanel();
    void HandleCsvSourceContextMenuOpening(wxMenu& menu);
    void HandleCsvSourceCloseMenuClick(wxCommandEvent& event);

    void HandleSourcePanelTextChanged(wxStyledTextEvent& event);
    void HandleSourceSyncTimer(wxTimerEvent& event);
    void FlushSourceSync();
    void ApplySourceToGrid();
    void SyncSourcePanelFromEditor(ScintillaTextEditorPanel::LoadBehavior loadBehavior);

    void HandleCsvDocumentChanged(const CsvEditor::DocumentChange& change);
    void HandleCsvStatusChanged(CsvEditor::Status status, const wxFileName& filePath);
    CsvEditor::SavePromptDecision HandleConfirmSaveBeforeDiscard(const CsvEditor::SavePrompt& prompt);
    CsvEditor::OverwritePromptDecision HandleConfirmOverwriteExternalChanges(const CsvEditor::OverwritePrompt& prompt);
    void HandleCsvError(const CsvEditor::ErrorInfo& error);
    void HandleDocumentWatchRequested(const wxFileName& filePath);
    std::optional<wxFileName> HandleSelectOpenFile();
    std::optional<wxFileName> HandleSelectSaveFile(const wxFileName& currentFile);
    void HandleFirstRowAsHeaderChanged(bool enabled);

    void HandleFileBrowserHomeRequested();
    void HandleFileBrowserCloseRequested();
    void HandleDirectoryChanged(const wxFileName& directory);
    void HandleBrowserWatcherChange();
    void HandleDocumentWatcherChange();
    void HandleBrowserCreateFileError(const FileBrowserTreePanel::CreateFileError& error);
    std::optional<wxString> HandleSelectBrowserFolderName(const std::optional<wxString>& previousName);
    void HandleBrowserCreateFolderError(const FileBrowserTreePanel::CreateFolderError& error);
    bool HandleConfirmBrowserMoveToTrash(const std::vector<FileBrowserTreePanel::DeletePrompt>& paths);
    bool HandleConfirmBrowserPermanentlyDelete(const std::vector<FileBrowserTreePanel::DeletePrompt>& paths);
    bool ConfirmBrowserDelete(const std::vector<FileBrowserTreePanel::DeletePrompt>& paths, wxString message,
                              const wxString& action);
    void HandleBrowserPathDeleted(const FileBrowserTreePanel::DeletePrompt& deleted);
    void HandleBrowserDeleteError(const std::vector<FileBrowserTreePanel::DeleteError>& errors,
                                  FileBrowserTreePanel::DeleteMode mode);
    void HandleFileTreeBrowserMoveError(const std::vector<FileBrowserTreePanel::MoveError>& errors);
    void HandleFileTreeBrowserCopyError(const std::vector<FileBrowserTreePanel::CopyError>& errors);
    void HandleFileTreeBrowserRenameError(const FileBrowserTreePanel::RenameError& error);
    bool HandleFileTreeBrowserConfirmOverwrite(const FileBrowserTreePanel::OverwritePrompt& prompt);
    void HandleFileTreeBrowserDestinationUpdated(const wxFileName& destination);
    bool HandleFileTreeBrowserBeforeMove(const std::vector<FileBrowserTreePanel::MovePrompt>& paths);
    void HandleFileTreeBrowserPathMoved(const FileBrowserTreePanel::MovePrompt& moved, const wxFileName& destination);

    [[nodiscard]] bool IsCurrentDocumentAffectedByMove(const FileBrowserTreePanel::MovePrompt& moved) const;
    [[nodiscard]] bool IsCurrentDocumentAffectedByDelete(const FileBrowserTreePanel::DeletePrompt& deleted) const;
    [[nodiscard]] bool HasAnyUnsavedChanges() const;
    [[nodiscard]] bool ConfirmSaveAllBeforeDiscard();
    [[nodiscard]] bool SaveDocument();
    [[nodiscard]] bool SaveDocumentAs();
    [[nodiscard]] bool SaveRawSourceDocument(bool choosePath, bool missingFileRecreationConfirmed = false);
    void UpdateDocumentTitle();

    [[nodiscard]] std::optional<SearchTarget> GetFocusedSearchTarget() const;
    void ShowFindDialog(bool replace);
    void OpenFindDialog(SearchTarget target, bool replace, wxFindReplaceData& findData, const wxString& title);

   public:
    explicit MainFrame(wxWindow* parent, const wxFileName& initialDirectory = {});
    ~MainFrame() override;

    void HandleOpenFile(const wxFileName& filePath);
};
