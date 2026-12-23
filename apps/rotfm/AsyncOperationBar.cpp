#include "AsyncOperationBar.h"

#include <wx/button.h>
#include <wx/gauge.h>
#include <wx/intl.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/statline.h>
#include <wx/stattext.h>

#include <algorithm>
#include <utility>

#include "FileManagerTreePanel.h"
#include "HelperFunctions.h"

namespace {

constexpr int kGaugeMax = 1000;

wxString FormatDurationSeconds(long long totalSeconds) {
    if (totalSeconds < 0) {
        totalSeconds = 0;
    }
    const long long hours = totalSeconds / 3600;
    const long long minutes = (totalSeconds % 3600) / 60;
    const long long seconds = totalSeconds % 60;
    if (hours > 0) {
        return wxString::Format("%lld:%02lld:%02lld", hours, minutes, seconds);
    }
    return wxString::Format("%02lld:%02lld", minutes, seconds);
}

}  // namespace

AsyncOperationBar::AsyncOperationBar(wxWindow* parent, Callbacks callbacks)
    : wxPanel(parent, wxID_ANY), m_callbacks(std::move(callbacks)) {
    auto* outerSizer = new wxBoxSizer(wxVERTICAL);
    outerSizer->Add(new wxStaticLine(this, wxID_ANY), 0, wxEXPAND);

    auto* contentSizer = new wxBoxSizer(wxHORIZONTAL);

    auto* leftColSizer = new wxBoxSizer(wxVERTICAL);
    auto* topRowSizer = new wxBoxSizer(wxHORIZONTAL);

    m_titleLabel = new wxStaticText(this, wxID_ANY, _("Ready — no active background operation"));
    wxFont boldFont = m_titleLabel->GetFont();
    boldFont.SetWeight(wxFONTWEIGHT_BOLD);
    m_titleLabel->SetFont(boldFont);

    m_metricsLabel = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_metricsLabel->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));

    topRowSizer->Add(m_titleLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    topRowSizer->AddStretchSpacer(1);
    topRowSizer->Add(m_metricsLabel, 0, wxALIGN_CENTER_VERTICAL);

    m_gauge = new wxGauge(this, wxID_ANY, kGaugeMax, wxDefaultPosition, wxSize(-1, FromDIP(14)), wxGA_HORIZONTAL);

    m_pathLabel = new wxStaticText(this, wxID_ANY, _("Idle"), wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
    m_pathLabel->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));

    leftColSizer->Add(topRowSizer, 0, wxEXPAND | wxBOTTOM, FromDIP(3));
    leftColSizer->Add(m_gauge, 0, wxEXPAND | wxBOTTOM, FromDIP(3));
    leftColSizer->Add(m_pathLabel, 0, wxEXPAND);

    auto* buttonsSizer = new wxBoxSizer(wxHORIZONTAL);
    m_pauseResumeButton = new wxButton(this, wxID_ANY, _("Pause"));
    m_cancelButton = new wxButton(this, wxID_ANY, _("Cancel"));
    buttonsSizer->Add(m_pauseResumeButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    buttonsSizer->Add(m_cancelButton, 0, wxALIGN_CENTER_VERTICAL);

    contentSizer->Add(leftColSizer, 1, wxEXPAND | wxRIGHT, FromDIP(10));
    contentSizer->Add(buttonsSizer, 0, wxALIGN_CENTER_VERTICAL);

    outerSizer->Add(contentSizer, 0, wxEXPAND | wxALL, FromDIP(6));
    SetSizer(outerSizer);

    m_pauseResumeButton->Bind(wxEVT_BUTTON, &AsyncOperationBar::HandlePauseResumeClick, this);
    m_cancelButton->Bind(wxEVT_BUTTON, &AsyncOperationBar::HandleCancelClick, this);

    UpdateControlsForActiveState();
}

