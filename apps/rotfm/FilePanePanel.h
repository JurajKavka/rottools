#pragma once

#include <wx/filename.h>
#include <wx/panel.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "AsyncFileManager.h"
#include "FileManagerTreePanel.h"

class FsWatcher;
class wxButton;
class wxChoice;
class wxStaticText;
class wxTextCtrl;

/**
 * One side (Left or Right) of ROT FM's dual-pane Total Commander layout.
 * Combines volume selector, editable path bar, List/Tree switcher, FileManagerTreePanel,
 * asynchronous volume free-space query, FsWatcher auto-reload, and selection summary footer.
 */
class FilePanePanel final : public wxPanel {
   public:
    struct Callbacks {
        std::function<void()> onPaneActivated;
        std::function<void()> onSwitchPaneRequested;
        std::function<void(const wxFileName&)> onDirectoryChanged;
        std::function<void()> onSelectionChanged;
        std::function<void()> onClipboardChanged;
        std::function<void(const wxFileName&)> onFileOpened;
        std::function<void(const wxFileName&)> onPreviewFileRequested;
        std::function<void(const std::vector<wxFileName>&)> onCalculateSizeRequested;
        std::function<void(const wxFileName&)> onPropertiesRequested;
        std::function<void(AsyncFileManager::JobId, AsyncFileManager::OperationKind, const wxString& selectNameOnDone)>
            onAsyncJobSubmitted;
    };

    FilePanePanel(wxWindow* parent, wxString paneName, AsyncFileManager::Manager& manager,
                  wxEvtHandler* operationEventTarget,
                  std::shared_ptr<FileManagerTreePanel::SharedClipboard> sharedClipboard, Callbacks callbacks);
    ~FilePanePanel() override;

    void SetActivePaneVisual(bool active);
    [[nodiscard]] bool IsActivePaneVisual() const;

    void SetVolumes(const std::vector<AsyncFileManager::VolumeInfo>& volumes);
    void SetWatcherSuppressed(bool suppressed);

    void NavigateToDirectory(const wxFileName& directory, const std::optional<wxString>& selectName = std::nullopt);
    void ReloadPane(const std::optional<wxString>& selectName = std::nullopt);
    void RefreshAppearance();
    void FocusFileList();

    void SetLayoutMode(FileTreeViewPanel::LayoutMode mode);
    [[nodiscard]] FileTreeViewPanel::LayoutMode GetLayoutMode() const;

    [[nodiscard]] wxFileName GetCurrentDirectory() const;
    [[nodiscard]] FileManagerTreePanel* GetTreePanel() const;

   private:
    wxString m_paneName;
    AsyncFileManager::Manager& m_manager;
    Callbacks m_callbacks;
    bool m_isActive = false;
    bool m_watcherSuppressed = false;
    bool m_pendingWatcherReload = false;
    bool m_suppressVolumeChoiceEvent = false;
    bool m_suppressLayoutChoiceEvent = false;

    wxStaticText* m_paneTitleLabel = nullptr;
    wxChoice* m_volumeChoice = nullptr;
    wxButton* m_upButton = nullptr;
    wxButton* m_homeButton = nullptr;
    wxChoice* m_layoutChoice = nullptr;
    wxTextCtrl* m_pathTextCtrl = nullptr;
    wxButton* m_browseDirButton = nullptr;
    wxButton* m_refreshButton = nullptr;
    FileManagerTreePanel* m_treePanel = nullptr;
    wxStaticText* m_selectionStatsLabel = nullptr;
    wxStaticText* m_volumeStatsLabel = nullptr;

    std::vector<AsyncFileManager::VolumeInfo> m_volumes;
    AsyncFileManager::JobId m_volumeQueryJobId = 0;
    wxFileName m_watchedDirectory;
    std::unique_ptr<FsWatcher> m_dirWatcher;

    void UpdateActiveHeaderStyling();
    void UpdateSelectionStatsFooter();
    void SyncVolumeSelectionWithCurrentDir();
    void SyncLayoutChoice();
    void StartVolumeQuery(const wxFileName& directory);
    void ResetDirectoryWatcher(const wxFileName& directory);

    std::optional<wxString> HandleSelectNewFolderName(const std::optional<wxString>& previousName);
    bool HandleConfirmMoveToTrash(const std::vector<FileManagerTreePanel::DeletePrompt>& paths);
    bool HandleConfirmPermanentlyDelete(const std::vector<FileManagerTreePanel::DeletePrompt>& paths);

    void HandleTreeDirectoryChanged(const wxFileName& directory);
    void HandleTreeSelectionSummaryChanged();
    void HandleTreeLayoutChanged(FileTreeViewPanel::LayoutMode layout);
    void HandleTreePaneFocused();
    void HandleChildControlFocus(wxFocusEvent& event);

    void HandleVolumeChoiceSelected(wxCommandEvent& event);
    void HandleLayoutChoiceSelected(wxCommandEvent& event);
    void HandleUpButtonClick(wxCommandEvent& event);
    void HandleHomeButtonClick(wxCommandEvent& event);
    void HandleBrowseButtonClick(wxCommandEvent& event);
    void HandleRefreshButtonClick(wxCommandEvent& event);
    void HandlePathTextEnter(wxCommandEvent& event);

    void HandleAsyncVolumeQueryCompleted(AsyncFileManagerResultEvent& event);
    void HandleWatcherDirectoryChanged();
};
