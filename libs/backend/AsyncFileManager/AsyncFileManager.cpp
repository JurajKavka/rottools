#include "AsyncFileManager.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "PlatformFs.h"

wxDEFINE_EVENT(wxEVT_ASYNC_FM_STARTED, AsyncFileManagerJobEvent);
wxDEFINE_EVENT(wxEVT_ASYNC_FM_PROGRESS, AsyncFileManagerProgressEvent);
wxDEFINE_EVENT(wxEVT_ASYNC_FM_PROMPT, AsyncFileManagerPromptEvent);
wxDEFINE_EVENT(wxEVT_ASYNC_FM_DIRECTORY_BATCH, AsyncFileManagerDirectoryEvent);
wxDEFINE_EVENT(wxEVT_ASYNC_FM_COMPLETED, AsyncFileManagerResultEvent);

namespace AsyncFileManager {
namespace {

namespace fs = std::filesystem;

struct DeviceFileKey {
    std::uint64_t volumeId = 0;
    std::uint64_t fileId = 0;

    bool operator<(const DeviceFileKey& other) const noexcept {
        if (volumeId != other.volumeId) {
            return volumeId < other.volumeId;
        }
        return fileId < other.fileId;
    }
};

std::string ToLowerAscii(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

fs::path StripTrailingSeparators(fs::path path) {
    while (!path.has_filename() && path != path.parent_path()) {
        path = path.parent_path();
    }
    return path;
}

bool IsNonRootSourcePath(const fs::path& path) {
    if (path.empty()) {
        return false;
    }
    const fs::path normalized = StripTrailingSeparators(path);
    const fs::path leaf = normalized.filename();
    if (leaf.empty() || leaf == "." || leaf == "..") {
        return false;
    }
    if (normalized == normalized.root_path()) {
        return false;
    }
    return true;
}

fs::path NormalizedSourceIdentityPath(const fs::path& rawPath) {
    const fs::path trimmed = StripTrailingSeparators(rawPath);
    std::error_code ec;
    const fs::path parent = trimmed.parent_path().empty() ? fs::current_path(ec) : trimmed.parent_path();
    const fs::path canonicalParent = fs::weakly_canonical(parent, ec);
    if (!ec) {
        return (canonicalParent / trimmed.filename()).lexically_normal();
    }
    const fs::path absPath = fs::absolute(trimmed, ec);
    if (!ec) {
        return absPath.lexically_normal();
    }
    return trimmed.lexically_normal();
}

bool IsLexicalPathPrefix(const fs::path& candidate, const fs::path& ancestor) {
    auto candIt = candidate.begin();
    for (const auto& ancPart : ancestor) {
        if (candIt == candidate.end() || *candIt != ancPart) {
            return false;
        }
        ++candIt;
    }
    return true;
}

std::vector<bool> FindOverlappingSources(const std::vector<fs::path>& sources) {
    std::vector<bool> overlaps(sources.size(), false);
    std::vector<fs::path> normPaths(sources.size());
    std::vector<Platform::FileIdentity> identities(sources.size());

    for (std::size_t i = 0; i < sources.size(); ++i) {
        normPaths[i] = NormalizedSourceIdentityPath(sources[i]);
        std::error_code ec;
        identities[i] = Platform::InspectPath(StripTrailingSeparators(sources[i]), false, ec);
    }

    for (std::size_t i = 0; i < sources.size(); ++i) {
        for (std::size_t j = i + 1; j < sources.size(); ++j) {
            const bool sameInode = identities[i].SameEntry(identities[j]);
            const bool nested =
                IsLexicalPathPrefix(normPaths[i], normPaths[j]) || IsLexicalPathPrefix(normPaths[j], normPaths[i]);
            if (sameInode || nested) {
                overlaps[i] = true;
                overlaps[j] = true;
            }
        }
    }
    return overlaps;
}

bool IsDestinationInsideSourceDirectory(const Platform::FileIdentity& sourceDirIdentity,
                                        const fs::path& destinationParent) {
    if (!sourceDirIdentity.valid || !sourceDirIdentity.isDirectory) {
        return false;
    }

    std::error_code ec;
    fs::path current = destinationParent.empty() ? fs::current_path(ec) : fs::absolute(destinationParent, ec);
    if (ec) {
        return false;
    }

    for (int depth = 0; depth < 512 && !current.empty(); ++depth) {
        std::error_code inspectEc;
        const Platform::FileIdentity ancestorId = Platform::InspectPath(current, true, inspectEc);
        if (!inspectEc && ancestorId.SameEntry(sourceDirIdentity)) {
            return true;
        }
        const fs::path parent = current.parent_path();
        if (parent == current) {
            break;
        }
        current = parent;
    }
    return false;
}

std::pair<std::string, std::string> SplitNameForAutoRename(const std::string& filename, bool isDirectory) {
    if (isDirectory || filename.empty()) {
        return {filename, {}};
    }

    // Compound archive extensions such as ".tar.gz" or ".tar.xz" stay intact.
    static const std::vector<std::string> kCompoundExtensions = {".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".d.ts"};
    const std::string lowered = ToLowerAscii(filename);
    for (const auto& ext : kCompoundExtensions) {
        if (lowered.size() > ext.size() && lowered.ends_with(ext)) {
            const std::size_t splitAt = filename.size() - ext.size();
            if (splitAt > 0 && filename.substr(0, splitAt) != ".") {
                return {filename.substr(0, splitAt), filename.substr(splitAt)};
            }
        }
    }

    const std::size_t lastDot = filename.rfind('.');
    if (lastDot == std::string::npos || lastDot == 0) {
        return {filename, {}};
    }
    return {filename.substr(0, lastDot), filename.substr(lastDot)};
}

fs::path GenerateAutoRenamedPath(const fs::path& parentDir, const fs::path& desiredLeaf, bool isDirectory,
                                 const VolumeInfo& volume) {
    const auto [stem, ext] = SplitNameForAutoRename(desiredLeaf.string(), isDirectory);
    const std::size_t maxLen =
        volume.capabilities.maxComponentLength > 0 ? volume.capabilities.maxComponentLength : 255U;

    for (std::size_t counter = 1; counter <= 100000; ++counter) {
        const std::string suffix = " (" + std::to_string(counter) + ")" + ext;
        std::string clippedStem = stem;
        if (clippedStem.size() + suffix.size() > maxLen) {
            const std::size_t budget = maxLen > suffix.size() ? (maxLen - suffix.size()) : 0U;
            std::size_t cut = std::min(clippedStem.size(), budget);
            while (cut > 0 && (static_cast<unsigned char>(clippedStem[cut]) & 0xC0U) == 0x80U) {
                --cut;
            }
            clippedStem.resize(cut);
        }

        const fs::path candidate = parentDir / (clippedStem + suffix);
        std::error_code ec;
        const fs::file_status st = fs::symlink_status(candidate, ec);
        if (ec == std::errc::no_such_file_or_directory || (!ec && !fs::exists(st))) {
            return candidate;
        }
    }
    return {};
}

std::uintmax_t RoundUpToBlock(std::uintmax_t size, std::uintmax_t blockSize) noexcept {
    if (size == 0) {
        return 0;
    }
    const std::uintmax_t effectiveBlock = blockSize > 0 ? blockSize : 4096ULL;
    const std::uintmax_t rem = size % effectiveBlock;
    if (rem == 0) {
        return size;
    }
    const std::uintmax_t add = effectiveBlock - rem;
    if (std::numeric_limits<std::uintmax_t>::max() - size < add) {
        return std::numeric_limits<std::uintmax_t>::max();
    }
    return size + add;
}

struct JobRecord {
    JobId jobId = 0;
    OperationKind operation = OperationKind::Copy;
    bool isQueryLane = false;

    // Request payload fields (populated per OperationKind).
    std::vector<fs::path> sources;
    fs::path destinationPath;
    bool destinationIsExactItemPath = false;
    fs::path leafName;
    TransferOptions transferOptions;
    DirectoryListOptions listOptions;
    std::optional<fs::path> targetVolumePath;

    // Runtime synchronization & cancellation.
    mutable std::mutex mutex;
    std::condition_variable cv;
    wxEvtHandler* eventTarget = nullptr;
    std::atomic<bool> cancelRequested{false};
    std::atomic<bool> pauseFlag{false};
    bool paused = false;
    bool active = true;

    // Interactive prompt synchronization.
    PromptId nextPromptId = 0;
    std::optional<PromptId> pendingPromptId;
    std::optional<PromptDecision> pendingPromptDecision;

    std::optional<PromptAction> stickyConflictAction;
    std::optional<PromptAction> stickyTypeMismatchAction;
    std::optional<PromptAction> stickySymlinkAction;
    std::optional<PromptAction> stickyTrashAction;
    std::optional<PromptAction> stickyErrorAction;

    // Progress & throughput state (worker-thread owned).
    TransferProgress progress;
    std::chrono::steady_clock::time_point lastEmitTime{};
    std::chrono::steady_clock::time_point rateWindowStart{};
    std::uintmax_t rateWindowStartBytes = 0;
    std::chrono::nanoseconds accumulatedActiveNs{0};
    std::chrono::steady_clock::time_point activeSegmentStart{};
    bool clockRunning = false;
};

void StartOrResumeActiveClock(JobRecord& job) {
    if (!job.clockRunning) {
        const auto now = std::chrono::steady_clock::now();
        job.activeSegmentStart = now;
        job.rateWindowStart = now;
        job.rateWindowStartBytes = job.progress.totalBytesCompleted;
        job.clockRunning = true;
    }
}

void PauseActiveClock(JobRecord& job) {
    if (job.clockRunning) {
        const auto now = std::chrono::steady_clock::now();
        job.accumulatedActiveNs += (now - job.activeSegmentStart);
        job.clockRunning = false;
    }
}

void QueueEventSafely(JobRecord& job, wxEvent* rawEvent) {
    std::unique_ptr<wxEvent> owned(rawEvent);
    const std::lock_guard<std::mutex> lock(job.mutex);
    if (job.eventTarget != nullptr) {
        wxQueueEvent(job.eventTarget, owned.release());
    }
}

void EmitStartedEvent(JobRecord& job) {
    auto* event = new AsyncFileManagerJobEvent(wxEVT_ASYNC_FM_STARTED, wxID_ANY);
    event->jobId = job.jobId;
    event->operation = job.operation;
    QueueEventSafely(job, event);
}

void EmitProgressSnapshot(JobRecord& job, bool forceEmit) {
    const auto now = std::chrono::steady_clock::now();
    if (job.clockRunning) {
        const auto windowElapsed = std::chrono::duration<double>(now - job.rateWindowStart).count();
        if (windowElapsed >= 0.10) {
            const std::uintmax_t deltaBytes = job.progress.totalBytesCompleted >= job.rateWindowStartBytes
                                                  ? (job.progress.totalBytesCompleted - job.rateWindowStartBytes)
                                                  : 0ULL;
            const double instantRate = static_cast<double>(deltaBytes) / windowElapsed;
            if (job.progress.bytesPerSecond <= 0.0) {
                job.progress.bytesPerSecond = instantRate;
            } else {
                job.progress.bytesPerSecond = 0.35 * instantRate + 0.65 * job.progress.bytesPerSecond;
            }
            job.rateWindowStart = now;
            job.rateWindowStartBytes = job.progress.totalBytesCompleted;
        }

        const auto totalActive = job.accumulatedActiveNs + (now - job.activeSegmentStart);
        if (totalActive >= std::chrono::milliseconds(150) && job.progress.bytesPerSecond > 1.0 &&
            job.progress.totalBytes > job.progress.totalBytesCompleted) {
            const double remainingBytes =
                static_cast<double>(job.progress.totalBytes - job.progress.totalBytesCompleted);
            const auto secs = static_cast<std::int64_t>(remainingBytes / job.progress.bytesPerSecond + 0.5);
            job.progress.estimatedRemaining = std::chrono::seconds(std::max<std::int64_t>(0, secs));
        } else if (job.progress.totalBytes > 0 && job.progress.totalBytesCompleted >= job.progress.totalBytes) {
            job.progress.estimatedRemaining = std::chrono::seconds(0);
        }
    }

    if (!forceEmit && job.lastEmitTime != std::chrono::steady_clock::time_point{}) {
        if ((now - job.lastEmitTime) < job.transferOptions.progressInterval) {
            return;
        }
    }

    job.lastEmitTime = now;
    auto* event = new AsyncFileManagerProgressEvent(wxEVT_ASYNC_FM_PROGRESS, wxID_ANY);
    event->progress = job.progress;
    QueueEventSafely(job, event);
}

/// Blocks while paused; returns false when cancelled.
bool WaitIfPausedOrCheckCancel(JobRecord& job) {
    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        return false;
    }
    if (!job.pauseFlag.load(std::memory_order_relaxed)) {
        return true;
    }

    const TransferPhase previousPhase = job.progress.phase;
    PauseActiveClock(job);
    job.progress.phase = TransferPhase::Paused;
    EmitProgressSnapshot(job, true);

    {
        std::unique_lock<std::mutex> lock(job.mutex);
        job.cv.wait(lock, [&job]() { return !job.paused || job.cancelRequested.load(std::memory_order_relaxed); });
    }

    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        return false;
    }

    job.progress.phase = previousPhase;
    StartOrResumeActiveClock(job);
    EmitProgressSnapshot(job, true);
    return true;
}

std::optional<PromptAction>* StickySlotForPrompt(JobRecord& job, PromptKind kind) noexcept {
    switch (kind) {
        case PromptKind::NameConflict:
            return &job.stickyConflictAction;
        case PromptKind::TypeMismatchConflict:
            return &job.stickyTypeMismatchAction;
        case PromptKind::SymlinkUnsupported:
            return &job.stickySymlinkAction;
        case PromptKind::TrashUnavailable:
            return &job.stickyTrashAction;
        case PromptKind::ItemError:
            return &job.stickyErrorAction;
    }
    return nullptr;
}

bool IsActionAllowed(const std::vector<PromptAction>& allowed, PromptAction candidate) {
    return std::ranges::find(allowed, candidate) != allowed.end();
}

PromptDecision RequestPromptDecision(JobRecord& job, PromptInfo prompt) {
    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        return {.action = PromptAction::Abort};
    }