wxString AsyncOperationBar::DescribeOperation(AsyncFileManager::OperationKind operation) {
    switch (operation) {
        case AsyncFileManager::OperationKind::Copy:
            return _("Copying");
        case AsyncFileManager::OperationKind::Move:
            return _("Moving");
        case AsyncFileManager::OperationKind::DeletePermanent:
            return _("Deleting permanently");
        case AsyncFileManager::OperationKind::Trash:
            return wxString::Format(_("Moving to %s"), FileManagerTreePanel::GetTrashName().c_str());
        case AsyncFileManager::OperationKind::CreateDirectory:
            return _("Creating folder");
        case AsyncFileManager::OperationKind::CreateFile:
            return _("Creating file");
        case AsyncFileManager::OperationKind::Rename:
            return _("Renaming");
        case AsyncFileManager::OperationKind::ScanTreeSize:
            return _("Calculating folder size");
        case AsyncFileManager::OperationKind::ListDirectory:
            return _("Listing directory");
        case AsyncFileManager::OperationKind::ListVolumes:
            return _("Listing volumes");
        case AsyncFileManager::OperationKind::QueryVolume:
            return _("Querying volume");
    }
    return _("Working");
}

wxString AsyncOperationBar::DescribePhase(AsyncFileManager::TransferPhase phase) {
    switch (phase) {
        case AsyncFileManager::TransferPhase::Queued:
            return _("Queued");
        case AsyncFileManager::TransferPhase::ScanningPreflight:
            return _("Scanning");
        case AsyncFileManager::TransferPhase::Running:
            return _("Running");
        case AsyncFileManager::TransferPhase::FlushingDevice:
            return _("Flushing device");
        case AsyncFileManager::TransferPhase::RemovingSource:
            return _("Cleaning source");
        case AsyncFileManager::TransferPhase::Paused:
            return _("Paused");
        case AsyncFileManager::TransferPhase::WaitingForPrompt:
            return _("Waiting for confirmation");
        case AsyncFileManager::TransferPhase::Completed:
            return _("Completed");
    }
    return wxEmptyString;
}

bool AsyncOperationBar::IsPausableOperation(AsyncFileManager::OperationKind operation) {
    return operation == AsyncFileManager::OperationKind::Copy || operation == AsyncFileManager::OperationKind::Move ||
           operation == AsyncFileManager::OperationKind::DeletePermanent ||
           operation == AsyncFileManager::OperationKind::Trash;
}

wxString AsyncOperationBar::FormatQueueSuffix() const {
    if (m_queuedCount == 0) {
        return wxEmptyString;
    }
    return wxString::Format(_("  (+%zu queued)"), m_queuedCount);
}

void AsyncOperationBar::ShowJobStarted(AsyncFileManager::JobId jobId, AsyncFileManager::OperationKind operation,
                                       const wxString& summaryText) {
    m_activeJobId = jobId;
    m_activeOperation = operation;
    m_isPaused = false;

    m_titleLabel->SetLabel(DescribeOperation(operation) + "..." + FormatQueueSuffix());
    m_metricsLabel->SetLabel(_("Starting..."));
    m_pathLabel->SetLabel(summaryText.IsEmpty() ? wxString(_("Preparing operation...")) : summaryText);
    m_gauge->SetValue(0);
    UpdateControlsForActiveState();
    Layout();
}

