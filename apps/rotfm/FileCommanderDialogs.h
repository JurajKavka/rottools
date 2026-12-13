#pragma once

#include <wx/filename.h>
#include <wx/window.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

#include "AsyncFileManager.h"

namespace FileCommanderDialogs {

struct TransferDialogRequest {
    bool isMove = false;
    std::vector<wxFileName> sources;
    wxFileName defaultTargetDirectory;
};

struct TransferDialogChoice {
    std::filesystem::path destinationPath;
    bool destinationIsExplicitItemPath = false;
    AsyncFileManager::TransferOptions options;
};

[[nodiscard]] std::optional<TransferDialogChoice> ShowTransferTargetDialog(wxWindow* parent,
                                                                           const TransferDialogRequest& request);

[[nodiscard]] AsyncFileManager::PromptDecision ShowAsyncPromptDialog(wxWindow* parent,
                                                                     const AsyncFileManager::PromptInfo& prompt);

void ShowItemDetailsDialog(
    wxWindow* parent, AsyncFileManager::Manager& manager, const wxFileName& itemPath,
    const std::optional<AsyncFileManager::DirectoryItem>& cachedMetadata,
    const std::optional<std::filesystem::path>& targetVolumePath,
    const std::function<void(const std::filesystem::path&, std::uintmax_t)>& onDirectorySizeKnown);

}  // namespace FileCommanderDialogs