    std::optional<PromptAction>* stickySlot = StickySlotForPrompt(job, prompt.kind);
    if (stickySlot != nullptr && stickySlot->has_value() && IsActionAllowed(prompt.allowedActions, **stickySlot)) {
        return {.action = **stickySlot, .applyToAll = true};
    }

    prompt.jobId = job.jobId;
    prompt.operation = job.operation;

    if (job.transferOptions.promptCallback) {
        PromptDecision callbackDecision = job.transferOptions.promptCallback(prompt);
        if (callbackDecision.action != PromptAction::DeferToEvent) {
            if (!IsActionAllowed(prompt.allowedActions, callbackDecision.action)) {
                callbackDecision.action = PromptAction::Abort;
            }
            if (callbackDecision.applyToAll && callbackDecision.action != PromptAction::RenameCustom &&
                callbackDecision.action != PromptAction::Retry && stickySlot != nullptr) {
                *stickySlot = callbackDecision.action;
            }
            return callbackDecision;
        }
    }

    const TransferPhase previousPhase = job.progress.phase;
    PauseActiveClock(job);
    job.progress.phase = TransferPhase::WaitingForPrompt;
    EmitProgressSnapshot(job, true);

    PromptDecision finalDecision{.action = PromptAction::Abort};
    {
        std::unique_lock<std::mutex> lock(job.mutex);
        if (job.eventTarget == nullptr) {
            job.progress.phase = previousPhase;
            StartOrResumeActiveClock(job);
            return finalDecision;
        }

        const PromptId promptId = ++job.nextPromptId;
        prompt.promptId = promptId;
        job.pendingPromptId = promptId;
        job.pendingPromptDecision.reset();

        auto* promptEvent = new AsyncFileManagerPromptEvent(wxEVT_ASYNC_FM_PROMPT, wxID_ANY);
        promptEvent->prompt = prompt;
        wxQueueEvent(job.eventTarget, promptEvent);

        job.cv.wait(lock, [&job]() {
            return job.pendingPromptDecision.has_value() || job.cancelRequested.load(std::memory_order_relaxed);
        });

        if (job.pendingPromptDecision.has_value()) {
            finalDecision = *job.pendingPromptDecision;
        }
        job.pendingPromptId.reset();
        job.pendingPromptDecision.reset();
    }

    job.progress.phase = previousPhase;
    StartOrResumeActiveClock(job);
    EmitProgressSnapshot(job, true);

    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        return {.action = PromptAction::Abort};
    }
    if (!IsActionAllowed(prompt.allowedActions, finalDecision.action)) {
        finalDecision.action = PromptAction::Abort;
    }
    if (finalDecision.applyToAll && finalDecision.action != PromptAction::RenameCustom &&
        finalDecision.action != PromptAction::Retry && stickySlot != nullptr) {
        *stickySlot = finalDecision.action;
    }
    return finalDecision;
}

struct VerifiedSourceManifestEntry {
    fs::path path;
    Platform::FileIdentity identity;
    bool isDirectory = false;
};

struct PreflightPlan {
    VolumeInfo destinationVolume;
    Platform::FileIdentity destinationParentIdentity;
    std::uintmax_t totalLogicalBytes = 0;
    std::uintmax_t requiredTargetBytes = 0;
    std::size_t totalItems = 0;
    FileErrorKind fatalErrorKind = FileErrorKind::None;
    std::error_code fatalError;
    std::string fatalDiagnostic;
};

void ScanEntryForPreflight(JobRecord& job, const fs::path& entryPath, std::set<DeviceFileKey>& activeDirAncestors,
                           bool sameVolumeMoveCandidate, PreflightPlan& plan) {
    if (!WaitIfPausedOrCheckCancel(job) || plan.fatalErrorKind != FileErrorKind::None) {
        return;
    }

    const bool follow = (job.transferOptions.symlinkPolicy == SymlinkPolicy::FollowSymlinks);
    std::error_code ec;
    Platform::FileIdentity id = Platform::InspectPath(entryPath, follow, ec);
    if (ec) {
        if (follow && ec == std::errc::too_many_symbolic_link_levels) {
            plan.fatalErrorKind = FileErrorKind::SymlinkCycle;
            plan.fatalError = ec;
            plan.fatalDiagnostic = "Symbolic link cycle detected at " + entryPath.string();
        }
        return;
    }

    ++plan.totalItems;

    if (id.isRegularFile) {
        plan.totalLogicalBytes += id.size;
        if (!sameVolumeMoveCandidate) {
            if (id.size > plan.destinationVolume.capabilities.maxFileSize) {
                plan.fatalErrorKind = FileErrorKind::FileTooLargeForFilesystem;
                plan.fatalError = std::make_error_code(std::errc::file_too_large);
                plan.fatalDiagnostic = "File '" + entryPath.filename().string() +
                                       "' exceeds destination filesystem maximum single-file size (" +
                                       std::to_string(plan.destinationVolume.capabilities.maxFileSize) + " bytes).";
                return;
            }
            plan.requiredTargetBytes += RoundUpToBlock(id.size, plan.destinationVolume.blockSize);
        }
        return;
    }

    if (id.isDirectory) {
        const DeviceFileKey dirKey{id.volumeId, id.fileId};
        if (id.fileId != 0 && !activeDirAncestors.insert(dirKey).second) {
            plan.fatalErrorKind = FileErrorKind::SymlinkCycle;
            plan.fatalError = std::make_error_code(std::errc::too_many_symbolic_link_levels);
            plan.fatalDiagnostic = "Directory cycle detected at " + entryPath.string();
            return;
        }

        std::error_code iterEc;
        for (fs::directory_iterator it(entryPath, fs::directory_options::skip_permission_denied, iterEc);
             !iterEc && it != fs::directory_iterator{}; it.increment(iterEc)) {
            if (!WaitIfPausedOrCheckCancel(job) || plan.fatalErrorKind != FileErrorKind::None) {
                break;
            }
            ScanEntryForPreflight(job, it->path(), activeDirAncestors, sameVolumeMoveCandidate, plan);
        }

        if (id.fileId != 0) {
            activeDirAncestors.erase(dirKey);
        }
    }
}

void PopulateFailedItem(ItemResult& result, FileErrorKind kind, const std::error_code& ec,
                        std::string diagnostic = {}) {
    result.outcome = (kind == FileErrorKind::Cancelled) ? ItemOutcome::Cancelled : ItemOutcome::Failed;
    result.errorKind = kind;
    result.error = ec ? ec : std::make_error_code(std::errc::io_error);
    if (!diagnostic.empty()) {
        result.diagnostic = std::move(diagnostic);
    } else if (result.error) {
        result.diagnostic = result.error.message();
    }
}

/// Returns true if batch execution should continue to the next item; false if the job must abort.
bool HandleRecoverableItemFailure(JobRecord& job, ItemResult& failedResult, bool& retryRequested) {
    retryRequested = false;
    if (job.cancelRequested.load(std::memory_order_relaxed) || failedResult.errorKind == FileErrorKind::Cancelled) {
        failedResult.outcome = ItemOutcome::Cancelled;
        failedResult.errorKind = FileErrorKind::Cancelled;
        failedResult.error = std::make_error_code(std::errc::operation_canceled);
        return false;
    }

    if (Platform::IsDisconnectOrMediaError(failedResult.errorKind)) {
        // Hardware disconnect or mount-point swap cannot safely continue onto remaining items.
        return false;
    }

    if (job.transferOptions.errorPolicy == ErrorPolicy::AbortOnFirstError) {
        return false;
    }
    if (job.transferOptions.errorPolicy == ErrorPolicy::SkipFailedItems) {
        return true;
    }

    PromptInfo prompt;
    prompt.kind = PromptKind::ItemError;
    prompt.source = failedResult.source;
    prompt.destination = failedResult.destination;
    prompt.errorKind = failedResult.errorKind;
    prompt.error = failedResult.error;
    prompt.diagnostic = failedResult.diagnostic;
    prompt.allowedActions = {PromptAction::Retry, PromptAction::Skip, PromptAction::Abort};

    const PromptDecision decision = RequestPromptDecision(job, std::move(prompt));
    if (decision.action == PromptAction::Retry) {
        retryRequested = true;
        return true;
    }
    if (decision.action == PromptAction::Skip) {
        failedResult.outcome = ItemOutcome::Skipped;
        return true;
    }
    return false;
}

enum class ConflictOutcome {
    ProceedNoExisting,
    ProceedOverwriteFile,
    ProceedMergeDirectory,
    ProceedCaseOnlyRename,
    ProceedNewDestination,
    SkipItem,
    FailItem,
    AbortJob,
};

ConflictOutcome ResolveDestinationConflict(JobRecord& job, const fs::path& source,
                                           const Platform::FileIdentity& sourceId, const VolumeInfo& sourceVolume,
                                           fs::path& destination, const VolumeInfo& destinationVolume,
                                           bool isMoveOperation, ItemResult& itemResult) {
    while (true) {
        if (!WaitIfPausedOrCheckCancel(job)) {
            PopulateFailedItem(itemResult, FileErrorKind::Cancelled,
                               std::make_error_code(std::errc::operation_canceled));
            return ConflictOutcome::AbortJob;
        }

        std::error_code dstEc;
        const Platform::FileIdentity dstId = Platform::InspectPath(destination, false, dstEc);
        if (dstEc == std::errc::no_such_file_or_directory) {
            itemResult.destination = destination;
            return ConflictOutcome::ProceedNoExisting;
        }
        if (dstEc) {
            PopulateFailedItem(itemResult, Platform::ClassifyError(dstEc), dstEc);
            return ConflictOutcome::FailItem;
        }

        // Check whether source and destination resolve to the exact same directory entry / hard link.
        if (sourceId.SameEntry(dstId)) {
            std::error_code srcParentEc;
            std::error_code dstParentEc;
            const Platform::FileIdentity srcParentId = Platform::InspectPath(
                source.parent_path().empty() ? fs::path{"."} : source.parent_path(), true, srcParentEc);
            const Platform::FileIdentity dstParentId = Platform::InspectPath(
                destination.parent_path().empty() ? fs::path{"."} : destination.parent_path(), true, dstParentEc);
            const bool sameDirectory = !srcParentEc && !dstParentEc && srcParentId.SameEntry(dstParentId);

            if (isMoveOperation && sameDirectory && source.filename() != destination.filename()) {
                return ConflictOutcome::ProceedCaseOnlyRename;
            }

            if (!isMoveOperation && job.transferOptions.conflictPolicy == ConflictPolicy::AutoRename) {
                const fs::path renamed = GenerateAutoRenamedPath(destination.parent_path(), destination.filename(),
                                                                 sourceId.isDirectory, destinationVolume);
                if (renamed.empty()) {
                    PopulateFailedItem(itemResult, FileErrorKind::AlreadyExists,
                                       std::make_error_code(std::errc::file_exists),
                                       "Unable to allocate unique auto-renamed filename.");
                    return ConflictOutcome::FailItem;
                }
                destination = renamed;
                itemResult.destination = destination;
                return ConflictOutcome::ProceedNewDestination;
            }

            if (job.transferOptions.conflictPolicy == ConflictPolicy::Skip) {
                itemResult.outcome = ItemOutcome::Skipped;
                return ConflictOutcome::SkipItem;
            }

            PopulateFailedItem(itemResult, FileErrorKind::SameSourceAndDestination,
                               std::make_error_code(std::errc::invalid_argument),
                               "Source and destination identify the same underlying file.");
            return ConflictOutcome::FailItem;
        }

        // Never overwrite a directory with a non-directory or vice versa.
        const bool typeMismatch = (sourceId.isDirectory != dstId.isDirectory);
        ConflictPolicy effectivePolicy = job.transferOptions.conflictPolicy;

        if (typeMismatch) {
            if (effectivePolicy == ConflictPolicy::Skip) {
                itemResult.outcome = ItemOutcome::Skipped;
                return ConflictOutcome::SkipItem;
            }
            if (effectivePolicy == ConflictPolicy::AutoRename) {
                const fs::path renamed = GenerateAutoRenamedPath(destination.parent_path(), destination.filename(),
                                                                 sourceId.isDirectory, destinationVolume);
                if (renamed.empty()) {
                    PopulateFailedItem(itemResult, FileErrorKind::AlreadyExists,
                                       std::make_error_code(std::errc::file_exists));
                    return ConflictOutcome::FailItem;
                }
                destination = renamed;
                itemResult.destination = destination;
                return ConflictOutcome::ProceedNewDestination;
            }
            if (effectivePolicy == ConflictPolicy::Ask) {
                PromptInfo prompt;
                prompt.kind = PromptKind::TypeMismatchConflict;
                prompt.source = source;
                prompt.destination = destination;
                prompt.errorKind = dstId.isDirectory ? FileErrorKind::IsADirectory : FileErrorKind::NotADirectory;
                prompt.diagnostic =
                    "Cannot replace a directory with a file or a file with a directory; choose rename or skip.";
                prompt.sourceSize = sourceId.size;
                prompt.destinationSize = dstId.size;
                prompt.sourceIsDirectory = sourceId.isDirectory;
                prompt.destinationIsDirectory = dstId.isDirectory;
                prompt.allowedActions = {PromptAction::AutoRename, PromptAction::RenameCustom, PromptAction::Skip,
                                         PromptAction::Abort};

                const PromptDecision decision = RequestPromptDecision(job, std::move(prompt));
                if (decision.action == PromptAction::Skip) {
                    itemResult.outcome = ItemOutcome::Skipped;
                    return ConflictOutcome::SkipItem;
                }
                if (decision.action == PromptAction::AutoRename) {
                    destination = GenerateAutoRenamedPath(destination.parent_path(), destination.filename(),
                                                          sourceId.isDirectory, destinationVolume);
                    itemResult.destination = destination;
                    continue;
                }
                if (decision.action == PromptAction::RenameCustom) {
                    std::string nameDiag;
                    if (!Platform::ValidateLeafNameForVolume(decision.customNewName, destinationVolume, &nameDiag)) {
                        PopulateFailedItem(itemResult, FileErrorKind::InvalidNameForFilesystem,
                                           std::make_error_code(std::errc::invalid_argument), nameDiag);
                        return ConflictOutcome::FailItem;
                    }
                    destination = destination.parent_path() / decision.customNewName;
                    itemResult.destination = destination;
                    continue;
                }
                PopulateFailedItem(itemResult, FileErrorKind::Cancelled,
                                   std::make_error_code(std::errc::operation_canceled));
                return ConflictOutcome::AbortJob;
            }

            PopulateFailedItem(
                itemResult, dstId.isDirectory ? FileErrorKind::IsADirectory : FileErrorKind::NotADirectory,
                std::make_error_code(dstId.isDirectory ? std::errc::is_a_directory : std::errc::not_a_directory),
                "Destination exists with an incompatible entry type.");
            return ConflictOutcome::FailItem;
        }

        if (effectivePolicy == ConflictPolicy::Ask) {
            PromptInfo prompt;
            prompt.kind = PromptKind::NameConflict;
            prompt.source = source;
            prompt.destination = destination;
            prompt.errorKind = FileErrorKind::AlreadyExists;
            prompt.error = std::make_error_code(std::errc::file_exists);
            prompt.diagnostic =
                sourceId.isDirectory ? "Destination folder already exists." : "Destination file already exists.";
            prompt.sourceSize = sourceId.size;
            prompt.destinationSize = dstId.size;
            prompt.sourceIsDirectory = sourceId.isDirectory;
            prompt.destinationIsDirectory = dstId.isDirectory;
            prompt.allowedActions = {PromptAction::Overwrite, PromptAction::AutoRename, PromptAction::RenameCustom,
                                     PromptAction::Skip, PromptAction::Abort};

            const PromptDecision decision = RequestPromptDecision(job, std::move(prompt));
            switch (decision.action) {
                case PromptAction::Overwrite:
                    effectivePolicy = ConflictPolicy::Overwrite;
                    break;
                case PromptAction::AutoRename:
                    effectivePolicy = ConflictPolicy::AutoRename;
                    break;
                case PromptAction::Skip:
                    effectivePolicy = ConflictPolicy::Skip;
                    break;
                case PromptAction::RenameCustom: {
                    std::string nameDiag;
                    if (!Platform::ValidateLeafNameForVolume(decision.customNewName, destinationVolume, &nameDiag)) {
                        PopulateFailedItem(itemResult, FileErrorKind::InvalidNameForFilesystem,
                                           std::make_error_code(std::errc::invalid_argument), nameDiag);
                        return ConflictOutcome::FailItem;
                    }
                    destination = destination.parent_path() / decision.customNewName;
                    itemResult.destination = destination;
                    continue;
                }
                default:
                    PopulateFailedItem(itemResult, FileErrorKind::Cancelled,
                                       std::make_error_code(std::errc::operation_canceled));
                    return ConflictOutcome::AbortJob;
            }
        }

        if (effectivePolicy == ConflictPolicy::Refuse) {
            PopulateFailedItem(itemResult, FileErrorKind::AlreadyExists, std::make_error_code(std::errc::file_exists));
            return ConflictOutcome::FailItem;
        }

        if (effectivePolicy == ConflictPolicy::Skip) {
            itemResult.outcome = ItemOutcome::Skipped;
            return ConflictOutcome::SkipItem;
        }

        if (effectivePolicy == ConflictPolicy::AutoRename) {
            const fs::path renamed = GenerateAutoRenamedPath(destination.parent_path(), destination.filename(),
                                                             sourceId.isDirectory, destinationVolume);
            if (renamed.empty()) {
                PopulateFailedItem(itemResult, FileErrorKind::AlreadyExists,
                                   std::make_error_code(std::errc::file_exists));
                return ConflictOutcome::FailItem;
            }
            destination = renamed;
            itemResult.destination = destination;
            return ConflictOutcome::ProceedNewDestination;
        }

        if (sourceId.isDirectory && dstId.isDirectory) {
            if (!job.transferOptions.mergeDirectories) {
                PopulateFailedItem(itemResult, FileErrorKind::AlreadyExists,
                                   std::make_error_code(std::errc::file_exists),
                                   "Destination directory exists and directory merging is disabled.");
                return ConflictOutcome::FailItem;
            }
            itemResult.destination = destination;
            return ConflictOutcome::ProceedMergeDirectory;
        }

        if (effectivePolicy == ConflictPolicy::OverwriteIfNewer) {
            const std::int64_t toleranceNs = static_cast<std::int64_t>(std::max(
                sourceVolume.capabilities.timestampResolutionNs, destinationVolume.capabilities.timestampResolutionNs));
            if (sourceId.mtimeNs <= dstId.mtimeNs + toleranceNs) {
                itemResult.outcome = ItemOutcome::Skipped;
                return ConflictOutcome::SkipItem;
            }
        }

        itemResult.destination = destination;
        return ConflictOutcome::ProceedOverwriteFile;
    }
}

