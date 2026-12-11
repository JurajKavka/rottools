#pragma once

#include <wx/fdrepdlg.h>
#include <wx/filename.h>
#include <wx/frame.h>
#include <wx/splitter.h>
#include <wx/timer.h>
#include <wx/version.h>

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "ChangedFilesPanel.h"
#include "DiffSplitPanel.h"
#include "GitRepository.h"

class FsWatcher;
class wxChoice;
class wxMenu;
class wxMenuEvent;
class wxMenuItem;
class wxStatusBar;
class wxToolBar;

/**
 * Main application frame for ROT Diff: left changed-files tree and right split diff view.
 */
class MainFrame final : public wxFrame {
   public:
    explicit MainFrame(wxWindow* parent, const wxFileName& initialDirectory = {});
    ~MainFrame() override;

    static void ApplyConfiguredAppearance();
    void OpenRepository(const wxFileName& directory);

   private:
    enum class SearchTarget {
        DiffView,
        FileTree,
    };

    wxMenu* m_fileMenu = nullptr;
    wxMenu* m_editMenu = nullptr;
    wxMenu* m_viewMenu = nullptr;
    wxMenu* m_reviewMenu = nullptr;
    wxMenu* m_settingsMenu = nullptr;
    wxMenu* m_helpMenu = nullptr;
    wxMenuItem* m_toggleSidebarMenuItem = nullptr;
    wxMenuItem* m_treeViewMenuItem = nullptr;
    wxMenuItem* m_flatViewMenuItem = nullptr;
    wxMenuItem* m_scopeAllMenuItem = nullptr;
    wxMenuItem* m_scopeUnstagedMenuItem = nullptr;
    wxMenuItem* m_scopeStagedMenuItem = nullptr;
    wxMenuItem* m_wordWrapMenuItem = nullptr;
    wxMenuItem* m_macFileBrowserKeys = nullptr;
    wxMenuItem* m_windowsStyleFileBrowserKeys = nullptr;

    wxToolBar* m_toolBar = nullptr;
    wxChoice* m_scopeChoice = nullptr;
    wxStatusBar* m_statusBar = nullptr;

    wxSplitterWindow* m_mainSplitter = nullptr;
    ChangedFilesPanel* m_changedFilesPanel = nullptr;
    DiffSplitPanel* m_diffSplitPanel = nullptr;

    int m_sidebarWidth = 280;
    wxFileName m_requestedDirectory;
    GitRepoInfo m_repoInfo;
    CompareScope m_compareScope = CompareScope::AllChanges;
    FileTreeViewPanel::LayoutMode m_treeLayout = FileTreeViewPanel::LayoutMode::Tree;
    std::vector<GitChangedFile> m_changedFiles;
    std::optional<std::string> m_selectedFilePath;
    std::set<std::string> m_reviewedPaths;

    std::unique_ptr<FsWatcher> m_gitMetaWatcher;
    std::unique_ptr<FsWatcher> m_selectedFileWatcher;
    wxTimer m_refreshTimer;
    bool m_suppressScopeChoiceEvent = false;

    wxFindReplaceData m_findData{wxFR_DOWN};
    wxFindReplaceData m_treeFindData{wxFR_DOWN};
    wxFindReplaceDialog* m_findDialog = nullptr;
    SearchTarget m_searchTarget = SearchTarget::DiffView;

    void BuildMenuBar();
    void BuildToolBar();
    void PopulateFileBrowserKeyboardLayoutMenu();
    void SetFileBrowserKeyboardLayout(bool macOsStyle);

    void RefreshRepository(bool reloadSelectedFile = true);
    void PopulateChangedFilesTree(const std::optional<std::string>& preferredSelection);
    void LoadSelectedFileDiff();
    void UpdateSelectedFileWatcher();
    void UpdateGitMetaWatcher();
    void UpdateWindowTitle();
    void UpdateStatusBar();
    void ScheduleRefresh();

    [[nodiscard]] const GitChangedFile* FindChangedFileByPath(const std::string& path) const;
    [[nodiscard]] std::optional<std::string> GetRelativeFilePath(int offset) const;
    void SelectRelativeFile(int offset);

    void HandleOpenRepoMenuItemClick(wxCommandEvent& event);
    void HandleNewWindowMenuItemClick(wxCommandEvent& event);
    void HandleRefreshMenuItemClick(wxCommandEvent& event);
    void HandleOpenExternalMenuItemClick(wxCommandEvent& event);
    void HandleCloseMenuItemClick(wxCommandEvent& event);
    void HandleAboutMenuItemClick(wxCommandEvent& event);

    void HandleCopyMenuItemClick(wxCommandEvent& event);
    void HandleSelectAllMenuItemClick(wxCommandEvent& event);
    void HandleFindMenuItemClick(wxCommandEvent& event);
    void HandleUpdateCopyMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateSelectAllMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateFindMenuItem(wxUpdateUIEvent& event);

    void HandleFindDialogFind(wxFindDialogEvent& event);
    void HandleFindDialogClose(wxFindDialogEvent& event);

    void HandleToggleSidebarMenuItemClick(wxCommandEvent& event);
    void HandleTreeViewMenuItemClick(wxCommandEvent& event);
    void HandleFlatViewMenuItemClick(wxCommandEvent& event);
    void HandleExpandAllMenuItemClick(wxCommandEvent& event);
    void HandleCollapseAllMenuItemClick(wxCommandEvent& event);
    void HandleScopeMenuItemClick(wxCommandEvent& event);
    void HandleScopeChoiceChanged(wxCommandEvent& event);
    void SetCompareScope(CompareScope scope);
    void HandleWordWrapMenuItemClick(wxCommandEvent& event);

    void HandleNextChangeMenuItemClick(wxCommandEvent& event);
    void HandlePreviousChangeMenuItemClick(wxCommandEvent& event);
    void HandleNextFileMenuItemClick(wxCommandEvent& event);
    void HandlePreviousFileMenuItemClick(wxCommandEvent& event);
    void HandleToggleReviewedMenuItemClick(wxCommandEvent& event);
    void HandleClearReviewedMenuItemClick(wxCommandEvent& event);
    void HandleUpdateChangeNavMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateFileNavMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateSelectedFileMenuItem(wxUpdateUIEvent& event);

    void HandleFontMenuItemClick(wxCommandEvent& event);
#if defined(wxMAJOR_VERSION) && ((wxMAJOR_VERSION > 3) || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION >= 3))
    void HandleAppearanceMenuItemClick(wxCommandEvent& event);
    void HandleUpdateAppearanceMenuItem(wxUpdateUIEvent& event);
#endif
    void HandleFileBrowserKeyboardLayout(wxCommandEvent& event);

    void HandleChangedFileSelected(const std::string& path);
    void HandleChangedFileActivated(const std::string& path);
    void HandleToggleReviewedForPaths(const std::vector<std::string>& paths);
    void HandleOpenExternalFileRequested(const std::string& path);
    void HandleChangedFilesLayoutChanged(FileTreeViewPanel::LayoutMode layout);
    void HandleChangedFilesCloseRequested();
    void HandleDiffStatsChanged(const DiffSplitPanel::Stats& stats);

    void HandleRefreshTimer(wxTimerEvent& event);
    void HandleFrameActivate(wxActivateEvent& event);
    void HandleSystemColourChanged(wxSysColourChangedEvent& event);
#ifdef __WXOSX__
    void HandleMenuHighlight(wxMenuEvent& event);
#endif
};