void AsyncOperationBar::UpdateJobProgress(const AsyncFileManager::TransferProgress& progress) {
    if (m_activeJobId != 0 && progress.jobId != m_activeJobId) {
        return;
    }
    m_activeJobId = progress.jobId;
    m_activeOperation = progress.operation;
    if (progress.phase == AsyncFileManager::TransferPhase::Paused) {
        m_isPaused = true;
    } else if (progress.phase == AsyncFileManager::TransferPhase::Running) {
        m_isPaused = false;
    }

    int permille = -1;
    if (progress.totalBytes > 0) {
        const double ratio = std::clamp(
            static_cast<double>(progress.totalBytesCompleted) / static_cast<double>(progress.totalBytes), 0.0, 1.0);
        permille = static_cast<int>(ratio * static_cast<double>(kGaugeMax));
    } else if (progress.totalItems > 0) {
        const double ratio = std::clamp(
            static_cast<double>(progress.itemsCompleted) / static_cast<double>(progress.totalItems), 0.0, 1.0);
        permille = static_cast<int>(ratio * static_cast<double>(kGaugeMax));
    }

    const wxString queueSuffix = FormatQueueSuffix();
    if (permille >= 0 && progress.phase != AsyncFileManager::TransferPhase::ScanningPreflight) {
        m_gauge->SetValue(permille);
        m_titleLabel->SetLabel(wxString::Format("%s — %s (%d%%)%s", DescribeOperation(progress.operation).c_str(),
                                                DescribePhase(progress.phase).c_str(), permille / 10,
                                                queueSuffix.c_str()));
    } else {
        m_gauge->Pulse();
        m_titleLabel->SetLabel(wxString::Format("%s — %s%s", DescribeOperation(progress.operation).c_str(),
                                                DescribePhase(progress.phase).c_str(), queueSuffix.c_str()));
    }

    wxString metrics;
    if (progress.totalBytes > 0) {
        metrics +=
            wxString::Format("%s / %s", FileManagerTreePanel::FormatByteSize(progress.totalBytesCompleted).c_str(),
                             FileManagerTreePanel::FormatByteSize(progress.totalBytes).c_str());
    } else if (progress.totalBytesCompleted > 0) {
        metrics += FileManagerTreePanel::FormatByteSize(progress.totalBytesCompleted);
    }

    if (progress.totalItems > 0) {
        if (!metrics.IsEmpty()) {
            metrics += wxString::FromUTF8("  •  ");
        }
        metrics += wxString::Format(_("%zu / %zu items"), progress.itemsCompleted, progress.totalItems);
    } else if (progress.itemsCompleted > 0) {
        if (!metrics.IsEmpty()) {
            metrics += wxString::FromUTF8("  •  ");
        }
        metrics += wxString::Format(_("%zu items"), progress.itemsCompleted);
    }

    if (progress.bytesPerSecond > 1.0) {
        if (!metrics.IsEmpty()) {
            metrics += wxString::FromUTF8("  •  ");
        }
        metrics += FileManagerTreePanel::FormatByteSize(static_cast<std::uintmax_t>(progress.bytesPerSecond)) + "/s";
    }

    if (progress.estimatedRemaining.has_value()) {
        if (!metrics.IsEmpty()) {
            metrics += wxString::FromUTF8("  •  ETA ");
        } else {
            metrics += "ETA ";
        }
        metrics += FormatDurationSeconds(progress.estimatedRemaining->count());
    }
    m_metricsLabel->SetLabel(metrics);

    wxString pathDisplay;
    if (!progress.currentSource.empty() && !progress.currentDestination.empty()) {
        pathDisplay =
            FromFilesystemPath(progress.currentSource) + " -> " + FromFilesystemPath(progress.currentDestination);
    } else if (!progress.currentSource.empty()) {
        pathDisplay = FromFilesystemPath(progress.currentSource);
    } else {
        pathDisplay = _("Processing...");
    }
    m_pathLabel->SetLabel(pathDisplay);

    UpdateControlsForActiveState();
    Layout();
}

