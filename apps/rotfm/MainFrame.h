#pragma once

#include <wx/fdrepdlg.h>
#include <wx/filename.h>
#include <wx/frame.h>
#include <wx/splitter.h>
#include <wx/version.h>

#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <vector>

#include "AsyncFileManager.h"
#include "AsyncOperationBar.h"
#include "FileManagerTreePanel.h"
#include "FilePanePanel.h"

class wxCloseEvent;
class wxMenu;
class wxMenuEvent;
class wxMenuItem;
class wxStatusBar;

/**
 * Main application frame for ROT FM: Total Commander-inspired dual-pane file manager
 * backed by AsyncFileManager and FileManagerTreePanel.
 */
class MainFrame final : public wxFrame {
   public:
    explicit MainFrame(wxWindow* parent, const wxFileName& initialLeftDir = {}, const wxFileName& initialRightDir = {});
    ~MainFrame() override;

    static void ApplyConfiguredAppearance();
    void OpenPathInActivePane(const wxFileName& path);

   private:
    enum class PaneSide {
        Left,
        Right,
    };

    struct TrackedJobInfo {
        AsyncFileManager::OperationKind operation = AsyncFileManager::OperationKind::Copy;
        PaneSide originPane = PaneSide::Left;
        bool refreshBothPanes = false;
        bool started = false;
        wxString selectNameOnOrigin;
        wxString summaryText;
    };

    AsyncFileManager::Manager m_fileManager;
    std::shared_ptr<FileManagerTreePanel::SharedClipboard> m_sharedClipboard;

    wxMenu* m_settingsMenu = nullptr;
    wxMenuItem* m_renameMenuItem = nullptr;
    wxMenuItem* m_macFileBrowserKeys = nullptr;
    wxMenuItem* m_windowsStyleFileBrowserKeys = nullptr;

    wxSplitterWindow* m_paneSplitter = nullptr;
    FilePanePanel* m_leftPane = nullptr;
    FilePanePanel* m_rightPane = nullptr;
    AsyncOperationBar* m_operationBar = nullptr;
    wxStatusBar* m_statusBar = nullptr;

    PaneSide m_activeSide = PaneSide::Left;
    bool m_showMetadataColumns = true;
    bool m_showCreatedColumn = true;
    bool m_showAttributesColumn = false;
    bool m_showHiddenFiles = false;

    AsyncFileManager::JobId m_listVolumesJobId = 0;
    std::map<AsyncFileManager::JobId, TrackedJobInfo> m_trackedJobs;
    std::deque<std::filesystem::path> m_pendingSizeScanDirs;

    wxFindReplaceData m_findData{wxFR_DOWN};
    wxFindReplaceDialog* m_findDialog = nullptr;

    void BuildMenuBar();
    [[nodiscard]] wxPanel* BuildFunctionKeyBar(wxWindow* parent);
    void PopulateFileBrowserKeyboardLayoutMenu();
    void SetFileBrowserKeyboardLayout(bool macOsStyle);
    void PopulateDefaultDirectoryMenu();

    [[nodiscard]] FilePanePanel* GetActivePane() const;
    [[nodiscard]] FilePanePanel* GetInactivePane() const;
    [[nodiscard]] FilePanePanel* GetPane(PaneSide side) const;
    void SetActivePane(PaneSide side, bool focusList = false);
    void SwitchActivePane();

    void RefreshVolumes();
    void RegisterTrackedJob(AsyncFileManager::JobId jobId, AsyncFileManager::OperationKind operation,
                            PaneSide originPane, bool refreshBothPanes, const wxString& selectName = wxEmptyString,
                            const wxString& summaryText = wxEmptyString);
    void SyncOperationBarQueueCount();
    [[nodiscard]] bool HasActiveMutationJob() const;
    [[nodiscard]] bool IsInlineEditingActive() const;
    void UpdateWatcherSuppressionState();
    void StartNextQueuedFolderSizeScan();
    void RefreshAllPanesClipboardDimming();
    void RefreshFrameAppearance();
    static void BroadcastClipboardDimmingRefresh();

    void PreviewFile(const wxFileName& path);
    void OpenItemInSystemOrPane(const wxFileName& path);
    void StartCopyOrMoveAcrossPanes(bool isMove);
    void StartCalculateFolderSizes(const std::vector<wxFileName>& directories);
    void ShowDetailsForPath(const wxFileName& path);
    void ApplyDetailColumnSettingsToPanes();
    void UpdateWindowTitle();
    void UpdateStatusBar();

