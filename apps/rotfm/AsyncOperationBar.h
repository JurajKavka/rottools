#pragma once

#include <wx/panel.h>

#include <cstddef>
#include <functional>

#include "AsyncFileManager.h"

class wxButton;
class wxGauge;
class wxStaticText;

/**
 * Native status and progress bar panel for AsyncFileManager jobs.
 * Displays progress percentage, throughput, ETA, current path, and Pause/Resume/Cancel controls.
 */
class AsyncOperationBar final : public wxPanel {
   public:
    struct Callbacks {
        std::function<void(AsyncFileManager::JobId jobId, bool currentlyPaused)> onTogglePause;
        std::function<void(AsyncFileManager::JobId jobId)> onCancelJob;
    };

    explicit AsyncOperationBar(wxWindow* parent, Callbacks callbacks = {});

    void ShowJobStarted(AsyncFileManager::JobId jobId, AsyncFileManager::OperationKind operation,
                        const wxString& summaryText);
    void UpdateJobProgress(const AsyncFileManager::TransferProgress& progress);
    void ShowJobCompleted(const AsyncFileManagerResultEvent& result);
    void SetPausedState(AsyncFileManager::JobId jobId, bool paused);
    void SetQueuedJobCount(std::size_t queuedCount);

    [[nodiscard]] bool HasActiveJob() const;
    [[nodiscard]] AsyncFileManager::JobId GetActiveJobId() const;
    [[nodiscard]] bool IsActiveJobPaused() const;

   private:
    Callbacks m_callbacks;
    wxStaticText* m_titleLabel = nullptr;
    wxStaticText* m_metricsLabel = nullptr;
    wxStaticText* m_pathLabel = nullptr;
    wxGauge* m_gauge = nullptr;
    wxButton* m_pauseResumeButton = nullptr;
    wxButton* m_cancelButton = nullptr;

    AsyncFileManager::JobId m_activeJobId = 0;
    AsyncFileManager::OperationKind m_activeOperation = AsyncFileManager::OperationKind::Copy;
    bool m_isPaused = false;
    std::size_t m_queuedCount = 0;

    [[nodiscard]] wxString FormatQueueSuffix() const;

    [[nodiscard]] static wxString DescribeOperation(AsyncFileManager::OperationKind operation);
    [[nodiscard]] static wxString DescribePhase(AsyncFileManager::TransferPhase phase);
    [[nodiscard]] static bool IsPausableOperation(AsyncFileManager::OperationKind operation);
    void UpdateControlsForActiveState();

    void HandlePauseResumeClick(wxCommandEvent& event);
    void HandleCancelClick(wxCommandEvent& event);
};