/// Recursively copies one entry (file, symlink, or directory) into `destination`.
/// Appends verified source identities to `manifest` when `recordManifest` is true (for cross-volume moves).
bool CopyTreeRecursive(JobRecord& job, const fs::path& source, fs::path destination, const VolumeInfo& sourceVolume,
                       const VolumeInfo& destinationVolume, std::set<DeviceFileKey>& activeDirAncestors,
                       bool recordManifest, std::vector<VerifiedSourceManifestEntry>& manifest,
                       ItemResult& rootItemResult, std::optional<ConflictOutcome> preResolvedConflict = std::nullopt) {
    if (!WaitIfPausedOrCheckCancel(job)) {
        PopulateFailedItem(rootItemResult, FileErrorKind::Cancelled,
                           std::make_error_code(std::errc::operation_canceled));
        return false;
    }

    // Validate leaf filename for destination filesystem (e.g. colons, trailing dots, AUX.txt on FAT32/exFAT/NTFS).
    std::string leafDiag;
    if (!Platform::ValidateLeafNameForVolume(destination.filename(), destinationVolume, &leafDiag)) {
        if (job.transferOptions.sanitizeIncompatibleNames) {
            const fs::path sanitizedLeaf =
                Platform::SanitizeLeafNameForVolume(destination.filename(), destinationVolume);
            rootItemResult.warnings.push_back("Renamed incompatible filename '" + destination.filename().string() +
                                              "' to '" + sanitizedLeaf.string() + "'.");
            destination = destination.parent_path() / sanitizedLeaf;
        } else {
            PopulateFailedItem(rootItemResult, FileErrorKind::InvalidNameForFilesystem,
                               std::make_error_code(std::errc::invalid_argument), leafDiag);
            return false;
        }
    }

    const bool followAll = (job.transferOptions.symlinkPolicy == SymlinkPolicy::FollowSymlinks);
    std::error_code inspectEc;
    Platform::FileIdentity srcId = Platform::InspectPath(source, followAll, inspectEc);
    if (inspectEc) {
        const FileErrorKind kind = (followAll && inspectEc == std::errc::too_many_symbolic_link_levels)
                                       ? FileErrorKind::SymlinkCycle
                                       : Platform::ClassifyError(inspectEc);
        PopulateFailedItem(rootItemResult, kind, inspectEc);
        return false;
    }

    if (srcId.isSpecial) {
        if (job.transferOptions.specialFilePolicy == SpecialFilePolicy::Skip) {
            rootItemResult.warnings.push_back("Skipped special file (FIFO/socket/device): " + source.string());
            ++job.progress.itemsCompleted;
            EmitProgressSnapshot(job, false);
            return true;
        }
        PopulateFailedItem(rootItemResult, FileErrorKind::SpecialFileUnsupported,
                           std::make_error_code(std::errc::operation_not_supported),
                           "Special files (FIFOs, sockets, device nodes) cannot be copied.");
        return false;
    }

    if (srcId.isSymlink) {
        if (job.transferOptions.symlinkPolicy == SymlinkPolicy::SkipSymlinks) {
            rootItemResult.warnings.push_back("Skipped symbolic link: " + source.string());
            ++job.progress.itemsCompleted;
            EmitProgressSnapshot(job, false);
            return true;
        }

        const ConflictOutcome conflict =
            preResolvedConflict.has_value()
                ? *preResolvedConflict
                : ResolveDestinationConflict(job, source, srcId, sourceVolume, destination, destinationVolume,
                                             recordManifest, rootItemResult);
        if (conflict == ConflictOutcome::SkipItem) {
            ++job.progress.itemsCompleted;
            EmitProgressSnapshot(job, false);
            return true;
        }
        if (conflict == ConflictOutcome::FailItem || conflict == ConflictOutcome::AbortJob) {
            return false;
        }

        std::error_code linkReadEc;
        const fs::path targetPath = fs::read_symlink(source, linkReadEc);
        if (linkReadEc) {
            PopulateFailedItem(rootItemResult, Platform::ClassifyError(linkReadEc), linkReadEc);
            return false;
        }

        const fs::path stagedLink = Platform::MakeStagingPath(destination.parent_path(), "symlink");
        std::error_code createLinkEc;
        std::error_code targetInspectEc;
        const Platform::FileIdentity resolvedTarget = Platform::InspectPath(source, true, targetInspectEc);
        if (!targetInspectEc && resolvedTarget.isDirectory) {
            fs::create_directory_symlink(targetPath, stagedLink, createLinkEc);
        } else {
            fs::create_symlink(targetPath, stagedLink, createLinkEc);
        }

        if (createLinkEc) {
            const FileErrorKind createKind = Platform::ClassifyError(createLinkEc);
            bool copyTargetFallback =
                (job.transferOptions.symlinkPolicy == SymlinkPolicy::CopyTargetOnUnsupportedFs) &&
                (createKind == FileErrorKind::SymlinkUnsupported || createKind == FileErrorKind::PermissionDenied);

            if (!copyTargetFallback && job.transferOptions.errorPolicy == ErrorPolicy::Ask &&
                (createKind == FileErrorKind::SymlinkUnsupported || createKind == FileErrorKind::PermissionDenied)) {
                PromptInfo prompt;
                prompt.kind = PromptKind::SymlinkUnsupported;
                prompt.source = source;
                prompt.destination = destination;
                prompt.errorKind = FileErrorKind::SymlinkUnsupported;
                prompt.error = createLinkEc;
                prompt.diagnostic =
                    "Destination filesystem does not support symbolic links. Copy the symlink target instead?";
                prompt.allowedActions = {PromptAction::CopySymlinkTarget, PromptAction::Skip, PromptAction::Abort};
                const PromptDecision decision = RequestPromptDecision(job, std::move(prompt));
                if (decision.action == PromptAction::CopySymlinkTarget) {
                    copyTargetFallback = true;
                } else if (decision.action == PromptAction::Skip) {
                    rootItemResult.warnings.push_back("Skipped unsupported symbolic link: " + source.string());
                    ++job.progress.itemsCompleted;
                    return true;
                } else {
                    PopulateFailedItem(rootItemResult, FileErrorKind::Cancelled,
                                       std::make_error_code(std::errc::operation_canceled));
                    return false;
                }
            }

            if (copyTargetFallback) {
                if (targetInspectEc) {
                    PopulateFailedItem(rootItemResult, Platform::ClassifyError(targetInspectEc), targetInspectEc,
                                       "Broken symbolic link cannot be dereferenced onto symlink-unsupported volume.");
                    return false;
                }
                rootItemResult.warnings.push_back("Target volume rejected symlink '" + source.filename().string() +
                                                  "'; copied target content instead.");
                const SymlinkPolicy savedPolicy = job.transferOptions.symlinkPolicy;
                job.transferOptions.symlinkPolicy = SymlinkPolicy::FollowSymlinks;
                const bool ok = CopyTreeRecursive(job, source, destination, sourceVolume, destinationVolume,
                                                  activeDirAncestors, false, manifest, rootItemResult, conflict);
                job.transferOptions.symlinkPolicy = savedPolicy;
                if (ok && recordManifest) {
                    manifest.push_back({.path = source, .identity = srcId, .isDirectory = false});
                }
                return ok;
            }

            PopulateFailedItem(rootItemResult, FileErrorKind::SymlinkUnsupported, createLinkEc);
            return false;
        }

        const std::error_code publishEc = (conflict == ConflictOutcome::ProceedOverwriteFile)
                                              ? Platform::AtomicRenameReplace(stagedLink, destination)
                                              : Platform::AtomicRenameNoReplace(stagedLink, destination);
        if (publishEc) {
            std::error_code rmEc;
            fs::remove(stagedLink, rmEc);
            PopulateFailedItem(rootItemResult, Platform::ClassifyError(publishEc), publishEc);
            return false;
        }

        if (recordManifest) {
            manifest.push_back({.path = source, .identity = srcId, .isDirectory = false});
        }
        ++job.progress.itemsCompleted;
        EmitProgressSnapshot(job, false);
        return true;
    }

    if (srcId.isRegularFile) {
        const ConflictOutcome conflict =
            preResolvedConflict.has_value()
                ? *preResolvedConflict
                : ResolveDestinationConflict(job, source, srcId, sourceVolume, destination, destinationVolume,
                                             recordManifest, rootItemResult);
        if (conflict == ConflictOutcome::SkipItem) {
            job.progress.totalBytesCompleted += srcId.size;
            ++job.progress.itemsCompleted;
            EmitProgressSnapshot(job, false);
            return true;
        }
        if (conflict == ConflictOutcome::FailItem || conflict == ConflictOutcome::AbortJob) {
            return false;
        }

        job.progress.currentSource = source;
        job.progress.currentDestination = destination;
        job.progress.currentFileBytesCopied = 0;
        job.progress.currentFileTotalBytes = srcId.size;
        EmitProgressSnapshot(job, false);

        const std::uintmax_t baseTotalCompleted = job.progress.totalBytesCompleted;
        const fs::path stagedFile = Platform::MakeStagingPath(destination.parent_path(), "file");

        TransferOptions effectiveCopyOptions = job.transferOptions;
        if (recordManifest && effectiveCopyOptions.durability == DurabilityMode::Auto) {
            // Cross-volume moves must flush destination file buffers before unlinking the original source.
            effectiveCopyOptions.durability = DurabilityMode::StrictSync;
        }

        const auto handleChunkProgress = [&job, baseTotalCompleted](std::uintmax_t fileCopied,
                                                                    std::uintmax_t fileTotal) -> bool {
            if (!WaitIfPausedOrCheckCancel(job)) {
                return false;
            }
            job.progress.currentFileBytesCopied = fileCopied;
            job.progress.currentFileTotalBytes = fileTotal;
            job.progress.totalBytesCompleted = baseTotalCompleted + fileCopied;
            if (job.progress.totalBytesCompleted > job.progress.totalBytes) {
                job.progress.totalBytes = job.progress.totalBytesCompleted;
            }
            EmitProgressSnapshot(job, false);
            return true;
        };

        Platform::CopyFileOutcome copyOutcome = Platform::CopyRegularFileToStaging(
            source, stagedFile, destinationVolume, effectiveCopyOptions, handleChunkProgress);
        if (!copyOutcome.Succeeded()) {
            job.progress.totalBytesCompleted = baseTotalCompleted;
            PopulateFailedItem(rootItemResult, copyOutcome.errorKind, copyOutcome.error, copyOutcome.diagnostic);
            return false;
        }

        for (auto& warning : copyOutcome.warnings) {
            rootItemResult.warnings.push_back(std::move(warning));
        }

        if (copyOutcome.sourceChangedDuringCopy) {
            if (recordManifest) {
                std::error_code rmEc;
                fs::remove(stagedFile, rmEc);
                PopulateFailedItem(rootItemResult, FileErrorKind::SourceModifiedDuringTransfer,
                                   std::make_error_code(std::errc::device_or_resource_busy),
                                   "Source file changed while being moved across volumes; original left intact.");
                return false;
            }
            rootItemResult.warnings.push_back("Source file was modified concurrently during copy: " + source.string());
        }

        const std::error_code publishEc = (conflict == ConflictOutcome::ProceedOverwriteFile)
                                              ? Platform::AtomicRenameReplace(stagedFile, destination)
                                              : Platform::AtomicRenameNoReplace(stagedFile, destination);
        if (publishEc) {
            std::error_code rmEc;
            fs::remove(stagedFile, rmEc);
            if (rmEc) {
                rootItemResult.leftoverPath = stagedFile;
                rootItemResult.cleanupError = rmEc;
            }
            PopulateFailedItem(rootItemResult, Platform::ClassifyError(publishEc), publishEc);
            return false;
        }

        if (effectiveCopyOptions.durability == DurabilityMode::StrictSync || destinationVolume.capabilities.removable ||
            destinationVolume.capabilities.ejectable) {
            (void)Platform::SyncDirectory(destination.parent_path());
        }

        if (recordManifest) {
            manifest.push_back({.path = source, .identity = copyOutcome.sourceIdentity, .isDirectory = false});
        }
        job.progress.totalBytesCompleted = baseTotalCompleted + copyOutcome.bytesCopied;
        ++job.progress.itemsCompleted;
        EmitProgressSnapshot(job, false);
        return true;
    }

    if (srcId.isDirectory) {
        if (IsDestinationInsideSourceDirectory(srcId, destination.parent_path())) {
            PopulateFailedItem(rootItemResult, FileErrorKind::DirectoryIntoSelf,
                               std::make_error_code(std::errc::invalid_argument),
                               "Cannot copy or move a directory into itself or one of its descendants.");
            return false;
        }

        const DeviceFileKey dirKey{srcId.volumeId, srcId.fileId};
        if (srcId.fileId != 0 && !activeDirAncestors.insert(dirKey).second) {
            PopulateFailedItem(rootItemResult, FileErrorKind::SymlinkCycle,
                               std::make_error_code(std::errc::too_many_symbolic_link_levels),
                               "Cyclic directory link detected at " + source.string());
            return false;
        }
        auto eraseGuard = [&activeDirAncestors, &srcId, &dirKey]() {
            if (srcId.fileId != 0) {
                activeDirAncestors.erase(dirKey);
            }
        };

        const ConflictOutcome conflict =
            preResolvedConflict.has_value()
                ? *preResolvedConflict
                : ResolveDestinationConflict(job, source, srcId, sourceVolume, destination, destinationVolume,
                                             recordManifest, rootItemResult);
        if (conflict == ConflictOutcome::SkipItem) {
            eraseGuard();
            ++job.progress.itemsCompleted;
            EmitProgressSnapshot(job, false);
            return true;
        }
        if (conflict == ConflictOutcome::FailItem || conflict == ConflictOutcome::AbortJob) {
            eraseGuard();
            return false;
        }

        const bool mergingExistingDir = (conflict == ConflictOutcome::ProceedMergeDirectory);
        const fs::path workingDir =
            mergingExistingDir ? destination : Platform::MakeStagingPath(destination.parent_path(), "dir");

        if (!mergingExistingDir) {
            std::error_code mkdirEc;
            if (!fs::create_directory(workingDir, mkdirEc)) {
                eraseGuard();
                PopulateFailedItem(rootItemResult, Platform::ClassifyError(mkdirEc),
                                   mkdirEc ? mkdirEc : std::make_error_code(std::errc::file_exists));
                return false;
            }
            // Keep workingDir owner-writable (0700) while populating children, even when source dir is 0555 read-only.
            std::error_code permEc;
            fs::permissions(workingDir, fs::perms::owner_all, fs::perm_options::replace, permEc);
        }

        if (recordManifest) {
            manifest.push_back({.path = source, .identity = srcId, .isDirectory = true});
        }
        ++job.progress.itemsCompleted;
        job.progress.currentSource = source;
        job.progress.currentDestination = destination;
        EmitProgressSnapshot(job, false);

        std::error_code iterEc;
        std::vector<fs::path> children;
        for (fs::directory_iterator it(source, iterEc); !iterEc && it != fs::directory_iterator{};
             it.increment(iterEc)) {
            children.push_back(it->path());
        }
        if (iterEc) {
            if (!mergingExistingDir) {
                std::error_code rmEc;
                fs::remove_all(workingDir, rmEc);
                if (rmEc) {
                    rootItemResult.leftoverPath = workingDir;
                    rootItemResult.cleanupError = rmEc;
                }
            }
            eraseGuard();
            PopulateFailedItem(rootItemResult, Platform::ClassifyError(iterEc), iterEc);
            return false;
        }

        for (const fs::path& childSource : children) {
            const fs::path childDest = workingDir / childSource.filename();
            if (!CopyTreeRecursive(job, childSource, childDest, sourceVolume, destinationVolume, activeDirAncestors,
                                   recordManifest, manifest, rootItemResult)) {
                if (!mergingExistingDir && !Platform::IsDisconnectOrMediaError(rootItemResult.errorKind)) {
                    // Restore owner write bits on staged subdirectories before cleaning up a failed read-only tree.
                    std::error_code walkEc;
                    for (fs::recursive_directory_iterator rit(workingDir, walkEc);
                         !walkEc && rit != fs::recursive_directory_iterator{}; rit.increment(walkEc)) {
                        Platform::ClearReadOnlyAttribute(rit->path());
                    }
                    Platform::ClearReadOnlyAttribute(workingDir);
                    std::error_code rmEc;
                    fs::remove_all(workingDir, rmEc);
                    if (rmEc) {
                        rootItemResult.leftoverPath = workingDir;
                        rootItemResult.cleanupError = rmEc;
                    }
                } else if (!mergingExistingDir) {
                    rootItemResult.leftoverPath = workingDir;
                }
                eraseGuard();
                return false;
            }
        }

        // Apply final directory permissions & modification timestamp bottom-up after all children exist.
        Platform::ApplyDirectoryMetadata(workingDir, srcId, job.transferOptions, rootItemResult.warnings);

        if (!mergingExistingDir) {
            const std::error_code publishEc = Platform::AtomicRenameNoReplace(workingDir, destination);
            if (publishEc) {
                if (!Platform::IsDisconnectOrMediaError(Platform::ClassifyError(publishEc))) {
                    Platform::ClearReadOnlyAttribute(workingDir);
                    std::error_code rmEc;
                    fs::remove_all(workingDir, rmEc);
                    if (rmEc) {
                        rootItemResult.leftoverPath = workingDir;
                        rootItemResult.cleanupError = rmEc;
                    }
                } else {
                    rootItemResult.leftoverPath = workingDir;
                }
                eraseGuard();
                PopulateFailedItem(rootItemResult, Platform::ClassifyError(publishEc), publishEc);
                return false;
            }
        }

        if (job.transferOptions.durability == DurabilityMode::StrictSync || destinationVolume.capabilities.removable ||
            destinationVolume.capabilities.ejectable) {
            (void)Platform::SyncDirectory(destination.parent_path());
        }

        eraseGuard();
        return true;
    }

    PopulateFailedItem(rootItemResult, FileErrorKind::Unknown,
                       std::make_error_code(std::errc::operation_not_supported));
    return false;
}