    void HandlePaneAsyncJobSubmitted(PaneSide side, AsyncFileManager::JobId jobId,
                                     AsyncFileManager::OperationKind operation, const wxString& selectName);
    void HandleTogglePauseJob(AsyncFileManager::JobId jobId, bool currentlyPaused);
    void HandleCancelJob(AsyncFileManager::JobId jobId);

    void HandleAsyncJobStarted(AsyncFileManagerJobEvent& event);
    void HandleAsyncJobProgress(AsyncFileManagerProgressEvent& event);
    void HandleAsyncJobPrompt(AsyncFileManagerPromptEvent& event);
    void HandleAsyncJobCompleted(AsyncFileManagerResultEvent& event);

    void HandleViewFileAction(wxCommandEvent& event);
    void HandleOpenAction(wxCommandEvent& event);
    void HandleCopyAcrossAction(wxCommandEvent& event);
    void HandleMoveAcrossAction(wxCommandEvent& event);
    void HandleNewFolderAction(wxCommandEvent& event);
    void HandleNewFileAction(wxCommandEvent& event);
    void HandleRenameAction(wxCommandEvent& event);
    void HandleTrashAction(wxCommandEvent& event);
    void HandlePermanentDeleteAction(wxCommandEvent& event);
    void HandleCalculateSizeAction(wxCommandEvent& event);
    void HandlePropertiesAction(wxCommandEvent& event);
    void HandleRefreshAllAction(wxCommandEvent& event);
    void HandleSwitchPaneAction(wxCommandEvent& event);
    void HandleSwapPanesAction(wxCommandEvent& event);
    void HandleMatchTargetToSourceAction(wxCommandEvent& event);
    void HandlePauseResumeMenuAction(wxCommandEvent& event);
    void HandleCancelOperationMenuAction(wxCommandEvent& event);

    void HandleNewWindowMenuItemClick(wxCommandEvent& event);
    void HandleCloseMenuItemClick(wxCommandEvent& event);
    void HandleAboutMenuItemClick(wxCommandEvent& event);

    void HandleCutMenuItemClick(wxCommandEvent& event);
    void HandleCopyClipboardMenuItemClick(wxCommandEvent& event);
    void HandlePasteClipboardMenuItemClick(wxCommandEvent& event);
    void HandleSelectAllMenuItemClick(wxCommandEvent& event);
    void HandleFindMenuItemClick(wxCommandEvent& event);
    void HandleFindDialogFind(wxFindDialogEvent& event);
    void HandleFindDialogClose(wxFindDialogEvent& event);

    void HandleViewLayoutMenuItemClick(wxCommandEvent& event);
    void HandleExpandAllMenuItemClick(wxCommandEvent& event);
    void HandleCollapseAllMenuItemClick(wxCommandEvent& event);
    void HandleToggleMetadataColumnsClick(wxCommandEvent& event);
    void HandleToggleCreatedColumnClick(wxCommandEvent& event);
    void HandleToggleAttributesColumnClick(wxCommandEvent& event);
    void HandleToggleHiddenFilesClick(wxCommandEvent& event);
    void HandleSortFieldMenuItemClick(wxCommandEvent& event);
    void HandleSortDirectionMenuItemClick(wxCommandEvent& event);

    void HandleUpdateSelectionAction(wxUpdateUIEvent& event);
    void HandleUpdateCutMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateCopyMenuItem(wxUpdateUIEvent& event);
    void HandleUpdatePasteMenuItem(wxUpdateUIEvent& event);
    void HandleUpdateViewMenuItems(wxUpdateUIEvent& event);
    void HandleUpdateActiveJobMenuItems(wxUpdateUIEvent& event);

#if defined(wxMAJOR_VERSION) && ((wxMAJOR_VERSION > 3) || (wxMAJOR_VERSION == 3 && wxMINOR_VERSION >= 3))
    void HandleAppearanceMenuItemClick(wxCommandEvent& event);
    void HandleUpdateAppearanceMenuItem(wxUpdateUIEvent& event);
#endif
    void HandleFileBrowserKeyboardLayout(wxCommandEvent& event);
    void HandleChooseDefaultDirectory(wxCommandEvent& event);
    void HandleResetDefaultDirectory(wxCommandEvent& event);

    void HandleCloseWindow(wxCloseEvent& event);
    void HandleSystemColourChanged(wxSysColourChangedEvent& event);
#ifdef __WXOSX__
    void HandleMenuHighlight(wxMenuEvent& event);
#endif
};
