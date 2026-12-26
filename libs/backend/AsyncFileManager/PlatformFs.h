#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#include "AsyncFileManagerTypes.h"

namespace AsyncFileManager::Platform {

struct FileIdentity {
    std::uint64_t volumeId = 0;
    std::uint64_t fileId = 0;
    std::uint64_t size = 0;
    std::int64_t mtimeNs = 0;
    std::int64_t ctimeNs = 0;
    std::uint64_t hardLinkCount = 1;
    std::uint32_t posixMode = 0;
    std::uint32_t winAttributes = 0;
    bool isRegularFile = false;
    bool isDirectory = false;
    bool isSymlink = false;
    bool isSpecial = false;
    bool isHidden = false;
    bool isReadOnly = false;
    bool valid = false;

    [[nodiscard]] bool SameEntry(const FileIdentity& other) const noexcept {
        return valid && other.valid && volumeId == other.volumeId && fileId == other.fileId && fileId != 0;
    }

    [[nodiscard]] bool UnchangedSince(const FileIdentity& before) const noexcept {
        return SameEntry(before) && size == before.size && mtimeNs == before.mtimeNs && ctimeNs == before.ctimeNs;
    }
};

struct CopyFileOutcome {
    FileErrorKind errorKind = FileErrorKind::None;
    std::error_code error;
    std::string diagnostic;
    FileIdentity sourceIdentity;
    std::uintmax_t bytesCopied = 0;
    bool sourceChangedDuringCopy = false;
    std::vector<std::string> warnings;

    [[nodiscard]] bool Succeeded() const noexcept {
        return errorKind == FileErrorKind::None && !error;
    }
};

struct TrashOutcome {
    FileErrorKind errorKind = FileErrorKind::None;
    std::error_code error;
    std::string diagnostic;
    std::filesystem::path trashedPath;

    [[nodiscard]] bool Succeeded() const noexcept {
        return errorKind == FileErrorKind::None && !error;
    }
};

struct DirectoryEntryInfo {
    std::filesystem::path path;
    std::string name;
    std::uint64_t size = 0;
    std::optional<std::chrono::system_clock::time_point> modifiedSysTime;
    bool isRegularFile = false;
    bool isDirectory = false;
    bool isSymlink = false;
    bool isSpecial = false;
    bool isHidden = false;
    bool isReadOnly = false;
};

struct DirectoryEnumerateFilter {
    bool showHidden = false;
    bool includeSymlinks = true;
    const std::set<std::string>* allowedExtensions = nullptr;
};

/// Returns false when the operation has been cancelled and copying must stop immediately.
using ChunkProgressHandler = std::function<bool(std::uintmax_t bytesCopied, std::uintmax_t totalBytes)>;
using CancelCheckHandler = std::function<bool()>;
using DirectoryEntryHandler = std::function<bool(DirectoryEntryInfo&&)>;

[[nodiscard]] FileErrorKind ClassifyError(const std::error_code& ec) noexcept;
[[nodiscard]] bool IsDisconnectOrMediaError(FileErrorKind kind) noexcept;

[[nodiscard]] FileIdentity InspectPath(const std::filesystem::path& path, bool followSymlinks, std::error_code& ec);
void EnumerateDirectory(const std::filesystem::path& directory, const DirectoryEnumerateFilter& filter,
                        const CancelCheckHandler& handleIsCancelled, const DirectoryEntryHandler& handleEntry,
                        std::error_code& ec);

[[nodiscard]] VolumeInfo QueryVolumeInfo(const std::filesystem::path& path, std::error_code& ec);
[[nodiscard]] std::vector<VolumeInfo> ListMountedVolumes(std::error_code& ec);

[[nodiscard]] bool ValidateLeafNameForVolume(const std::filesystem::path& leafName, const VolumeInfo& volume,
                                             std::string* diagnostic = nullptr);
[[nodiscard]] std::filesystem::path SanitizeLeafNameForVolume(const std::filesystem::path& leafName,
                                                              const VolumeInfo& volume);

[[nodiscard]] std::filesystem::path MakeStagingPath(const std::filesystem::path& parentDirectory,
                                                    const std::string& prefix);

[[nodiscard]] std::error_code AtomicRenameNoReplace(const std::filesystem::path& source,
                                                    const std::filesystem::path& destination);
[[nodiscard]] std::error_code AtomicRenameReplace(const std::filesystem::path& source,
                                                  const std::filesystem::path& destination);
[[nodiscard]] std::error_code CaseOnlyRename(const std::filesystem::path& source,
                                             const std::filesystem::path& destination,
                                             const FileIdentity& expectedIdentity);

[[nodiscard]] std::error_code CreateExclusiveEmptyFile(const std::filesystem::path& path, bool syncParent);
[[nodiscard]] std::error_code SyncDirectory(const std::filesystem::path& directory);

[[nodiscard]] CopyFileOutcome CopyRegularFileToStaging(const std::filesystem::path& source,
                                                       const std::filesystem::path& stagedDestination,
                                                       const VolumeInfo& destinationVolume,
                                                       const TransferOptions& options,
                                                       const ChunkProgressHandler& handleProgress);

void ApplyDirectoryMetadata(const std::filesystem::path& destinationDir, const FileIdentity& sourceIdentity,
                            const TransferOptions& options, std::vector<std::string>& warnings);

void ClearReadOnlyAttribute(const std::filesystem::path& path) noexcept;

[[nodiscard]] std::error_code RemoveVerifiedRegularFile(const std::filesystem::path& path,
                                                        const FileIdentity& expectedIdentity, bool clearReadOnly);
[[nodiscard]] std::error_code RemoveLinkOrEmptyDirectoryNoFollow(const std::filesystem::path& path, bool clearReadOnly);

[[nodiscard]] TrashOutcome MoveToSystemTrash(const std::filesystem::path& path,
                                             const CancelCheckHandler& handleIsCancelled);

#if defined(__APPLE__)
[[nodiscard]] TrashOutcome MoveToMacSystemTrash(const std::filesystem::path& path);
#endif

}  // namespace AsyncFileManager::Platform