bool DeleteTreePermanentRecursive(JobRecord& job, const fs::path& target, std::set<DeviceFileKey>& activeDirAncestors,
                                  ItemResult& itemResult) {
    if (!WaitIfPausedOrCheckCancel(job)) {
        PopulateFailedItem(itemResult, FileErrorKind::Cancelled, std::make_error_code(std::errc::operation_canceled));
        return false;
    }

    std::error_code inspectEc;
    const Platform::FileIdentity id = Platform::InspectPath(target, false, inspectEc);
    if (inspectEc) {
        PopulateFailedItem(itemResult, Platform::ClassifyError(inspectEc), inspectEc);
        return false;
    }

    // Never recurse into symlinks or Windows directory junctions/mount points.
    if (!id.isDirectory || id.isSymlink) {
        job.progress.currentSource = target;
        const std::error_code rmEc =
            Platform::RemoveLinkOrEmptyDirectoryNoFollow(target, job.transferOptions.clearReadOnlyOnDelete);
        if (rmEc) {
            PopulateFailedItem(itemResult, Platform::ClassifyError(rmEc), rmEc);
            return false;
        }
        if (id.isRegularFile) {
            job.progress.totalBytesCompleted += id.size;
        }
        ++job.progress.itemsCompleted;
        EmitProgressSnapshot(job, false);
        return true;
    }

    const DeviceFileKey dirKey{id.volumeId, id.fileId};
    if (id.fileId != 0 && !activeDirAncestors.insert(dirKey).second) {
        PopulateFailedItem(itemResult, FileErrorKind::SymlinkCycle,
                           std::make_error_code(std::errc::too_many_symbolic_link_levels));
        return false;
    }

    if (job.transferOptions.clearReadOnlyOnDelete && id.isReadOnly) {
        Platform::ClearReadOnlyAttribute(target);
    }

    std::error_code iterEc;
    std::vector<fs::path> children;
    for (fs::directory_iterator it(target, iterEc); !iterEc && it != fs::directory_iterator{}; it.increment(iterEc)) {
        children.push_back(it->path());
    }
    if (iterEc) {
        if (id.fileId != 0) {
            activeDirAncestors.erase(dirKey);
        }
        PopulateFailedItem(itemResult, Platform::ClassifyError(iterEc), iterEc);
        return false;
    }

    const bool allChildrenDeleted = std::ranges::all_of(children, [&](const fs::path& child) {
        return DeleteTreePermanentRecursive(job, child, activeDirAncestors, itemResult);
    });
    if (!allChildrenDeleted) {
        if (id.fileId != 0) {
            activeDirAncestors.erase(dirKey);
        }
        return false;
    }

    if (id.fileId != 0) {
        activeDirAncestors.erase(dirKey);
    }

    job.progress.currentSource = target;
    const std::error_code rmdirEc =
        Platform::RemoveLinkOrEmptyDirectoryNoFollow(target, job.transferOptions.clearReadOnlyOnDelete);
    if (rmdirEc) {
        PopulateFailedItem(itemResult, Platform::ClassifyError(rmdirEc), rmdirEc);
        return false;
    }

    ++job.progress.itemsCompleted;
    EmitProgressSnapshot(job, false);
    return true;
}

JobOutcome ComputeOverallJobOutcome(const JobRecord& job, const std::vector<ItemResult>& results) {
    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        return JobOutcome::Cancelled;
    }
    bool anyCompleted = false;
    bool anySkipped = false;
    bool anyFailed = false;
    bool anyCancelled = false;

    for (const auto& r : results) {
        switch (r.outcome) {
            case ItemOutcome::Completed:
                anyCompleted = true;
                break;
            case ItemOutcome::Skipped:
                anySkipped = true;
                break;
            case ItemOutcome::Cancelled:
                anyCancelled = true;
                break;
            case ItemOutcome::Failed:
                anyFailed = true;
                break;
        }
    }

    if (anyCancelled) {
        return JobOutcome::Cancelled;
    }
    if (!anyFailed) {
        return JobOutcome::Completed;
    }
    if (anyCompleted || anySkipped) {
        return JobOutcome::PartiallyCompleted;
    }
    return JobOutcome::Failed;
}

