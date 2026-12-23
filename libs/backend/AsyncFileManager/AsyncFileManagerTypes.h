#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace AsyncFileManager {

using JobId = std::uint64_t;
using PromptId = std::uint64_t;

enum class OperationKind {
    Copy,
    Move,
    DeletePermanent,
    Trash,
    CreateDirectory,
    CreateFile,
    Rename,
    ListDirectory,
    ScanTreeSize,
    ListVolumes,
    QueryVolume,
};

enum class FilesystemKind {
    Unknown,
    Apfs,
    HfsPlus,
    Ext,
    Xfs,
    Btrfs,
    Zfs,
    Fat,
    ExFat,
    Ntfs,
    NetworkSmb,
    NetworkNfs,
    Fuse,
    Tmpfs,
    Other,
};

struct VolumeCapabilities {
    bool caseSensitive = true;
    bool casePreserving = true;
    bool supportsSymlinks = true;
    bool supportsHardLinks = true;
    bool supportsPermissions = true;
    bool supportsCopyOnWrite = false;
    bool readOnly = false;
    bool removable = false;
    bool ejectable = false;
    bool network = false;
    std::uintmax_t maxFileSize = std::numeric_limits<std::uintmax_t>::max();
    std::size_t maxComponentLength = 255;
    std::uint32_t timestampResolutionNs = 1;
};

struct VolumeInfo {
    std::uint64_t volumeId = 0;
    std::filesystem::path mountPoint;
    std::string deviceName;
    std::string label;
    std::string filesystemName;
    FilesystemKind filesystemKind = FilesystemKind::Unknown;
    std::uintmax_t totalBytes = 0;
    std::uintmax_t availableBytes = 0;
    std::uintmax_t blockSize = 4096;
    VolumeCapabilities capabilities;
};

enum class FileErrorKind {
    None,
    InvalidArgument,
    NotFound,
    AlreadyExists,
    NotADirectory,
    IsADirectory,
    DirectoryNotEmpty,
    DirectoryIntoSelf,
    SameSourceAndDestination,
    PermissionDenied,
    ReadOnlyFilesystem,
    CrossVolumeNotAllowed,
    InsufficientSpace,
    FileTooLargeForFilesystem,
    InvalidNameForFilesystem,
    SymlinkUnsupported,
    SymlinkCycle,
    SpecialFileUnsupported,
    TrashUnavailable,
    SourceModifiedDuringTransfer,
    MountPointChanged,
    DeviceDisconnected,
    NetworkUnavailable,
    Cancelled,
    IoError,
    Unknown,
};

enum class ConflictPolicy {
    Refuse,
    Skip,
    Overwrite,
    OverwriteIfNewer,
    AutoRename,
    Ask,
};

enum class ErrorPolicy {
    AbortOnFirstError,
    SkipFailedItems,
    Ask,
};

enum class SymlinkPolicy {
    /// Recreate symbolic links without following their targets.
    CopyLink,
    /// Recreate symbolic links where supported; dereference and copy target on FAT/exFAT/SMB that reject symlinks.
    CopyTargetOnUnsupportedFs,
    /// Always follow symbolic links, refusing ancestor symlink cycles.
    FollowSymlinks,
    /// Skip symbolic links without failing the job.
    SkipSymlinks,
};

enum class SpecialFilePolicy {
    /// Refuse FIFOs, sockets, and block/character device nodes.
    Fail,
    /// Skip special files and record a warning.
    Skip,
};

enum class DurabilityMode {
    /// Flush periodically and fsync on removable/network volumes; standard buffered close checks on local volumes.
    Auto,
    /// Always fsync copied file contents and parent directories before publishing/completing.
    StrictSync,
    /// Rely on OS page cache without explicit fsync calls.
    Buffered,
};

enum class PromptKind {
    NameConflict,
    TypeMismatchConflict,
    TrashUnavailable,
    SymlinkUnsupported,
    ItemError,
};

enum class PromptAction {
    Abort,
    Skip,
    Retry,
    Overwrite,
    AutoRename,
    RenameCustom,
    CopySymlinkTarget,
    DeletePermanently,
    /// Used only by an optional worker-thread callback to delegate to wxEVT_ASYNC_FM_PROMPT.
    DeferToEvent,
};

struct PromptInfo {
    JobId jobId = 0;
    PromptId promptId = 0;
    OperationKind operation = OperationKind::Copy;
    PromptKind kind = PromptKind::NameConflict;
    std::filesystem::path source;
    std::filesystem::path destination;
    FileErrorKind errorKind = FileErrorKind::None;
    std::error_code error;
    std::string diagnostic;
    std::uintmax_t sourceSize = 0;
    std::uintmax_t destinationSize = 0;
    bool sourceIsDirectory = false;
    bool destinationIsDirectory = false;
    std::vector<PromptAction> allowedActions;
};

struct PromptDecision {
    PromptAction action = PromptAction::Abort;
    bool applyToAll = false;
    std::filesystem::path customNewName;
};

