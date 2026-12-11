#pragma once

#include <wx/event.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "AsyncFileManagerTypes.h"

class AsyncFileManagerJobEvent : public wxEvent {
   public:
    explicit AsyncFileManagerJobEvent(wxEventType type = wxEVT_NULL, int id = wxID_ANY) : wxEvent(id, type) {}

    AsyncFileManager::JobId jobId = 0;
    AsyncFileManager::OperationKind operation = AsyncFileManager::OperationKind::Copy;

    [[nodiscard]] wxEvent* Clone() const override {
        return new AsyncFileManagerJobEvent(*this);
    }
};

class AsyncFileManagerProgressEvent : public wxEvent {
   public:
    explicit AsyncFileManagerProgressEvent(wxEventType type = wxEVT_NULL, int id = wxID_ANY) : wxEvent(id, type) {}

    AsyncFileManager::TransferProgress progress;

    [[nodiscard]] wxEvent* Clone() const override {
        return new AsyncFileManagerProgressEvent(*this);
    }
};

class AsyncFileManagerPromptEvent : public wxEvent {
   public:
    explicit AsyncFileManagerPromptEvent(wxEventType type = wxEVT_NULL, int id = wxID_ANY) : wxEvent(id, type) {}

    AsyncFileManager::PromptInfo prompt;

    [[nodiscard]] wxEvent* Clone() const override {
        return new AsyncFileManagerPromptEvent(*this);
    }
};

class AsyncFileManagerDirectoryEvent : public wxEvent {
   public:
    explicit AsyncFileManagerDirectoryEvent(wxEventType type = wxEVT_NULL, int id = wxID_ANY) : wxEvent(id, type) {}

    AsyncFileManager::JobId jobId = 0;
    std::filesystem::path directory;
    std::size_t batchIndex = 0;
    std::vector<AsyncFileManager::DirectoryItem> items;

    [[nodiscard]] wxEvent* Clone() const override {
        return new AsyncFileManagerDirectoryEvent(*this);
    }
};

class AsyncFileManagerResultEvent : public wxEvent {
   public:
    explicit AsyncFileManagerResultEvent(wxEventType type = wxEVT_NULL, int id = wxID_ANY) : wxEvent(id, type) {}

    AsyncFileManager::JobId jobId = 0;
    AsyncFileManager::OperationKind operation = AsyncFileManager::OperationKind::Copy;
    AsyncFileManager::JobOutcome outcome = AsyncFileManager::JobOutcome::Failed;
    AsyncFileManager::FileErrorKind errorKind = AsyncFileManager::FileErrorKind::None;
    std::error_code error;
    std::string diagnostic;

    std::uintmax_t bytesTransferred = 0;
    std::vector<AsyncFileManager::ItemResult> itemResults;

    /// Populated for OperationKind::ListDirectory.
    std::filesystem::path listedDirectory;
    std::vector<AsyncFileManager::DirectoryItem> directoryItems;

    /// Populated for OperationKind::ScanTreeSize.
    std::optional<AsyncFileManager::TreeSizeSummary> treeSize;

    /// Populated for OperationKind::ListVolumes.
    std::vector<AsyncFileManager::VolumeInfo> volumes;

    /// Populated for OperationKind::QueryVolume.
    std::optional<AsyncFileManager::VolumeInfo> volumeInfo;

    [[nodiscard]] bool Succeeded() const noexcept {
        return outcome == AsyncFileManager::JobOutcome::Completed;
    }

    [[nodiscard]] wxEvent* Clone() const override {
        return new AsyncFileManagerResultEvent(*this);
    }
};

wxDECLARE_EVENT(wxEVT_ASYNC_FM_STARTED, AsyncFileManagerJobEvent);
wxDECLARE_EVENT(wxEVT_ASYNC_FM_PROGRESS, AsyncFileManagerProgressEvent);
wxDECLARE_EVENT(wxEVT_ASYNC_FM_PROMPT, AsyncFileManagerPromptEvent);
wxDECLARE_EVENT(wxEVT_ASYNC_FM_DIRECTORY_BATCH, AsyncFileManagerDirectoryEvent);
wxDECLARE_EVENT(wxEVT_ASYNC_FM_COMPLETED, AsyncFileManagerResultEvent);