void ExecuteCopyOrMoveJob(JobRecord& job, AsyncFileManagerResultEvent& resultEvent) {
    const bool isMove = (job.operation == OperationKind::Move);
    if (job.sources.empty()) {
        resultEvent.outcome = JobOutcome::Failed;
        resultEvent.errorKind = FileErrorKind::InvalidArgument;
        resultEvent.error = std::make_error_code(std::errc::invalid_argument);
        resultEvent.diagnostic = "No source paths supplied.";
        return;
    }

    const fs::path destParent =
        job.destinationIsExactItemPath
            ? (job.destinationPath.parent_path().empty() ? fs::path{"."} : job.destinationPath.parent_path())
            : job.destinationPath;

    job.progress.phase = TransferPhase::ScanningPreflight;
    EmitProgressSnapshot(job, true);

    std::error_code parentEc;
    const Platform::FileIdentity initialDestParentId = Platform::InspectPath(destParent, true, parentEc);
    if (parentEc || !initialDestParentId.isDirectory) {
        resultEvent.outcome = JobOutcome::Failed;
        resultEvent.errorKind = parentEc ? Platform::ClassifyError(parentEc) : FileErrorKind::NotADirectory;
        resultEvent.error = parentEc ? parentEc : std::make_error_code(std::errc::not_a_directory);
        resultEvent.diagnostic = "Destination parent directory does not exist or is not a directory.";
        return;
    }

    PreflightPlan plan;
    plan.destinationParentIdentity = initialDestParentId;
    std::error_code volEc;
    plan.destinationVolume = Platform::QueryVolumeInfo(destParent, volEc);
    if (volEc) {
        resultEvent.outcome = JobOutcome::Failed;
        resultEvent.errorKind = Platform::ClassifyError(volEc);
        resultEvent.error = volEc;
        resultEvent.diagnostic = "Failed to query destination volume metadata.";
        return;
    }

    if (plan.destinationVolume.capabilities.readOnly) {
        resultEvent.outcome = JobOutcome::Failed;
        resultEvent.errorKind = FileErrorKind::ReadOnlyFilesystem;
        resultEvent.error = std::make_error_code(std::errc::read_only_file_system);
        resultEvent.diagnostic = "Destination volume is mounted read-only.";
        return;
    }

    const std::vector<bool> overlaps =
        isMove ? FindOverlappingSources(job.sources) : std::vector<bool>(job.sources.size(), false);

    for (std::size_t i = 0; i < job.sources.size(); ++i) {
        if (overlaps[i]) {
            continue;
        }
        const fs::path src = StripTrailingSeparators(job.sources[i]);
        std::error_code srcIdEc;
        const Platform::FileIdentity srcId = Platform::InspectPath(src, false, srcIdEc);
        const bool sameVolMove = isMove && !job.transferOptions.forceCopyDeleteMove && !srcIdEc &&
                                 (srcId.volumeId == initialDestParentId.volumeId);
        std::set<DeviceFileKey> activeAncestors;
        ScanEntryForPreflight(job, src, activeAncestors, sameVolMove, plan);
        if (plan.fatalErrorKind != FileErrorKind::None || job.cancelRequested.load(std::memory_order_relaxed)) {
            break;
        }
    }

    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        resultEvent.outcome = JobOutcome::Cancelled;
        resultEvent.errorKind = FileErrorKind::Cancelled;
        resultEvent.error = std::make_error_code(std::errc::operation_canceled);
        return;
    }

    if (plan.fatalErrorKind != FileErrorKind::None) {
        resultEvent.outcome = JobOutcome::Failed;
        resultEvent.errorKind = plan.fatalErrorKind;
        resultEvent.error = plan.fatalError;
        resultEvent.diagnostic = plan.fatalDiagnostic;
        return;
    }

    // Check available space before starting multi-gigabyte copy or cross-volume move.
    if (job.transferOptions.checkFreeSpace && plan.requiredTargetBytes > 0 &&
        plan.destinationVolume.availableBytes > 0) {
        while (plan.requiredTargetBytes > plan.destinationVolume.availableBytes) {
            const std::string spaceDiag = "Insufficient free space on destination volume (required ~" +
                                          std::to_string(plan.requiredTargetBytes) + " bytes, available " +
                                          std::to_string(plan.destinationVolume.availableBytes) + " bytes).";
            if (job.transferOptions.errorPolicy == ErrorPolicy::Ask) {
                PromptInfo prompt;
                prompt.kind = PromptKind::ItemError;
                prompt.destination = destParent;
                prompt.errorKind = FileErrorKind::InsufficientSpace;
                prompt.error = std::make_error_code(std::errc::no_space_on_device);
                prompt.diagnostic = spaceDiag;
                prompt.allowedActions = {PromptAction::Retry, PromptAction::Abort};
                const PromptDecision decision = RequestPromptDecision(job, std::move(prompt));
                if (decision.action == PromptAction::Retry) {
                    plan.destinationVolume = Platform::QueryVolumeInfo(destParent, volEc);
                    continue;
                }
            }
            resultEvent.outcome = JobOutcome::Failed;
            resultEvent.errorKind = FileErrorKind::InsufficientSpace;
            resultEvent.error = std::make_error_code(std::errc::no_space_on_device);
            resultEvent.diagnostic = spaceDiag;
            return;
        }
    }

    job.progress.totalItems = std::max<std::size_t>(plan.totalItems, job.sources.size());
    job.progress.totalBytes = plan.totalLogicalBytes;
    job.progress.phase = TransferPhase::Running;
    StartOrResumeActiveClock(job);
    EmitProgressSnapshot(job, true);

    resultEvent.itemResults.reserve(job.sources.size());

    for (std::size_t idx = 0; idx < job.sources.size(); ++idx) {
        const fs::path rawSource = job.sources[idx];
        const fs::path source = StripTrailingSeparators(rawSource);
        const fs::path initialTarget = job.destinationIsExactItemPath ? StripTrailingSeparators(job.destinationPath)
                                                                      : (destParent / source.filename());

        if (overlaps[idx]) {
            ItemResult overlapResult;
            overlapResult.source = source;
            overlapResult.destination = initialTarget;
            PopulateFailedItem(overlapResult, FileErrorKind::InvalidArgument,
                               std::make_error_code(std::errc::invalid_argument),
                               "Source overlaps with another entry in the same batch.");
            resultEvent.itemResults.push_back(std::move(overlapResult));
            if (job.transferOptions.errorPolicy == ErrorPolicy::AbortOnFirstError) {
                break;
            }
            continue;
        }

        for (;;) {
            ItemResult itemResult;
            itemResult.source = source;
            itemResult.destination = initialTarget;

            if (!WaitIfPausedOrCheckCancel(job)) {
                PopulateFailedItem(itemResult, FileErrorKind::Cancelled,
                                   std::make_error_code(std::errc::operation_canceled));
                resultEvent.itemResults.push_back(std::move(itemResult));
                break;
            }

            // Guard against surprise unmount of a mount point (e.g. /mnt/usb reverting to local root disk).
            std::error_code mountCheckEc;
            const Platform::FileIdentity currentDestParentId = Platform::InspectPath(destParent, true, mountCheckEc);
            if (mountCheckEc || currentDestParentId.volumeId != initialDestParentId.volumeId) {
                const FileErrorKind mountKind =
                    mountCheckEc ? Platform::ClassifyError(mountCheckEc) : FileErrorKind::MountPointChanged;
                PopulateFailedItem(itemResult,
                                   mountKind == FileErrorKind::NotFound ? FileErrorKind::DeviceDisconnected : mountKind,
                                   mountCheckEc ? mountCheckEc : std::make_error_code(std::errc::no_such_device),
                                   "Destination mount point disappeared or changed underlying device during transfer.");
                resultEvent.itemResults.push_back(std::move(itemResult));
                break;
            }

            if (!IsNonRootSourcePath(source) || initialTarget.empty() || initialTarget.filename().empty() ||
                initialTarget.filename() == "." || initialTarget.filename() == "..") {
                PopulateFailedItem(itemResult, FileErrorKind::InvalidArgument,
                                   std::make_error_code(std::errc::invalid_argument),
                                   "Invalid source or destination path.");
            } else {
                std::error_code srcInspectEc;
                const Platform::FileIdentity srcId = Platform::InspectPath(source, false, srcInspectEc);
                if (srcInspectEc) {
                    PopulateFailedItem(itemResult, Platform::ClassifyError(srcInspectEc), srcInspectEc);
                } else {
                    std::error_code srcVolEc;
                    const VolumeInfo srcVolume = Platform::QueryVolumeInfo(source, srcVolEc);
                    fs::path resolvedTarget = initialTarget;

                    std::optional<ConflictOutcome> preResolvedForFallback;
                    bool handledViaFastMove = false;
                    if (isMove && !job.transferOptions.forceCopyDeleteMove) {
                        std::string nameDiag;
                        bool leafValid = Platform::ValidateLeafNameForVolume(resolvedTarget.filename(),
                                                                             plan.destinationVolume, &nameDiag);
                        if (!leafValid && job.transferOptions.sanitizeIncompatibleNames) {
                            resolvedTarget =
                                resolvedTarget.parent_path() /
                                Platform::SanitizeLeafNameForVolume(resolvedTarget.filename(), plan.destinationVolume);
                            itemResult.destination = resolvedTarget;
                            leafValid = true;
                        }

                        if (!leafValid) {
                            PopulateFailedItem(itemResult, FileErrorKind::InvalidNameForFilesystem,
                                               std::make_error_code(std::errc::invalid_argument), nameDiag);
                            handledViaFastMove = true;
                        } else if (srcId.isDirectory &&
                                   IsDestinationInsideSourceDirectory(srcId, resolvedTarget.parent_path())) {
                            PopulateFailedItem(itemResult, FileErrorKind::DirectoryIntoSelf,
                                               std::make_error_code(std::errc::invalid_argument),
                                               "Cannot move a directory into itself or one of its descendants.");
                            handledViaFastMove = true;
                        } else {
                            const ConflictOutcome moveConflict =
                                ResolveDestinationConflict(job, source, srcId, srcVolume, resolvedTarget,
                                                           plan.destinationVolume, true, itemResult);
                            if (moveConflict == ConflictOutcome::SkipItem) {
                                handledViaFastMove = true;
                            } else if (moveConflict == ConflictOutcome::FailItem ||
                                       moveConflict == ConflictOutcome::AbortJob) {
                                handledViaFastMove = true;
                            } else if (moveConflict == ConflictOutcome::ProceedCaseOnlyRename) {
                                const std::error_code caseEc = Platform::CaseOnlyRename(source, resolvedTarget, srcId);
                                if (!caseEc) {
                                    itemResult.outcome = ItemOutcome::Completed;
                                    itemResult.destination = resolvedTarget;
                                    ++job.progress.itemsCompleted;
                                    EmitProgressSnapshot(job, false);
                                } else {
                                    PopulateFailedItem(itemResult, Platform::ClassifyError(caseEc), caseEc);
                                }
                                handledViaFastMove = true;
                            } else if (moveConflict != ConflictOutcome::ProceedMergeDirectory) {
                                // Attempt atomic same-volume rename first (never merges directories; falls back on
                                // EXDEV).
                                const std::error_code renameEc =
                                    (moveConflict == ConflictOutcome::ProceedOverwriteFile)
                                        ? Platform::AtomicRenameReplace(source, resolvedTarget)
                                        : Platform::AtomicRenameNoReplace(source, resolvedTarget);
                                if (!renameEc) {
                                    if (job.transferOptions.durability == DurabilityMode::StrictSync ||
                                        plan.destinationVolume.capabilities.removable) {
                                        (void)Platform::SyncDirectory(resolvedTarget.parent_path());
                                    }
                                    itemResult.outcome = ItemOutcome::Completed;
                                    itemResult.destination = resolvedTarget;
                                    if (srcId.isRegularFile) {
                                        job.progress.totalBytesCompleted += srcId.size;
                                    }
                                    ++job.progress.itemsCompleted;
                                    EmitProgressSnapshot(job, false);
                                    handledViaFastMove = true;
                                } else if (Platform::ClassifyError(renameEc) != FileErrorKind::CrossVolumeNotAllowed) {
                                    PopulateFailedItem(itemResult, Platform::ClassifyError(renameEc), renameEc);
                                    handledViaFastMove = true;
                                } else if (!job.transferOptions.allowCrossVolumeMove) {
                                    PopulateFailedItem(itemResult, FileErrorKind::CrossVolumeNotAllowed, renameEc,
                                                       "Cross-volume move is disabled in TransferOptions.");
                                    handledViaFastMove = true;
                                } else {
                                    preResolvedForFallback = moveConflict;
                                }
                            } else if (!job.transferOptions.allowCrossVolumeMove &&
                                       srcId.volumeId != plan.destinationVolume.volumeId) {
                                PopulateFailedItem(itemResult, FileErrorKind::CrossVolumeNotAllowed,
                                                   std::make_error_code(std::errc::cross_device_link),
                                                   "Cross-volume directory merge move is disabled in TransferOptions.");
                                handledViaFastMove = true;
                            } else {
                                preResolvedForFallback = moveConflict;
                            }
                        }
                    }

                    if (!handledViaFastMove) {
                        std::set<DeviceFileKey> activeAncestors;
                        std::vector<VerifiedSourceManifestEntry> manifest;
                        const bool copiedOk =
                            CopyTreeRecursive(job, source, resolvedTarget, srcVolume, plan.destinationVolume,
                                              activeAncestors, isMove, manifest, itemResult, preResolvedForFallback);
                        if (copiedOk) {
                            if (isMove) {
                                job.progress.phase = TransferPhase::RemovingSource;
                                EmitProgressSnapshot(job, true);

                                if (job.transferOptions.clearReadOnlyOnDelete) {
                                    // On POSIX, unlinking a child requires write permission on its parent directory.
                                    // Enable owner write on verified manifest directories without touching file ctimes.
                                    for (const auto& entry : manifest) {
                                        if (entry.isDirectory && entry.identity.isReadOnly) {
                                            std::error_code dirCheckEc;
                                            const Platform::FileIdentity curDirId =
                                                Platform::InspectPath(entry.path, false, dirCheckEc);
                                            if (!dirCheckEc && curDirId.SameEntry(entry.identity) &&
                                                curDirId.isDirectory) {
                                                Platform::ClearReadOnlyAttribute(entry.path);
                                            }
                                        }
                                    }
                                }

                                for (auto it = manifest.rbegin(); it != manifest.rend(); ++it) {
                                    std::error_code rmEc;
                                    if (it->isDirectory || it->identity.isSymlink) {
                                        rmEc = Platform::RemoveLinkOrEmptyDirectoryNoFollow(
                                            it->path, job.transferOptions.clearReadOnlyOnDelete);
                                    } else {
                                        rmEc = Platform::RemoveVerifiedRegularFile(
                                            it->path, it->identity, job.transferOptions.clearReadOnlyOnDelete);
                                    }
                                    if (rmEc) {
                                        if (itemResult.leftoverPath.empty()) {
                                            itemResult.leftoverPath = it->path;
                                            itemResult.cleanupError = rmEc;
                                        }
                                        itemResult.warnings.push_back("Could not remove source entry '" +
                                                                      it->path.string() +
                                                                      "' after cross-volume copy: " + rmEc.message());
                                    }
                                }

                                job.progress.phase = TransferPhase::Running;
                            }
                            itemResult.outcome = ItemOutcome::Completed;
                        }
                    }
                }
            }

            if (itemResult.outcome == ItemOutcome::Failed || itemResult.outcome == ItemOutcome::Cancelled) {
                bool retryCurrentItem = false;
                const bool keepGoing = HandleRecoverableItemFailure(job, itemResult, retryCurrentItem);
                if (retryCurrentItem) {
                    continue;
                }
                resultEvent.itemResults.push_back(std::move(itemResult));
                if (!keepGoing) {
                    break;
                }
            } else {
                resultEvent.itemResults.push_back(std::move(itemResult));
            }
            break;
        }

        if (job.cancelRequested.load(std::memory_order_relaxed)) {
            break;
        }
        if (!resultEvent.itemResults.empty() &&
            Platform::IsDisconnectOrMediaError(resultEvent.itemResults.back().errorKind)) {
            break;
        }
        if (!resultEvent.itemResults.empty() && resultEvent.itemResults.back().outcome == ItemOutcome::Failed &&
            job.transferOptions.errorPolicy == ErrorPolicy::AbortOnFirstError) {
            break;
        }
    }

    PauseActiveClock(job);
    job.progress.phase = TransferPhase::Completed;
    EmitProgressSnapshot(job, true);

    resultEvent.bytesTransferred = job.progress.totalBytesCompleted;
    resultEvent.outcome = ComputeOverallJobOutcome(job, resultEvent.itemResults);
    const auto failedIt = std::ranges::find_if(resultEvent.itemResults, [](const ItemResult& r) {
        return r.outcome == ItemOutcome::Failed || r.outcome == ItemOutcome::Cancelled;
    });
    if (failedIt != resultEvent.itemResults.end()) {
        resultEvent.errorKind = failedIt->errorKind;
        resultEvent.error = failedIt->error;
        resultEvent.diagnostic = failedIt->diagnostic;
    }
}

