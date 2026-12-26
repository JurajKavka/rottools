#pragma once

#include <wx/fdrepdlg.h>
#include <wx/font.h>
#include <wx/splitter.h>

#include <memory>
#include <optional>
#include <vector>

#include "BookmarkStore.h"
#include "CssThemes.h"
#include "FileManagerTreePanel.h"
#include "FsWatcher.h"
#include "MainFrameWx.h"
#include "MarkdownEditorPanel.h"
#include "MarkdownPreviewPanel.h"

// Forward declarations
struct CsvError;
class HtmlSourcePanel;

class MainFrame : public MainFrameWx {
   private:
    enum class SearchTarget {
        MarkdownPreview,
        MarkdownEditor,
        FileBrowser,
    };

    // Store a pointer to your custom panel
    AsyncFileManager::Manager& m_fileManager;
    MarkdownPreviewPanel* m_markdownPreviewPanel = nullptr;
    HtmlSourcePanel* m_htmlSourcePanel = nullptr;
    MarkdownEditorPanel* m_markdownEditorPanel = nullptr;
    FileManagerTreePanel* m_fileBrowserPanel = nullptr;
    wxMenuItem* m_viewFileBrowserDetailsMenuItem = nullptr;
    wxMenuItem* m_showFileBrowserDetailsMenuItem = nullptr;
    bool m_savedShowFileBrowserDetails = false;
    wxMenuItem* m_macFileBrowserKeys = nullptr;
    wxMenuItem* m_windowsStyleFileBrowserKeys = nullptr;
    std::unique_ptr<BookmarkStore> m_bookmarkStore;
    wxMenuItem* m_bookmarkCurrentDirectoryMenuItem = nullptr;
    wxMenuItem* m_bookmarkCurrentDocumentMenuItem = nullptr;
    std::vector<BookmarkStore::Bookmark> m_visibleBookmarks;
    std::vector<wxMenuItem*> m_dynamicBookmarkMenuItems;
    wxWindowID m_bookmarkMenuBaseId = wxID_ANY;
    wxFileName m_currentDocument;
    wxSplitterWindow* m_mainSplitter = nullptr;
    int m_fileBrowserWidth = 100;
    // Right of the always-visible preview it holds the source-views area
    wxSplitterWindow* m_rightSplitter = nullptr;
    int m_previewWidth = 0;
    // Divides the source area into HTML source and Markdown editor columns
    wxSplitterWindow* m_sourceSplitter = nullptr;
    int m_htmlSourceWidth = 0;
    // Watches the browsed directory so its list follows external changes. The
    // MarkdownEditorPanel owns the separate current-document watcher.
    std::unique_ptr<FsWatcher> m_fileBrowserWatcher;
    wxFileName m_browsedDirectory;
    // First of the CssThemeCount consecutive ids given to the Theme menu items
    wxWindowID m_themeMenuBaseId = wxID_ANY;
    // Index into cssThemes; the frame owns the theme, the preview panel does not
    int m_themeId = RotdownNotesMonoLight;
    /**
     * Whether the status bar currently shows transient editor progress. A
     * matching preview completion may replace it with the document path, while
     * newer save confirmations and external-change warnings remain visible.
     */
    bool m_replaceEditorStatusOnPreviewReady = false;
    std::optional<AsyncFileManager::JobId> m_activeTransferJobId;
    wxFindReplaceData m_findData{wxFR_DOWN};
    wxFindReplaceData m_browserFindData{wxFR_DOWN};
    wxFindReplaceDialog* m_findDialog = nullptr;
    SearchTarget m_searchTarget = SearchTarget::MarkdownPreview;
    bool m_findDialogIsReplace = false;