void AsyncOperationBar::ShowJobCompleted(const AsyncFileManagerResultEvent& result) {
    if (m_activeJobId != 0 && result.jobId != m_activeJobId) {
        return;
    }

    m_activeJobId = 0;
    m_isPaused = false;

    const wxString opName = DescribeOperation(result.operation);
    switch (result.outcome) {
        case AsyncFileManager::JobOutcome::Completed: {
            m_gauge->SetValue(kGaugeMax);
            m_titleLabel->SetLabel(wxString::Format(_("Completed — %s"), opName.c_str()));
            if (result.treeSize.has_value()) {
                const auto& ts = *result.treeSize;
                m_metricsLabel->SetLabel(wxString::Format(_("%s (%zu files, %zu folders)"),
                                                          FileManagerTreePanel::FormatByteSize(ts.logicalBytes).c_str(),
                                                          ts.fileCount, ts.directoryCount));
                m_pathLabel->SetLabel(ts.roots.empty() ? wxString(_("Done")) : FromFilesystemPath(ts.roots.front()));
            } else {
                const std::size_t completedCount = static_cast<std::size_t>(std::ranges::count_if(
                    result.itemResults, [](const AsyncFileManager::ItemResult& item) { return item.Succeeded(); }));
                wxString summary = wxString::Format(_("%zu item(s)"), completedCount);
                if (result.bytesTransferred > 0) {
                    summary += "  •  " + FileManagerTreePanel::FormatByteSize(result.bytesTransferred);
                }
                m_metricsLabel->SetLabel(summary);
                m_pathLabel->SetLabel(_("Operation finished successfully."));
            }
            break;
        }
        case AsyncFileManager::JobOutcome::PartiallyCompleted: {
            m_gauge->SetValue(kGaugeMax);
            m_titleLabel->SetLabel(wxString::Format(_("Partially completed — %s"), opName.c_str()));
            const std::size_t okCount = static_cast<std::size_t>(std::ranges::count_if(
                result.itemResults, [](const AsyncFileManager::ItemResult& item) { return item.Succeeded(); }));
            const std::size_t skipCount = static_cast<std::size_t>(
                std::ranges::count_if(result.itemResults, [](const AsyncFileManager::ItemResult& item) {
                    return item.outcome == AsyncFileManager::ItemOutcome::Skipped;
                }));
            const std::size_t failCount = static_cast<std::size_t>(
                std::ranges::count_if(result.itemResults, [](const AsyncFileManager::ItemResult& item) {
                    return item.outcome == AsyncFileManager::ItemOutcome::Failed;
                }));
            m_metricsLabel->SetLabel(
                wxString::Format(_("%zu done, %zu skipped, %zu failed"), okCount, skipCount, failCount));
            m_pathLabel->SetLabel(result.diagnostic.empty() ? wxString(_("Some items were skipped or failed."))
                                                            : wxString::FromUTF8(result.diagnostic));
            break;
        }
        case AsyncFileManager::JobOutcome::Cancelled: {
            m_gauge->SetValue(0);
            m_titleLabel->SetLabel(wxString::Format(_("Cancelled — %s"), opName.c_str()));
            m_metricsLabel->SetLabel(wxEmptyString);
            m_pathLabel->SetLabel(_("Operation cancelled by user."));
            break;
        }
        case AsyncFileManager::JobOutcome::Failed: {
            m_gauge->SetValue(0);
            m_titleLabel->SetLabel(wxString::Format(_("Failed — %s"), opName.c_str()));
            m_metricsLabel->SetLabel(wxEmptyString);
            m_pathLabel->SetLabel(result.diagnostic.empty() ? wxString::FromUTF8(result.error.message())
                                                            : wxString::FromUTF8(result.diagnostic));
            break;
        }
    }

    UpdateControlsForActiveState();
    Layout();
}

void AsyncOperationBar::SetPausedState(AsyncFileManager::JobId jobId, bool paused) {
    if (m_activeJobId == 0 || m_activeJobId != jobId) {
        return;
    }
    m_isPaused = paused;
    UpdateControlsForActiveState();
}

void AsyncOperationBar::SetQueuedJobCount(std::size_t queuedCount) {
    m_queuedCount = queuedCount;
}

bool AsyncOperationBar::HasActiveJob() const {
    return m_activeJobId != 0;
}

AsyncFileManager::JobId AsyncOperationBar::GetActiveJobId() const {
    return m_activeJobId;
}

bool AsyncOperationBar::IsActiveJobPaused() const {
    return m_isPaused;
}

void AsyncOperationBar::UpdateControlsForActiveState() {
    const bool active = (m_activeJobId != 0);
    const bool canPause = active && IsPausableOperation(m_activeOperation);
    m_pauseResumeButton->SetLabel(m_isPaused ? _("Resume") : _("Pause"));
    m_pauseResumeButton->Enable(canPause);
    m_cancelButton->Enable(active);
}

void AsyncOperationBar::HandlePauseResumeClick(wxCommandEvent&) {
    if (m_activeJobId != 0 && m_callbacks.onTogglePause) {
        m_callbacks.onTogglePause(m_activeJobId, m_isPaused);
    }
}

void AsyncOperationBar::HandleCancelClick(wxCommandEvent&) {
    if (m_activeJobId != 0 && m_callbacks.onCancelJob) {
        m_callbacks.onCancelJob(m_activeJobId);
    }
}
