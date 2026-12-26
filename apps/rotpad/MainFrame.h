#pragma once

#include <wx/fdrepdlg.h>
#include <wx/filename.h>
#include <wx/splitter.h>

#include <memory>
#include <optional>
#include <vector>

#include "FileManagerTreePanel.h"
#include "MainFrameWx.h"

class TextEditorPanel;
class FsWatcher;

class MainFrame final : public MainFrameWx {
   private:
    AsyncFileManager::Manager& m_fileManager;
    wxSplitterWindow* m_mainSplitter = nullptr;
    FileManagerTreePanel* m_fileBrowserPanel = nullptr;
    bool m_savedShowFileBrowserDetails = false;
    wxMenuItem* m_viewFileBrowserDetailsMenuItem = nullptr;
    wxMenuItem* m_showFileBrowserDetailsMenuItem = nullptr;
#ifdef __WXOSX__
    wxMenuItem* m_macFileBrowserKeys = nullptr;
    wxMenuItem* m_windowsStyleFileBrowserKeys = nullptr;
#endif
    TextEditorPanel* m_textEditorPanel = nullptr;
    int m_fileBrowserWidth = 0;
    wxFileName m_currentFile;
    wxString m_loadedText;
    std::unique_ptr<FsWatcher> m_browserWatcher;
    std::unique_ptr<FsWatcher> m_documentWatcher;
    wxFileName m_watchedDirectory;
    std::optional<AsyncFileManager::JobId> m_activeTransferJobId;
    wxFindReplaceData m_findData{wxFR_DOWN};
    wxFindReplaceData m_fileBrowserTreeFindData{wxFR_DOWN};
    wxFindReplaceDialog* m_findDialog = nullptr;
    bool m_findDialogIsReplace = false;
    bool m_findInFileBrowserTree = false;

    void HandleNewFileMenuItemClick(wxCommandEvent& event);
    void HandleNewWindowMenuItemClick(wxCommandEvent& event);
    void HandleCloseWindow(wxCloseEvent& event);
    void HandleCloseMenuItemClick(wxCommandEvent& event);
    void HandleAboutMenuItemClick(wxCommandEvent& event);
    void HandleOpenFileMenuItemClick(wxCommandEvent& event);
    void HandleUpdateOpenMenuItem(wxUpdateUIEvent& event);
    void HandleSaveMenuItemClick(wxCommandEvent& event);
    void HandleSaveAsMenuItemClick(wxCommandEvent& event);
    void HandlePrintMenuItemClick(wxCommandEvent& event);
    void HandleUndoMenuItemClick(wxCommandEvent& event);
    void HandleRedoMenuItemClick(wxCommandEvent& event);
    void HandleCopyMenuItemClick(wxCommandEvent& event);
    void HandleCutMenuItemClick(wxCommandEvent& event);
    void HandlePasteMenuItemClick(wxCommandEvent& event);
    void HandleUpdateUndoMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateRedoMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateCopyMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateCutMenuItem(wxUpdateUIEvent& event);
    void HandleUpdatePasteMenuItem(wxUpdateUIEvent& event);
    void HandleSelectAllMenuItemClick(wxCommandEvent& event);
    void HandleFindMenuItemClick(wxCommandEvent& event);
    void HandleReplaceMenuItemClick(wxCommandEvent& event);
    void HandleFindDialogFind(wxFindDialogEvent& event);
    void HandleFindDialogReplace(wxFindDialogEvent& event);
    void HandleFindDialogReplaceAll(wxFindDialogEvent& event);
    void HandleFindDialogClose(wxFindDialogEvent& event);
    void ShowFindDialog(bool replace);
    void ShowFileBrowserFindDialog();
    void ShowEditorFindDialog(bool replace);
    void HandleUpdateEditorMenuItem(wxUpdateUIEvent& event);
    void HandleEditorTextChanged(wxCommandEvent& event);
#ifdef __WXOSX__
    void HandleMenuHighlight(wxMenuEvent& event);
#endif
    void HandleToggleFileBrowserMenuItemClick(wxCommandEvent& event);
    FileManagerTreePanel* CreateFileBrowserPanel(bool showMetadataColumns = false, bool showHiddenFiles = false,
                                                 int fileTypeSelection = 0);
    void HandleFileTreeBrowserDirectoryListError(const FileManagerTreePanel::DirectoryListError& error);
    void HandleFileBrowserHomeRequested();
    void HandleFileBrowserCloseRequested();
    void HandleDirectoryChanged(const wxFileName& directory);
    void HandleBrowserWatcherChange();
    void HandleDocumentWatcherChange();
    void RefreshDocumentWatcher();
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
    void ShowFileBrowser();
    void HideFileBrowser();
    void ResetDocument();
    void UpdateDocumentTitle();
    [[nodiscard]] bool ConfirmSaveBeforeDiscard();
    [[nodiscard]] bool SaveDocument();
    [[nodiscard]] bool SaveDocumentAs();
    [[nodiscard]] bool ConfirmOverwriteExternalChanges(const wxFileName& filePath, bool recreationConfirmed);
    void HandleWordWrapMenuItemClick(wxCommandEvent& event);
    void HandleFontMenuItemClick(wxCommandEvent& event);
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
    void PopulatePrintLayoutMenu();
    void HandleDefaultPrintLayoutMenuItemClick(wxCommandEvent& event);
    bool SaveTextFile(const wxFileName& filePath, bool recreationConfirmed = false);

   public:
    explicit MainFrame(wxWindow* parent, AsyncFileManager::Manager& fileManager,
                       const wxFileName& initialDirectory = {});
    ~MainFrame() override;

    void HandleOpenTextFile(const wxFileName& filePath);
};
