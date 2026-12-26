#pragma once

#include <wx/fdrepdlg.h>
#include <wx/filename.h>
#include <wx/splitter.h>
#include <wx/timer.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

#include "CsvEditor.h"
#include "FileManagerTreePanel.h"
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

    AsyncFileManager::Manager& m_fileManager;
    wxMenu* m_tableMenu = nullptr;
    wxMenuItem* m_viewFileBrowserDetailsMenuItem = nullptr;
    wxMenuItem* m_showFileBrowserDetailsMenuItem = nullptr;
#ifdef __WXOSX__
    wxMenuItem* m_macFileBrowserKeys = nullptr;
    wxMenuItem* m_windowsStyleFileBrowserKeys = nullptr;
#endif

    wxSplitterWindow* m_mainSplitter = nullptr;
    wxSplitterWindow* m_rightSplitter = nullptr;
    FileManagerTreePanel* m_fileBrowserPanel = nullptr;
    bool m_savedShowFileBrowserDetails = false;
    CsvEditor* m_csvEditor = nullptr;
    ScintillaTextEditorPanel* m_csvSourcePanel = nullptr;

    int m_fileBrowserWidth = 0;
    int m_editorWidth = 0;

    std::unique_ptr<FsWatcher> m_browserWatcher;
    std::unique_ptr<FsWatcher> m_documentWatcher;
    wxFileName m_watchedDirectory;
    std::optional<AsyncFileManager::JobId> m_activeTransferJobId;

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
    void HandleUpdateOpenMenuItem(wxUpdateUIEvent& event);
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

    [[nodiscard]] static bool HasActiveBrowserMutations();
    void SetShowFileBrowserDetails(bool showDetails);
    void PopulateViewFileBrowserDetailsMenu();
    void HandleViewFileBrowserDetails(wxCommandEvent& event);
    void HandleUpdateViewFileBrowserDetails(wxUpdateUIEvent& event);
    void PopulateShowFileBrowserDetailsMenu();
    void HandleShowFileBrowserDetails(wxCommandEvent& event);
    void HandleUpdateShowFileBrowserDetails(wxUpdateUIEvent& event);
#ifdef __WXOSX__
    void PopulateFileBrowserKeyboardLayoutMenu();
    void SetFileBrowserKeyboardLayout(bool macOsStyle);
    void HandleFileBrowserKeyboardLayout(wxCommandEvent& event);
#endif
    void PopulateDefaultFileBrowserDirectoryMenu();
    void HandleChooseDefaultFileBrowserDirectory(wxCommandEvent& event);
    void HandleResetDefaultFileBrowserDirectory(wxCommandEvent& event);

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

    FileManagerTreePanel* CreateFileBrowserPanel(bool showMetadataColumns = false, bool showHiddenFiles = false,
                                                 int fileTypeSelection = 0);
    void HandleFileTreeBrowserDirectoryListError(const FileManagerTreePanel::DirectoryListError& error);
    void HandleFileBrowserHomeRequested();
    void HandleFileBrowserCloseRequested();
    void HandleDirectoryChanged(const wxFileName& directory);
    void HandleBrowserWatcherChange();
    void HandleDocumentWatcherChange();
    std::optional<wxString> HandleSelectBrowserFileName(const std::optional<wxString>& previousName);
    void HandleBrowserCreateFileError(const FileManagerTreePanel::CreateFileError& error);
    std::optional<wxString> HandleSelectBrowserFolderName(const std::optional<wxString>& previousName);
    void HandleBrowserCreateFolderError(const FileManagerTreePanel::CreateFolderError& error);
    bool HandleConfirmBrowserMoveToTrash(const std::vector<FileManagerTreePanel::DeletePrompt>& paths);
    bool HandleConfirmBrowserPermanentlyDelete(const std::vector<FileManagerTreePanel::DeletePrompt>& paths);
    bool ConfirmBrowserDelete(const std::vector<FileManagerTreePanel::DeletePrompt>& paths, wxString message,
                              const wxString& action);
    void HandleBrowserPathDeleted(const FileManagerTreePanel::DeletePrompt& deleted);
    void HandleBrowserDeleteError(const std::vector<FileManagerTreePanel::DeleteError>& errors,
                                  FileManagerTreePanel::DeleteMode mode);
    void HandleFileTreeBrowserMoveError(const std::vector<FileManagerTreePanel::MoveError>& errors);
    void HandleFileTreeBrowserCopyError(const std::vector<FileManagerTreePanel::CopyError>& errors);
    void HandleFileTreeBrowserRenameError(const FileManagerTreePanel::RenameError& error);
    void HandleFileTreeBrowserJobStarted(AsyncFileManager::JobId jobId, AsyncFileManager::OperationKind operation);
    void HandleFileTreeBrowserJobProgress(const AsyncFileManager::TransferProgress& progress);
    void HandleFileTreeBrowserJobCompleted(const AsyncFileManagerResultEvent& event);
    bool HandleFileTreeBrowserConfirmOverwrite(const FileManagerTreePanel::OverwritePrompt& prompt);
    void HandleFileTreeBrowserDestinationUpdated(const wxFileName& destination);
    bool HandleFileTreeBrowserBeforeMove(const std::vector<FileManagerTreePanel::MovePrompt>& paths);
    void HandleFileTreeBrowserPathMoved(const FileManagerTreePanel::MovePrompt& moved, const wxFileName& destination);

    [[nodiscard]] bool IsCurrentDocumentAffectedByMove(const FileManagerTreePanel::MovePrompt& moved) const;
    [[nodiscard]] bool IsCurrentDocumentAffectedByDelete(const FileManagerTreePanel::DeletePrompt& deleted) const;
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
    explicit MainFrame(wxWindow* parent, AsyncFileManager::Manager& fileManager,
                       const wxFileName& initialDirectory = {});
    ~MainFrame() override;

    void HandleOpenFile(const wxFileName& filePath);
};