void ExecuteDeleteOrTrashJob(JobRecord& job, AsyncFileManagerResultEvent& resultEvent) {
    const bool isTrash = (job.operation == OperationKind::Trash);
    if (job.sources.empty()) {
        resultEvent.outcome = JobOutcome::Failed;
        resultEvent.errorKind = FileErrorKind::InvalidArgument;
        resultEvent.error = std::make_error_code(std::errc::invalid_argument);
        resultEvent.diagnostic = "No paths supplied for deletion.";
        return;
    }

    const std::vector<bool> overlaps = FindOverlappingSources(job.sources);
    job.progress.totalItems = job.sources.size();
    job.progress.phase = TransferPhase::Running;
    StartOrResumeActiveClock(job);
    EmitProgressSnapshot(job, true);

    resultEvent.itemResults.reserve(job.sources.size());

    for (std::size_t idx = 0; idx < job.sources.size(); ++idx) {
        const fs::path source = StripTrailingSeparators(job.sources[idx]);
        if (overlaps[idx]) {
            ItemResult overlapResult;
            overlapResult.source = source;
            PopulateFailedItem(overlapResult, FileErrorKind::InvalidArgument,
                               std::make_error_code(std::errc::invalid_argument),
                               "Overlapping or duplicate source entry in delete batch.");
            resultEvent.itemResults.push_back(std::move(overlapResult));
            if (job.transferOptions.errorPolicy == ErrorPolicy::AbortOnFirstError) {
                break;
            }
            continue;
        }

        for (;;) {
            ItemResult itemResult;
            itemResult.source = source;

            if (!WaitIfPausedOrCheckCancel(job)) {
                PopulateFailedItem(itemResult, FileErrorKind::Cancelled,
                                   std::make_error_code(std::errc::operation_canceled));
                resultEvent.itemResults.push_back(std::move(itemResult));
                break;
            }

            if (!IsNonRootSourcePath(source)) {
                PopulateFailedItem(itemResult, FileErrorKind::InvalidArgument,
                                   std::make_error_code(std::errc::invalid_argument),
                                   "Refusing to delete empty or root filesystem path.");
            } else if (isTrash) {
                job.progress.currentSource = source;
                EmitProgressSnapshot(job, false);

                const Platform::TrashOutcome trashed = Platform::MoveToSystemTrash(
                    source, [&job]() { return job.cancelRequested.load(std::memory_order_relaxed); });

                if (trashed.Succeeded()) {
                    itemResult.outcome = ItemOutcome::Completed;
                    itemResult.destination = trashed.trashedPath;
                    ++job.progress.itemsCompleted;
                    EmitProgressSnapshot(job, false);
                } else if (trashed.errorKind == FileErrorKind::TrashUnavailable &&
                           job.transferOptions.errorPolicy == ErrorPolicy::Ask) {
                    PromptInfo prompt;
                    prompt.kind = PromptKind::TrashUnavailable;
                    prompt.source = source;
                    prompt.errorKind = FileErrorKind::TrashUnavailable;
                    prompt.error = trashed.error;
                    prompt.diagnostic = trashed.diagnostic.empty()
                                            ? "System Trash is unavailable on this volume. Delete permanently instead?"
                                            : trashed.diagnostic;
                    prompt.allowedActions = {PromptAction::DeletePermanently, PromptAction::Skip, PromptAction::Abort};

                    const PromptDecision decision = RequestPromptDecision(job, std::move(prompt));
                    if (decision.action == PromptAction::DeletePermanently) {
                        std::set<DeviceFileKey> activeAncestors;
                        if (DeleteTreePermanentRecursive(job, source, activeAncestors, itemResult)) {
                            itemResult.outcome = ItemOutcome::Completed;
                            itemResult.warnings.emplace_back("Permanently deleted after Trash was unavailable.");
                        }
                    } else if (decision.action == PromptAction::Skip) {
                        itemResult.outcome = ItemOutcome::Skipped;
                    } else {
                        PopulateFailedItem(itemResult, FileErrorKind::Cancelled,
                                           std::make_error_code(std::errc::operation_canceled));
                    }
                } else {
                    PopulateFailedItem(itemResult, trashed.errorKind, trashed.error, trashed.diagnostic);
                }
            } else {
                std::set<DeviceFileKey> activeAncestors;
                if (DeleteTreePermanentRecursive(job, source, activeAncestors, itemResult)) {
                    itemResult.outcome = ItemOutcome::Completed;
                }
            }

            if (itemResult.outcome == ItemOutcome::Failed || itemResult.outcome == ItemOutcome::Cancelled) {
                bool retryItem = false;
                const bool keepGoing = HandleRecoverableItemFailure(job, itemResult, retryItem);
                if (retryItem) {
                    continue;
                }
                resultEvent.itemResults.push_back(std::move(itemResult));
                if (!keepGoing) {
                    break;
                }
            } else {
                resultEvent.itemResults.push_back(std::move(itemResult));
            }
            break;
        }

        if (job.cancelRequested.load(std::memory_order_relaxed)) {
            break;
        }
        if (!resultEvent.itemResults.empty() && resultEvent.itemResults.back().outcome == ItemOutcome::Failed &&
            job.transferOptions.errorPolicy == ErrorPolicy::AbortOnFirstError) {
            break;
        }
    }

    PauseActiveClock(job);
    job.progress.phase = TransferPhase::Completed;
    EmitProgressSnapshot(job, true);

    resultEvent.bytesTransferred = job.progress.totalBytesCompleted;
    resultEvent.outcome = ComputeOverallJobOutcome(job, resultEvent.itemResults);
    const auto failedIt = std::ranges::find_if(resultEvent.itemResults, [](const ItemResult& r) {
        return r.outcome == ItemOutcome::Failed || r.outcome == ItemOutcome::Cancelled;
    });
    if (failedIt != resultEvent.itemResults.end()) {
        resultEvent.errorKind = failedIt->errorKind;
        resultEvent.error = failedIt->error;
        resultEvent.diagnostic = failedIt->diagnostic;
    }
}

void ExecuteSingleMetadataMutationJob(JobRecord& job, AsyncFileManagerResultEvent& resultEvent) {
    ItemResult itemResult;
    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        resultEvent.outcome = JobOutcome::Cancelled;
        resultEvent.errorKind = FileErrorKind::Cancelled;
        resultEvent.error = std::make_error_code(std::errc::operation_canceled);
        return;
    }

    if (job.operation == OperationKind::CreateDirectory || job.operation == OperationKind::CreateFile) {
        const fs::path parent = job.destinationPath.empty() ? fs::path{"."} : job.destinationPath;
        itemResult.source = parent / job.leafName;

        std::error_code parentEc;
        const Platform::FileIdentity parentId = Platform::InspectPath(parent, true, parentEc);
        if (parentEc || !parentId.isDirectory) {
            PopulateFailedItem(itemResult, parentEc ? Platform::ClassifyError(parentEc) : FileErrorKind::NotADirectory,
                               parentEc ? parentEc : std::make_error_code(std::errc::not_a_directory));
        } else {
            std::error_code volEc;
            const VolumeInfo volume = Platform::QueryVolumeInfo(parent, volEc);
            std::string nameDiag;
            if (!volEc && volume.capabilities.readOnly) {
                PopulateFailedItem(itemResult, FileErrorKind::ReadOnlyFilesystem,
                                   std::make_error_code(std::errc::read_only_file_system));
            } else if (!Platform::ValidateLeafNameForVolume(job.leafName, volume, &nameDiag)) {
                PopulateFailedItem(itemResult, FileErrorKind::InvalidNameForFilesystem,
                                   std::make_error_code(std::errc::invalid_argument), nameDiag);
            } else if (job.operation == OperationKind::CreateDirectory) {
                std::error_code mkdirEc;
                if (fs::create_directory(itemResult.source, mkdirEc)) {
                    if (volume.capabilities.removable || volume.capabilities.ejectable) {
                        (void)Platform::SyncDirectory(parent);
                    }
                    itemResult.outcome = ItemOutcome::Completed;
                } else {
                    const std::error_code err = mkdirEc ? mkdirEc : std::make_error_code(std::errc::file_exists);
                    PopulateFailedItem(itemResult, Platform::ClassifyError(err), err);
                }
            } else {
                const bool syncParent = volume.capabilities.removable || volume.capabilities.ejectable;
                const std::error_code createEc = Platform::CreateExclusiveEmptyFile(itemResult.source, syncParent);
                if (!createEc) {
                    itemResult.outcome = ItemOutcome::Completed;
                } else {
                    PopulateFailedItem(itemResult, Platform::ClassifyError(createEc), createEc);
                }
            }
        }
    } else if (job.operation == OperationKind::Rename) {
        const fs::path source = StripTrailingSeparators(job.destinationPath);
        const fs::path parent = source.parent_path().empty() ? fs::path{"."} : source.parent_path();
        itemResult.source = source;
        itemResult.destination = parent / job.leafName;

        if (!IsNonRootSourcePath(source)) {
            PopulateFailedItem(itemResult, FileErrorKind::InvalidArgument,
                               std::make_error_code(std::errc::invalid_argument), "Invalid source path for rename.");
        } else {
            std::error_code srcEc;
            const Platform::FileIdentity srcId = Platform::InspectPath(source, false, srcEc);
            if (srcEc) {
                PopulateFailedItem(itemResult, Platform::ClassifyError(srcEc), srcEc);
            } else {
                std::error_code volEc;
                const VolumeInfo volume = Platform::QueryVolumeInfo(parent, volEc);
                std::string nameDiag;
                if (!volEc && volume.capabilities.readOnly) {
                    PopulateFailedItem(itemResult, FileErrorKind::ReadOnlyFilesystem,
                                       std::make_error_code(std::errc::read_only_file_system));
                } else if (!Platform::ValidateLeafNameForVolume(job.leafName, volume, &nameDiag)) {
                    PopulateFailedItem(itemResult, FileErrorKind::InvalidNameForFilesystem,
                                       std::make_error_code(std::errc::invalid_argument), nameDiag);
                } else if (source.filename() == job.leafName) {
                    PopulateFailedItem(itemResult, FileErrorKind::AlreadyExists,
                                       std::make_error_code(std::errc::file_exists),
                                       "New filename is identical to current filename.");
                } else {
                    std::error_code dstEc;
                    const Platform::FileIdentity dstId = Platform::InspectPath(itemResult.destination, false, dstEc);
                    std::error_code renameEc;
                    if (!dstEc && dstId.SameEntry(srcId)) {
                        renameEc = Platform::CaseOnlyRename(source, itemResult.destination, srcId);
                    } else if (!dstEc) {
                        renameEc = std::make_error_code(std::errc::file_exists);
                    } else {
                        renameEc = Platform::AtomicRenameNoReplace(source, itemResult.destination);
                    }

                    if (!renameEc) {
                        if (volume.capabilities.removable || volume.capabilities.ejectable) {
                            (void)Platform::SyncDirectory(parent);
                        }
                        itemResult.outcome = ItemOutcome::Completed;
                    } else {
                        PopulateFailedItem(itemResult, Platform::ClassifyError(renameEc), renameEc);
                    }
                }
            }
        }
    }

    resultEvent.itemResults.push_back(itemResult);
    if (itemResult.Succeeded()) {
        resultEvent.outcome = JobOutcome::Completed;
    } else {
        resultEvent.outcome =
            (itemResult.outcome == ItemOutcome::Cancelled) ? JobOutcome::Cancelled : JobOutcome::Failed;
        resultEvent.errorKind = itemResult.errorKind;
        resultEvent.error = itemResult.error;
        resultEvent.diagnostic = itemResult.diagnostic;
    }
}