    void HandleNewWindowMenuItemClick(wxCommandEvent& event);
    void HandleNewFileMenuItemClick(wxCommandEvent& event);
    void HandleCloseWindow(wxCloseEvent& event);
    void HandleOpenFileMenuItemClick(wxCommandEvent& event);
    void HandleUpdateOpenMenuItem(wxUpdateUIEvent& event);
    void HandleEditToolClick(wxCommandEvent& event);
    void HandleSaveMenuItemClick(wxCommandEvent& event);
    void HandleSaveAsMenuItemClick(wxCommandEvent& event);
    void HandlePrintMenuItemClick(wxCommandEvent& event);
    void HandleUpdatePrintMenuItem(wxUpdateUIEvent& event);
    void HandleUndoMenuItemClick(wxCommandEvent& event);
    void HandleRedoMenuItemClick(wxCommandEvent& event);
    void HandleCopyMenuItemClick(wxCommandEvent& event);
    void HandleCutMenuItemClick(wxCommandEvent& event);
    void HandlePasteMenuItemClick(wxCommandEvent& event);
    void HandleFindMenuItemClick(wxCommandEvent& event);
    void HandleReplaceMenuItemClick(wxCommandEvent& event);
    void HandleFindDialogFind(wxFindDialogEvent& event);
    void HandleFindDialogReplace(wxFindDialogEvent& event);
    void HandleFindDialogReplaceAll(wxFindDialogEvent& event);
    void HandleFindDialogClose(wxFindDialogEvent& event);
    [[nodiscard]] std::optional<SearchTarget> GetFocusedSearchTarget() const;
    void ShowFindDialog(bool replace);
    void ShowFileBrowserFindDialog();
    void ShowMarkdownEditorFindDialog(bool replace);
    void ShowMarkdownPreviewFindDialog();
    void OpenFindDialog(SearchTarget target, bool replace, wxFindReplaceData& findData, const wxString& title);
    void HandleUpdateUndoMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateRedoMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateCopyMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateCutMenuItem(wxUpdateUIEvent& event);
    void HandleUpdatePasteMenuItem(wxUpdateUIEvent& event);
#ifdef __WXOSX__
    void HandleMenuHighlight(wxMenuEvent& event);
#endif
    void HandleUpdateFindMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateReplaceMenuItem(wxUpdateUIEvent& event);
    void HandleSoloMarkdownPreviewPanelMenuItemClick(wxCommandEvent& event);
    void HandleToggleFileTreeBrowserMenuItemClick(wxCommandEvent& event);
    void HandleToggleHtmlSourcePanelMenuItemClick(wxCommandEvent& event);
    void HandleToggleMarkdownEditorPanelMenuItemClick(wxCommandEvent& event);
    void HandleWordWrapMenuItemClick(wxCommandEvent& event);
    void HandleFontMenuItemClick(wxCommandEvent& event);
    void PopulateViewFileBrowserDetailsMenu();
    void PopulateShowFileBrowserDetailsMenu();
    [[nodiscard]] static bool HasActiveBrowserMutations();
    void SetShowFileBrowserDetails(bool showDetails);
    void HandleViewFileBrowserDetails(wxCommandEvent& event);
    void HandleUpdateViewFileBrowserDetails(wxUpdateUIEvent& event);
    void HandleShowFileBrowserDetails(wxCommandEvent& event);
    void HandleUpdateShowFileBrowserDetails(wxUpdateUIEvent& event);
    void PopulateFileBrowserKeyboardLayoutMenu();
    void SetFileBrowserKeyboardLayout(bool macOsStyle);
    void HandleFileBrowserKeyboardLayout(wxCommandEvent& event);
    void PopulateDefaultFileBrowserDirectoryMenu();
    void HandleChooseDefaultFileBrowserDirectory(wxCommandEvent& event);
    void HandleResetDefaultFileBrowserDirectory(wxCommandEvent& event);
    void PopulatePrintLayoutMenu();
    void HandleDefaultPrintLayoutMenuItemClick(wxCommandEvent& event);
    void HandleCopyEnglishReviewPromptMenuItemClick(wxCommandEvent& event);
    void HandleUpdateCopyEnglishReviewPromptMenuItem(wxUpdateUIEvent& event);
    void HandleAboutMenuItemClick(wxCommandEvent& event);
    void HandleHtmlSourcePanelClose();
    void HandleMarkdownEditorPanelClose();
    void HideFileBrowser();
    void ShowFileBrowser();
    void ApplySourcePanelVisibility(wxWindow* focusedWindowBeforeChange = nullptr);
    void PopulateThemeMenu();
    void HandleThemeMenuItemClick(wxCommandEvent& event);
    void HandleBookmarksMenuOpen(wxMenuEvent& event);
    void HandleAddOrRemoveDirectoryBookmark(wxCommandEvent& event);
    void HandleAddOrRemoveDocumentBookmark(wxCommandEvent& event);
    void HandleOpenBookmark(wxCommandEvent& event);
    void HandleBookmarksChanged(const std::vector<BookmarkStore::Bookmark>& bookmarks);
    void RebuildBookmarksMenu(const std::vector<BookmarkStore::Bookmark>& bookmarks);
    void UpdateBookmarkCommands();
    MarkdownPreviewOptions GetPreviewOptions(ScrollBehavior scrollBehavior = ScrollBehavior::ResetToTop) const;
    FileManagerTreePanel* CreateFileBrowserPanel(bool showMetadataColumns = false, bool showHiddenFiles = false,
                                                 int fileTypeSelection = 0);
    void HandleFileTreeBrowserDirectoryListError(const FileManagerTreePanel::DirectoryListError& error);
    void HandleFileTreeBrowserHomeRequested();
    void HandleFileTreeBrowserCloseRequested();
    std::optional<wxString> HandleFileTreeBrowserSelectFileName(const std::optional<wxString>& previousName);
    void HandleFileTreeBrowserCreateFileError(const FileManagerTreePanel::CreateFileError& error);
    std::optional<wxString> HandleFileTreeBrowserSelectFolderName(const std::optional<wxString>& previousName);
    void HandleFileTreeBrowserCreateFolderError(const FileManagerTreePanel::CreateFolderError& error);
    bool HandleFileTreeBrowserConfirmMoveToTrash(const std::vector<FileManagerTreePanel::DeletePrompt>& paths);
    bool HandleFileTreeBrowserConfirmPermanentlyDelete(const std::vector<FileManagerTreePanel::DeletePrompt>& paths);
    bool ConfirmBrowserDelete(const std::vector<FileManagerTreePanel::DeletePrompt>& paths, wxString message,
                              const wxString& action);
    void HandleFileTreeBrowserPathDeleted(const FileManagerTreePanel::DeletePrompt& deleted);
    void HandleFileTreeBrowserDeleteError(const std::vector<FileManagerTreePanel::DeleteError>& errors,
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
    void HandleOpenBookmarkedDirectory(const wxFileName& directory);
    void HandleOpenBookmarkedDocument(const wxFileName& document);
    void HandleFileTreeBrowserDirectoryChanged(const wxFileName& filePath);
    void HandleFileTreeBrowserWatcherChange();
    void RefreshBrowserWatcher();

    void HandleMarkdownDocumentChanged(const MarkdownEditorPanel::DocumentChange& change);
    void HandleMarkdownEditorStatusChanged(const MarkdownEditorPanel::StatusMessage& message);
    MarkdownEditorPanel::SavePromptDecision HandleConfirmSaveBeforeDiscard(
        const MarkdownEditorPanel::SavePrompt& prompt);
    MarkdownEditorPanel::OverwritePromptDecision HandleConfirmOverwriteExternalChanges(
        const MarkdownEditorPanel::OverwritePromptMessage& prompt);
    void HandleMarkdownEditorError(const MarkdownEditorPanel::ErrorMessage& message);
    std::optional<wxFileName> HandleSelectOpenFile();
    void ShowReferenceText(const wxFileName& filePath);
    void HandleCsvError(const wxString& title, const wxString& text, const CsvError& error);
    std::optional<wxFileName> HandleSelectSaveFile(const wxFileName& currentFile);
    void HandleMarkdownReady(const MarkdownPreviewData& markdownPreviewData);
    void HandleMarkdownError(const wxString& error);

   public:
    explicit MainFrame(wxWindow* parent, AsyncFileManager::Manager& fileManager,
                       const wxFileName& initialDirectory = {});
    ~MainFrame();

    void HandleOpenFile(const wxFileName& filePath);
};
