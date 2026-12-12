#pragma once

#include <wx/event.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>

#include "AsyncFileManagerEvent.h"
#include "AsyncFileManagerTypes.h"

namespace AsyncFileManager {

/**
 * Asynchronous, headless file-manager backend delivering state, throttled progress,
 * interactive conflict/error prompts, and completion snapshots via wxQueueEvent().
 *
 * Read-only inspection queries (directory listing, tree size scan, volume enumeration)
 * execute on a separate query worker lane so browsing never stalls behind long-running
 * file transfers. Mutation jobs execute on a dedicated transfer scheduler with pause,
 * resume, cancellation, cross-filesystem copy-verify-delete fallback, removable-media
 * durability flushing, and mount-point stability verification.
 */
class Manager final {
   public:
    explicit Manager(wxEvtHandler* defaultEventTarget = nullptr, std::size_t queryWorkerCount = 2);
    ~Manager();

    Manager(const Manager&) = delete;
    Manager& operator=(const Manager&) = delete;

    void SetDefaultEventTarget(wxEvtHandler* target);
    /// Clears matching event targets across queued and running jobs so destroyed handlers receive no further events.
    void DetachEventTarget(const wxEvtHandler* target);

    // --- Asynchronous transfer & mutation operations ---

    [[nodiscard]] JobId CopyAsync(const std::vector<std::filesystem::path>& sources,
                                  const std::filesystem::path& destinationDirectory,
                                  const TransferOptions& options = {}, wxEvtHandler* eventTarget = nullptr);

    [[nodiscard]] JobId CopyItemAsync(const std::filesystem::path& source, const std::filesystem::path& destinationPath,
                                      const TransferOptions& options = {}, wxEvtHandler* eventTarget = nullptr);

    [[nodiscard]] JobId MoveAsync(const std::vector<std::filesystem::path>& sources,
                                  const std::filesystem::path& destinationDirectory,
                                  const TransferOptions& options = {}, wxEvtHandler* eventTarget = nullptr);

    [[nodiscard]] JobId MoveItemAsync(const std::filesystem::path& source, const std::filesystem::path& destinationPath,
                                      const TransferOptions& options = {}, wxEvtHandler* eventTarget = nullptr);

    [[nodiscard]] JobId DeleteAsync(const std::vector<std::filesystem::path>& sources,
                                    const TransferOptions& options = {}, wxEvtHandler* eventTarget = nullptr);

    [[nodiscard]] JobId TrashAsync(const std::vector<std::filesystem::path>& sources,
                                   const TransferOptions& options = {}, wxEvtHandler* eventTarget = nullptr);

    [[nodiscard]] JobId CreateDirectoryAsync(const std::filesystem::path& parentDirectory,
                                             const std::filesystem::path& name, wxEvtHandler* eventTarget = nullptr);

    [[nodiscard]] JobId CreateEmptyFileAsync(const std::filesystem::path& parentDirectory,
                                             const std::filesystem::path& name, wxEvtHandler* eventTarget = nullptr);

    [[nodiscard]] JobId RenameAsync(const std::filesystem::path& source, const std::filesystem::path& newLeafName,
                                    wxEvtHandler* eventTarget = nullptr);

    // --- Asynchronous inspection & enumeration operations ---

    [[nodiscard]] JobId ListDirectoryAsync(const std::filesystem::path& directory,
                                           const DirectoryListOptions& options = {},
                                           wxEvtHandler* eventTarget = nullptr);

    [[nodiscard]] JobId ScanTreeSizeAsync(const std::vector<std::filesystem::path>& roots,
                                          const std::optional<std::filesystem::path>& targetVolumePath = std::nullopt,
                                          wxEvtHandler* eventTarget = nullptr);

    [[nodiscard]] JobId ListVolumesAsync(wxEvtHandler* eventTarget = nullptr);

    [[nodiscard]] JobId QueryVolumeAsync(const std::filesystem::path& path, wxEvtHandler* eventTarget = nullptr);

    // --- Job lifecycle & interactive prompt resolution ---

    bool PauseJob(JobId jobId);
    bool ResumeJob(JobId jobId);
    bool CancelJob(JobId jobId);
    void CancelAll();

    bool ResolvePrompt(JobId jobId, PromptId promptId, const PromptDecision& decision);

    [[nodiscard]] bool IsJobActive(JobId jobId) const;
    [[nodiscard]] std::size_t ActiveJobCount() const;

    // --- Synchronous stateless helpers ---

    [[nodiscard]] static std::vector<DirectoryItem> SortDirectoryItems(const std::vector<DirectoryItem>& items,
                                                                       const DirectoryListOptions& options = {});
    [[nodiscard]] static VolumeInfo QueryVolumeInfoSync(const std::filesystem::path& path, std::error_code& ec);
    [[nodiscard]] static bool ValidateNameForVolume(const std::filesystem::path& leafName, const VolumeInfo& volume,
                                                    std::string* diagnostic = nullptr);
    [[nodiscard]] static std::filesystem::path SanitizeNameForVolume(const std::filesystem::path& leafName,
                                                                     const VolumeInfo& volume);

   private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace AsyncFileManager