void ExecuteListDirectoryJob(JobRecord& job, AsyncFileManagerResultEvent& resultEvent) {
    resultEvent.listedDirectory = job.destinationPath;
    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        resultEvent.outcome = JobOutcome::Cancelled;
        resultEvent.errorKind = FileErrorKind::Cancelled;
        resultEvent.error = std::make_error_code(std::errc::operation_canceled);
        return;
    }

    std::error_code dirEc;
    const Platform::FileIdentity dirId = Platform::InspectPath(job.destinationPath, true, dirEc);
    if (dirEc || !dirId.isDirectory) {
        resultEvent.outcome = JobOutcome::Failed;
        resultEvent.errorKind = dirEc ? Platform::ClassifyError(dirEc) : FileErrorKind::NotADirectory;
        resultEvent.error = dirEc ? dirEc : std::make_error_code(std::errc::not_a_directory);
        resultEvent.diagnostic = resultEvent.error.message();
        return;
    }

    std::set<std::string> allowedExtensions;
    for (const auto& ext : job.listOptions.extensions) {
        std::string norm = ToLowerAscii(ext);
        if (!norm.empty() && norm.front() != '.') {
            norm.insert(norm.begin(), '.');
        }
        if (!norm.empty()) {
            allowedExtensions.insert(std::move(norm));
        }
    }

    std::vector<DirectoryItem> allItems;
    std::vector<DirectoryItem> streamingChunk;
    std::size_t batchIndex = 0;

    std::error_code iterEc;
    for (fs::directory_iterator it(job.destinationPath, fs::directory_options::skip_permission_denied, iterEc);
         !iterEc && it != fs::directory_iterator{}; it.increment(iterEc)) {
        if (job.cancelRequested.load(std::memory_order_relaxed)) {
            resultEvent.outcome = JobOutcome::Cancelled;
            resultEvent.errorKind = FileErrorKind::Cancelled;
            resultEvent.error = std::make_error_code(std::errc::operation_canceled);
            return;
        }

        const fs::path entryPath = it->path();
        std::error_code entryEc;
        const Platform::FileIdentity linkId = Platform::InspectPath(entryPath, false, entryEc);
        if (entryEc) {
            continue;
        }

        if (linkId.isSymlink && !job.listOptions.includeSymlinks) {
            continue;
        }
        if (linkId.isHidden && !job.listOptions.showHidden) {
            continue;
        }

        DirectoryItem item;
        item.path = entryPath;
        item.name = entryPath.filename().string();
        item.isSymlink = linkId.isSymlink;
        item.isHidden = linkId.isHidden;
        item.isReadOnly = linkId.isReadOnly;
        item.isSpecial = linkId.isSpecial;
        item.isDirectory = linkId.isDirectory;
        item.isRegularFile = linkId.isRegularFile;
        item.size = linkId.isRegularFile ? linkId.size : 0ULL;
        item.modifiedUnixTime = linkId.modifiedUnixSeconds;
        item.createdUnixTime = linkId.createdUnixSeconds;
        item.posixMode = linkId.posixMode;

        std::error_code timeEc;
        item.modifiedTime = fs::last_write_time(entryPath, timeEc);

        if (linkId.isSymlink) {
            std::error_code readLinkEc;
            item.symlinkTarget = fs::read_symlink(entryPath, readLinkEc);
            if (job.listOptions.resolveSymlinkTargets) {
                std::error_code targetEc;
                const Platform::FileIdentity targetId = Platform::InspectPath(entryPath, true, targetEc);
                if (targetEc) {
                    item.isBrokenSymlink = true;
                } else {
                    item.isDirectory = targetId.isDirectory;
                    item.isRegularFile = targetId.isRegularFile;
                    item.isSpecial = targetId.isSpecial;
                    item.size = targetId.isRegularFile ? targetId.size : 0ULL;
                    if (targetId.modifiedUnixSeconds) {
                        item.modifiedUnixTime = targetId.modifiedUnixSeconds;
                    }
                    if (targetId.createdUnixSeconds) {
                        item.createdUnixTime = targetId.createdUnixSeconds;
                    }
                    item.posixMode = targetId.posixMode;
                }
            }
        }

        if (!item.isDirectory && !allowedExtensions.empty()) {
            const std::string ext = ToLowerAscii(entryPath.extension().string());
            if (!allowedExtensions.contains(ext)) {
                continue;
            }
        }

        if (job.listOptions.batchChunkSize > 0) {
            streamingChunk.push_back(item);
            if (streamingChunk.size() >= job.listOptions.batchChunkSize) {
                auto* batchEvent = new AsyncFileManagerDirectoryEvent(wxEVT_ASYNC_FM_DIRECTORY_BATCH, wxID_ANY);
                batchEvent->jobId = job.jobId;
                batchEvent->directory = job.destinationPath;
                batchEvent->batchIndex = batchIndex++;
                batchEvent->items = std::move(streamingChunk);
                streamingChunk.clear();
                QueueEventSafely(job, batchEvent);
            }
        }
        allItems.push_back(std::move(item));
    }

    if (job.listOptions.batchChunkSize > 0 && !streamingChunk.empty()) {
        auto* batchEvent = new AsyncFileManagerDirectoryEvent(wxEVT_ASYNC_FM_DIRECTORY_BATCH, wxID_ANY);
        batchEvent->jobId = job.jobId;
        batchEvent->directory = job.destinationPath;
        batchEvent->batchIndex = batchIndex;
        batchEvent->items = std::move(streamingChunk);
        QueueEventSafely(job, batchEvent);
    }

    if (iterEc) {
        resultEvent.outcome = JobOutcome::Failed;
        resultEvent.errorKind = Platform::ClassifyError(iterEc);
        resultEvent.error = iterEc;
        resultEvent.diagnostic = iterEc.message();
        return;
    }

    resultEvent.directoryItems = Manager::SortDirectoryItems(allItems, job.listOptions);
    resultEvent.outcome = JobOutcome::Completed;
}

void ScanTreeNodeRecursive(JobRecord& job, const fs::path& nodePath, std::uintmax_t targetBlockSize,
                           std::set<DeviceFileKey>& seenHardLinks, std::set<DeviceFileKey>& activeDirAncestors,
                           TreeSizeSummary& summary) {
    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        return;
    }

    std::error_code ec;
    const Platform::FileIdentity id = Platform::InspectPath(nodePath, false, ec);
    if (ec) {
        if (ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted) {
            ++summary.permissionErrors;
        }
        return;
    }

    ++job.progress.itemsCompleted;
    job.progress.currentSource = nodePath;
    EmitProgressSnapshot(job, false);

    if (id.isSymlink) {
        ++summary.symlinkCount;
        return;
    }
    if (id.isSpecial) {
        ++summary.specialFileCount;
        return;
    }
    if (id.isRegularFile) {
        ++summary.fileCount;
        summary.apparentBytes += id.size;
        summary.maxSingleFileBytes = std::max<std::uintmax_t>(summary.maxSingleFileBytes, id.size);

        bool countPhysical = true;
        if (id.hardLinkCount > 1 && id.fileId != 0) {
            const DeviceFileKey key{id.volumeId, id.fileId};
            if (!seenHardLinks.insert(key).second) {
                countPhysical = false;
                ++summary.deduplicatedHardLinks;
            }
        }
        if (countPhysical) {
            summary.logicalBytes += id.size;
            summary.allocatedBytesOnTarget += RoundUpToBlock(id.size, targetBlockSize);
            job.progress.totalBytesCompleted = summary.logicalBytes;
        }
        return;
    }

    if (id.isDirectory) {
        ++summary.directoryCount;
        const DeviceFileKey dirKey{id.volumeId, id.fileId};
        if (id.fileId != 0 && !activeDirAncestors.insert(dirKey).second) {
            return;
        }

        std::error_code iterEc;
        for (fs::directory_iterator it(nodePath, iterEc); !iterEc && it != fs::directory_iterator{};
             it.increment(iterEc)) {
            if (job.cancelRequested.load(std::memory_order_relaxed)) {
                break;
            }
            ScanTreeNodeRecursive(job, it->path(), targetBlockSize, seenHardLinks, activeDirAncestors, summary);
        }
        if (iterEc && (iterEc == std::errc::permission_denied || iterEc == std::errc::operation_not_permitted)) {
            ++summary.permissionErrors;
        }

        if (id.fileId != 0) {
            activeDirAncestors.erase(dirKey);
        }
    }
}

void ExecuteScanTreeSizeJob(JobRecord& job, AsyncFileManagerResultEvent& resultEvent) {
    TreeSizeSummary summary;
    summary.roots = job.sources;

    std::uintmax_t blockSize = 4096ULL;
    if (job.targetVolumePath.has_value()) {
        std::error_code volEc;
        const VolumeInfo targetVol = Platform::QueryVolumeInfo(*job.targetVolumePath, volEc);
        if (!volEc && targetVol.blockSize > 0) {
            blockSize = targetVol.blockSize;
        }
    } else if (!job.sources.empty()) {
        std::error_code volEc;
        const VolumeInfo srcVol = Platform::QueryVolumeInfo(job.sources.front(), volEc);
        if (!volEc && srcVol.blockSize > 0) {
            blockSize = srcVol.blockSize;
        }
    }

    job.progress.phase = TransferPhase::ScanningPreflight;
    StartOrResumeActiveClock(job);

    std::set<DeviceFileKey> seenHardLinks;
    for (const fs::path& root : job.sources) {
        if (job.cancelRequested.load(std::memory_order_relaxed)) {
            break;
        }
        std::error_code rootEc;
        (void)Platform::InspectPath(root, false, rootEc);
        if (rootEc) {
            resultEvent.outcome = JobOutcome::Failed;
            resultEvent.errorKind = Platform::ClassifyError(rootEc);
            resultEvent.error = rootEc;
            resultEvent.diagnostic = rootEc.message();
            return;
        }
        std::set<DeviceFileKey> activeAncestors;
        ScanTreeNodeRecursive(job, root, blockSize, seenHardLinks, activeAncestors, summary);
    }

    PauseActiveClock(job);
    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        resultEvent.outcome = JobOutcome::Cancelled;
        resultEvent.errorKind = FileErrorKind::Cancelled;
        resultEvent.error = std::make_error_code(std::errc::operation_canceled);
        return;
    }

    resultEvent.bytesTransferred = summary.logicalBytes;
    resultEvent.treeSize = std::move(summary);
    resultEvent.outcome = JobOutcome::Completed;
}

void ExecuteListVolumesJob(JobRecord& job, AsyncFileManagerResultEvent& resultEvent) {
    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        resultEvent.outcome = JobOutcome::Cancelled;
        resultEvent.errorKind = FileErrorKind::Cancelled;
        resultEvent.error = std::make_error_code(std::errc::operation_canceled);
        return;
    }

    std::error_code ec;
    resultEvent.volumes = Platform::ListMountedVolumes(ec);
    if (ec && resultEvent.volumes.empty()) {
        resultEvent.outcome = JobOutcome::Failed;
        resultEvent.errorKind = Platform::ClassifyError(ec);
        resultEvent.error = ec;
        resultEvent.diagnostic = ec.message();
        return;
    }
    resultEvent.outcome = JobOutcome::Completed;
}

void ExecuteQueryVolumeJob(JobRecord& job, AsyncFileManagerResultEvent& resultEvent) {
    if (job.cancelRequested.load(std::memory_order_relaxed)) {
        resultEvent.outcome = JobOutcome::Cancelled;
        resultEvent.errorKind = FileErrorKind::Cancelled;
        resultEvent.error = std::make_error_code(std::errc::operation_canceled);
        return;
    }

    std::error_code ec;
    VolumeInfo info = Platform::QueryVolumeInfo(job.destinationPath, ec);
    if (ec) {
        resultEvent.outcome = JobOutcome::Failed;
        resultEvent.errorKind = Platform::ClassifyError(ec);
        resultEvent.error = ec;
        resultEvent.diagnostic = ec.message();
        return;
    }
    resultEvent.volumeInfo = std::move(info);
    resultEvent.outcome = JobOutcome::Completed;
}

void RunJobRecord(JobRecord& job) {
    EmitStartedEvent(job);

    auto resultEvent = std::make_unique<AsyncFileManagerResultEvent>(wxEVT_ASYNC_FM_COMPLETED, wxID_ANY);
    resultEvent->jobId = job.jobId;
    resultEvent->operation = job.operation;

    try {
        switch (job.operation) {
            case OperationKind::Copy:
            case OperationKind::Move:
                ExecuteCopyOrMoveJob(job, *resultEvent);
                break;
            case OperationKind::DeletePermanent:
            case OperationKind::Trash:
                ExecuteDeleteOrTrashJob(job, *resultEvent);
                break;
            case OperationKind::CreateDirectory:
            case OperationKind::CreateFile:
            case OperationKind::Rename:
                ExecuteSingleMetadataMutationJob(job, *resultEvent);
                break;
            case OperationKind::ListDirectory:
                ExecuteListDirectoryJob(job, *resultEvent);
                break;
            case OperationKind::ScanTreeSize:
                ExecuteScanTreeSizeJob(job, *resultEvent);
                break;
            case OperationKind::ListVolumes:
                ExecuteListVolumesJob(job, *resultEvent);
                break;
            case OperationKind::QueryVolume:
                ExecuteQueryVolumeJob(job, *resultEvent);
                break;
        }
    } catch (const std::exception& ex) {
        resultEvent->outcome = JobOutcome::Failed;
        resultEvent->errorKind = FileErrorKind::Unknown;
        resultEvent->error = std::make_error_code(std::errc::io_error);
        resultEvent->diagnostic = ex.what();
    } catch (...) {
        resultEvent->outcome = JobOutcome::Failed;
        resultEvent->errorKind = FileErrorKind::Unknown;
        resultEvent->error = std::make_error_code(std::errc::io_error);
        resultEvent->diagnostic = "Unexpected exception on async file-manager worker thread.";
    }

    QueueEventSafely(job, resultEvent.release());
}

}  // namespace