using PromptCallback = std::function<PromptDecision(const PromptInfo&)>;

struct TransferOptions {
    ConflictPolicy conflictPolicy = ConflictPolicy::Refuse;
    ErrorPolicy errorPolicy = ErrorPolicy::AbortOnFirstError;
    SymlinkPolicy symlinkPolicy = SymlinkPolicy::CopyLink;
    SpecialFilePolicy specialFilePolicy = SpecialFilePolicy::Fail;
    DurabilityMode durability = DurabilityMode::Auto;
    /// When true, cross-volume moves fall back to staged copy + identity check + source removal.
    bool allowCrossVolumeMove = true;
    /// For testing or policy enforcement: force Move through the cross-volume copy-verify-delete path.
    bool forceCopyDeleteMove = false;
    /// Merge source directory contents into an existing destination directory on Overwrite / OverwriteIfNewer.
    bool mergeDirectories = true;
    bool preserveTimestamps = true;
    bool preservePermissions = true;
    bool useCopyOnWriteClone = true;
    bool checkFreeSpace = true;
    /// Replace characters forbidden by FAT/exFAT/NTFS/SMB when copying from POSIX volumes.
    bool sanitizeIncompatibleNames = false;
    /// Clear read-only mode bits / attributes right before permanent deletion when needed.
    bool clearReadOnlyOnDelete = false;
    std::chrono::milliseconds progressInterval{50};
    PromptCallback promptCallback;
};

enum class DirectorySortField {
    Name,
    Size,
    ModifiedTime,
    CreatedTime,
    Extension,
    None,
};

struct DirectoryListOptions {
    std::vector<std::string> extensions;
    bool showHidden = false;
    bool includeSymlinks = true;
    bool resolveSymlinkTargets = true;
    DirectorySortField sortBy = DirectorySortField::Name;
    bool sortAscending = true;
    bool directoriesFirst = true;
    /// When > 0, emits wxEVT_ASYNC_FM_DIRECTORY_BATCH events every N entries before the final completion event.
    std::size_t batchChunkSize = 0;
};

struct DirectoryItem {
    std::filesystem::path path;
    std::string name;
    bool isDirectory = false;
    bool isRegularFile = false;
    bool isSymlink = false;
    bool isBrokenSymlink = false;
    bool isHidden = false;
    bool isReadOnly = false;
    bool isSpecial = false;
    std::filesystem::path symlinkTarget;
    std::uintmax_t size = 0;
    std::filesystem::file_time_type modifiedTime{};
    std::optional<std::int64_t> modifiedUnixTime;
    std::optional<std::int64_t> createdUnixTime;
    std::uint32_t posixMode = 0;
};

struct TreeSizeSummary {
    std::vector<std::filesystem::path> roots;
    /// Physical content bytes after deduplicating hard links within the scanned set.
    std::uintmax_t logicalBytes = 0;
    /// Apparent sum of file sizes across all directory entries without hard-link deduplication.
    std::uintmax_t apparentBytes = 0;
    /// Estimated cluster/block-rounded bytes required on a target volume.
    std::uintmax_t allocatedBytesOnTarget = 0;
    std::uintmax_t maxSingleFileBytes = 0;
    std::size_t fileCount = 0;
    std::size_t directoryCount = 0;
    std::size_t symlinkCount = 0;
    std::size_t specialFileCount = 0;
    std::size_t deduplicatedHardLinks = 0;
    std::size_t permissionErrors = 0;
};

enum class TransferPhase {
    Queued,
    ScanningPreflight,
    Running,
    FlushingDevice,
    RemovingSource,
    Paused,
    WaitingForPrompt,
    Completed,
};

struct TransferProgress {
    JobId jobId = 0;
    OperationKind operation = OperationKind::Copy;
    TransferPhase phase = TransferPhase::Queued;
    std::filesystem::path currentSource;
    std::filesystem::path currentDestination;
    std::uintmax_t currentFileBytesCopied = 0;
    std::uintmax_t currentFileTotalBytes = 0;
    std::uintmax_t totalBytesCompleted = 0;
    std::uintmax_t totalBytes = 0;
    std::size_t itemsCompleted = 0;
    std::size_t totalItems = 0;
    double bytesPerSecond = 0.0;
    std::optional<std::chrono::seconds> estimatedRemaining;
};

enum class ItemOutcome {
    Completed,
    Skipped,
    Cancelled,
    Failed,
};

struct ItemResult {
    std::filesystem::path source;
    std::filesystem::path destination;
    ItemOutcome outcome = ItemOutcome::Failed;
    FileErrorKind errorKind = FileErrorKind::None;
    std::error_code error;
    std::string diagnostic;
    std::filesystem::path leftoverPath;
    std::error_code cleanupError;
    std::vector<std::string> warnings;

    [[nodiscard]] bool Succeeded() const noexcept {
        return outcome == ItemOutcome::Completed;
    }
};

enum class JobOutcome {
    Completed,
    PartiallyCompleted,
    Cancelled,
    Failed,
};

}  // namespace AsyncFileManager