struct Manager::Impl {
    mutable std::mutex queueMutex;
    std::condition_variable transferCv;
    std::condition_variable queryCv;

    wxEvtHandler* defaultEventTarget = nullptr;
    JobId nextJobId = 0;
    bool shuttingDown = false;

    std::deque<std::shared_ptr<JobRecord>> transferQueue;
    std::deque<std::shared_ptr<JobRecord>> queryQueue;
    std::unordered_map<JobId, std::shared_ptr<JobRecord>> activeJobs;

    // Plain std::thread workers instead of std::jthread for Apple libc++ compatibility.
    std::thread transferWorker;
    std::vector<std::thread> queryWorkers;

    Impl(wxEvtHandler* defaultTarget, std::size_t queryWorkerCount) : defaultEventTarget(defaultTarget) {
        const std::size_t effectiveQueryThreads = std::clamp<std::size_t>(queryWorkerCount, 1U, 8U);
        transferWorker = std::thread([this]() { RunWorkerLoop(false); });
        queryWorkers.reserve(effectiveQueryThreads);
        for (std::size_t i = 0; i < effectiveQueryThreads; ++i) {
            queryWorkers.emplace_back([this]() { RunWorkerLoop(true); });
        }
    }

    ~Impl() {
        {
            const std::lock_guard<std::mutex> lock(queueMutex);
            shuttingDown = true;
            for (auto& [id, job] : activeJobs) {
                (void)id;
                CancelJobInternal(*job);
            }
        }
        transferCv.notify_all();
        queryCv.notify_all();

        if (transferWorker.joinable()) {
            transferWorker.join();
        }
        for (auto& worker : queryWorkers) {
            if (worker.joinable()) {
                worker.join();
            }
        }
    }

    static void CancelJobInternal(JobRecord& job) {
        job.cancelRequested.store(true, std::memory_order_relaxed);
        {
            const std::lock_guard<std::mutex> jobLock(job.mutex);
            job.paused = false;
            job.pauseFlag.store(false, std::memory_order_relaxed);
        }
        job.cv.notify_all();
    }

    JobId EnqueueJob(std::shared_ptr<JobRecord> job, wxEvtHandler* explicitTarget) {
        const std::lock_guard<std::mutex> lock(queueMutex);
        const JobId id = ++nextJobId;
        job->jobId = id;
        job->eventTarget = (explicitTarget != nullptr) ? explicitTarget : defaultEventTarget;
        job->progress.jobId = id;
        job->progress.operation = job->operation;
        job->progress.phase = TransferPhase::Queued;

        activeJobs.emplace(id, job);
        if (job->isQueryLane) {
            queryQueue.push_back(std::move(job));
            queryCv.notify_one();
        } else {
            transferQueue.push_back(std::move(job));
            transferCv.notify_one();
        }
        return id;
    }

    void RunWorkerLoop(bool queryLane) {
        std::deque<std::shared_ptr<JobRecord>>& laneQueue = queryLane ? queryQueue : transferQueue;
        std::condition_variable& laneCv = queryLane ? queryCv : transferCv;

        while (true) {
            std::shared_ptr<JobRecord> nextJob;
            {
                std::unique_lock<std::mutex> lock(queueMutex);
                laneCv.wait(lock, [this, &laneQueue]() { return shuttingDown || !laneQueue.empty(); });
                if (shuttingDown && laneQueue.empty()) {
                    return;
                }
                nextJob = std::move(laneQueue.front());
                laneQueue.pop_front();
            }

            if (nextJob) {
                if (!shuttingDown) {
                    RunJobRecord(*nextJob);
                }
                const std::lock_guard<std::mutex> lock(queueMutex);
                nextJob->active = false;
                activeJobs.erase(nextJob->jobId);
            }
        }
    }
};

Manager::Manager(wxEvtHandler* defaultEventTarget, std::size_t queryWorkerCount)
    : m_impl(std::make_unique<Impl>(defaultEventTarget, queryWorkerCount)) {}

Manager::~Manager() = default;

void Manager::SetDefaultEventTarget(wxEvtHandler* target) {
    const std::lock_guard<std::mutex> lock(m_impl->queueMutex);
    m_impl->defaultEventTarget = target;
}

void Manager::DetachEventTarget(const wxEvtHandler* target) {
    if (target == nullptr) {
        return;
    }
    const std::lock_guard<std::mutex> lock(m_impl->queueMutex);
    if (m_impl->defaultEventTarget == target) {
        m_impl->defaultEventTarget = nullptr;
    }
    for (auto& [id, job] : m_impl->activeJobs) {
        (void)id;
        const std::lock_guard<std::mutex> jobLock(job->mutex);
        if (job->eventTarget == target) {
            job->eventTarget = nullptr;
            if (job->pendingPromptId.has_value() && !job->pendingPromptDecision.has_value()) {
                job->pendingPromptDecision = PromptDecision{.action = PromptAction::Abort};
                job->cv.notify_all();
            }
        }
    }
}

JobId Manager::CopyAsync(const std::vector<fs::path>& sources, const fs::path& destinationDirectory,
                         const TransferOptions& options, wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::Copy;
    job->sources = sources;
    job->destinationPath = destinationDirectory;
    job->destinationIsExactItemPath = false;
    job->transferOptions = options;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::CopyItemAsync(const fs::path& source, const fs::path& destinationPath, const TransferOptions& options,
                             wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::Copy;
    job->sources = {source};
    job->destinationPath = destinationPath;
    job->destinationIsExactItemPath = true;
    job->transferOptions = options;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::MoveAsync(const std::vector<fs::path>& sources, const fs::path& destinationDirectory,
                         const TransferOptions& options, wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::Move;
    job->sources = sources;
    job->destinationPath = destinationDirectory;
    job->destinationIsExactItemPath = false;
    job->transferOptions = options;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::MoveItemAsync(const fs::path& source, const fs::path& destinationPath, const TransferOptions& options,
                             wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::Move;
    job->sources = {source};
    job->destinationPath = destinationPath;
    job->destinationIsExactItemPath = true;
    job->transferOptions = options;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::DeleteAsync(const std::vector<fs::path>& sources, const TransferOptions& options,
                           wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::DeletePermanent;
    job->sources = sources;
    job->transferOptions = options;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::TrashAsync(const std::vector<fs::path>& sources, const TransferOptions& options,
                          wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::Trash;
    job->sources = sources;
    job->transferOptions = options;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::CreateDirectoryAsync(const fs::path& parentDirectory, const fs::path& name, wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::CreateDirectory;
    job->destinationPath = parentDirectory;
    job->leafName = name;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::CreateEmptyFileAsync(const fs::path& parentDirectory, const fs::path& name, wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::CreateFile;
    job->destinationPath = parentDirectory;
    job->leafName = name;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::RenameAsync(const fs::path& source, const fs::path& newLeafName, wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::Rename;
    job->destinationPath = source;
    job->leafName = newLeafName;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::ListDirectoryAsync(const fs::path& directory, const DirectoryListOptions& options,
                                  wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::ListDirectory;
    job->isQueryLane = true;
    job->destinationPath = directory;
    job->listOptions = options;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::ScanTreeSizeAsync(const std::vector<fs::path>& roots, const std::optional<fs::path>& targetVolumePath,
                                 wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::ScanTreeSize;
    job->isQueryLane = true;
    job->sources = roots;
    job->targetVolumePath = targetVolumePath;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::ListVolumesAsync(wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::ListVolumes;
    job->isQueryLane = true;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

JobId Manager::QueryVolumeAsync(const fs::path& path, wxEvtHandler* eventTarget) {
    auto job = std::make_shared<JobRecord>();
    job->operation = OperationKind::QueryVolume;
    job->isQueryLane = true;
    job->destinationPath = path;
    return m_impl->EnqueueJob(std::move(job), eventTarget);
}

bool Manager::PauseJob(JobId jobId) {
    std::shared_ptr<JobRecord> job;
    {
        const std::lock_guard<std::mutex> lock(m_impl->queueMutex);
        const auto it = m_impl->activeJobs.find(jobId);
        if (it == m_impl->activeJobs.end() || it->second->isQueryLane) {
            return false;
        }
        job = it->second;
    }

    const std::lock_guard<std::mutex> jobLock(job->mutex);
    if (job->cancelRequested.load(std::memory_order_relaxed)) {
        return false;
    }
    job->paused = true;
    job->pauseFlag.store(true, std::memory_order_relaxed);
    return true;
}

bool Manager::ResumeJob(JobId jobId) {
    std::shared_ptr<JobRecord> job;
    {
        const std::lock_guard<std::mutex> lock(m_impl->queueMutex);
        const auto it = m_impl->activeJobs.find(jobId);
        if (it == m_impl->activeJobs.end()) {
            return false;
        }
        job = it->second;
    }

    {
        const std::lock_guard<std::mutex> jobLock(job->mutex);
        job->paused = false;
        job->pauseFlag.store(false, std::memory_order_relaxed);
    }
    job->cv.notify_all();
    return true;
}

bool Manager::CancelJob(JobId jobId) {
    std::shared_ptr<JobRecord> job;
    {
        const std::lock_guard<std::mutex> lock(m_impl->queueMutex);
        const auto it = m_impl->activeJobs.find(jobId);
        if (it == m_impl->activeJobs.end()) {
            return false;
        }
        job = it->second;
    }
    Impl::CancelJobInternal(*job);
    return true;
}

void Manager::CancelAll() {
    const std::lock_guard<std::mutex> lock(m_impl->queueMutex);
    for (auto& [id, job] : m_impl->activeJobs) {
        (void)id;
        Impl::CancelJobInternal(*job);
    }
}

bool Manager::ResolvePrompt(JobId jobId, PromptId promptId, const PromptDecision& decision) {
    std::shared_ptr<JobRecord> job;
    {
        const std::lock_guard<std::mutex> lock(m_impl->queueMutex);
        const auto it = m_impl->activeJobs.find(jobId);
        if (it == m_impl->activeJobs.end()) {
            return false;
        }
        job = it->second;
    }

    {
        const std::lock_guard<std::mutex> jobLock(job->mutex);
        if (!job->pendingPromptId.has_value() || *job->pendingPromptId != promptId) {
            return false;
        }
        job->pendingPromptDecision = decision;
    }
    job->cv.notify_all();
    return true;
}

bool Manager::IsJobActive(JobId jobId) const {
    const std::lock_guard<std::mutex> lock(m_impl->queueMutex);
    return m_impl->activeJobs.contains(jobId);
}

std::size_t Manager::ActiveJobCount() const {
    const std::lock_guard<std::mutex> lock(m_impl->queueMutex);
    return m_impl->activeJobs.size();
}

std::vector<DirectoryItem> Manager::SortDirectoryItems(const std::vector<DirectoryItem>& items,
                                                       const DirectoryListOptions& options) {
    std::vector<DirectoryItem> sorted = items;
    if (options.sortBy == DirectorySortField::None && !options.directoriesFirst) {
        return sorted;
    }

    auto compareCaseInsensitive = [](const std::string& a, const std::string& b) -> int {
        auto lower = [](char c) { return std::tolower(static_cast<unsigned char>(c)); };
        if (std::ranges::lexicographical_compare(a, b, {}, lower, lower)) {
            return -1;
        }
        if (std::ranges::lexicographical_compare(b, a, {}, lower, lower)) {
            return 1;
        }
        if (a < b) {
            return -1;
        }
        if (b < a) {
            return 1;
        }
        return 0;
    };

    std::ranges::sort(sorted, [&](const DirectoryItem& left, const DirectoryItem& right) {
        if (options.directoriesFirst && left.isDirectory != right.isDirectory) {
            return left.isDirectory > right.isDirectory;
        }

        int cmp = 0;
        switch (options.sortBy) {
            case DirectorySortField::Size:
                if (left.size != right.size) {
                    cmp = (left.size < right.size) ? -1 : 1;
                }
                break;
            case DirectorySortField::ModifiedTime: {
                if (left.modifiedUnixTime != right.modifiedUnixTime) {
                    const std::int64_t leftSec =
                        left.modifiedUnixTime.value_or(std::numeric_limits<std::int64_t>::min());
                    const std::int64_t rightSec =
                        right.modifiedUnixTime.value_or(std::numeric_limits<std::int64_t>::min());
                    cmp = (leftSec < rightSec) ? -1 : 1;
                } else if (left.modifiedTime != right.modifiedTime) {
                    cmp = (left.modifiedTime < right.modifiedTime) ? -1 : 1;
                }
                break;
            }
            case DirectorySortField::CreatedTime: {
                if (left.createdUnixTime != right.createdUnixTime) {
                    const std::int64_t leftSec =
                        left.createdUnixTime.value_or(std::numeric_limits<std::int64_t>::min());
                    const std::int64_t rightSec =
                        right.createdUnixTime.value_or(std::numeric_limits<std::int64_t>::min());
                    cmp = (leftSec < rightSec) ? -1 : 1;
                }
                break;
            }
            case DirectorySortField::Extension: {
                const std::string leftExt = left.isDirectory ? std::string{} : left.path.extension().string();
                const std::string rightExt = right.isDirectory ? std::string{} : right.path.extension().string();
                cmp = compareCaseInsensitive(leftExt, rightExt);
                break;
            }
            case DirectorySortField::Name:
            case DirectorySortField::None:
                break;
        }

        if (cmp == 0) {
            cmp = compareCaseInsensitive(left.name, right.name);
        }
        return options.sortAscending ? (cmp < 0) : (cmp > 0);
    });

    return sorted;
}

VolumeInfo Manager::QueryVolumeInfoSync(const fs::path& path, std::error_code& ec) {
    return Platform::QueryVolumeInfo(path, ec);
}

bool Manager::ValidateNameForVolume(const fs::path& leafName, const VolumeInfo& volume, std::string* diagnostic) {
    return Platform::ValidateLeafNameForVolume(leafName, volume, diagnostic);
}

fs::path Manager::SanitizeNameForVolume(const fs::path& leafName, const VolumeInfo& volume) {
    return Platform::SanitizeLeafNameForVolume(leafName, volume);
}

}  // namespace AsyncFileManager
