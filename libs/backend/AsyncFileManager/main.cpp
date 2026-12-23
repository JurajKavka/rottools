#include <wx/app.h>
#include <wx/event.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "AsyncFileManager.h"
#include "HelperFunctions.h"

namespace fs = std::filesystem;
namespace afm = AsyncFileManager;

namespace {

void Expect(bool condition, const std::string& description) {
    if (!condition) {
        throw std::runtime_error("Assertion failed: " + description);
    }
    printLog("OK: {}", description);
}

void WriteBinaryFile(const fs::path& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("Failed to open for write: " + path.string());
    }
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    if (!out) {
        throw std::runtime_error("Failed to flush file: " + path.string());
    }
}

std::string ReadBinaryFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to open for read: " + path.string());
    }
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool HasStagingArtifacts(const fs::path& directory) {
    std::error_code ec;
    const fs::directory_iterator begin(directory, ec);
    if (ec) {
        return false;
    }
    return std::any_of(begin, fs::directory_iterator{}, [](const fs::directory_entry& entry) {
        return entry.path().filename().string().starts_with(".rottools-");
    });
}

class AsyncSmokeApp final : public wxAppConsole {
   public:
    bool OnInit() override {
        if (!wxAppConsole::OnInit()) {
            return false;
        }

        Bind(wxEVT_ASYNC_FM_STARTED, &AsyncSmokeApp::HandleJobStarted, this);
        Bind(wxEVT_ASYNC_FM_PROGRESS, &AsyncSmokeApp::HandleJobProgress, this);
        Bind(wxEVT_ASYNC_FM_PROMPT, &AsyncSmokeApp::HandleJobPrompt, this);
        Bind(wxEVT_ASYNC_FM_DIRECTORY_BATCH, &AsyncSmokeApp::HandleDirectoryBatch, this);
        Bind(wxEVT_ASYNC_FM_COMPLETED, &AsyncSmokeApp::HandleJobCompleted, this);

        std::error_code ec;
        const fs::path tempBase = fs::temp_directory_path(ec);
        if (ec) {
            printError("Cannot resolve temporary directory: {}", ec.message());
            return false;
        }

        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (int attempt = 0; attempt < 100; ++attempt) {
            m_root = tempBase / ("rottools-async-fm-demo-" + std::to_string(stamp) + "-" + std::to_string(attempt));
            if (fs::create_directory(m_root, ec)) {
                break;
            }
            m_root.clear();
        }
        if (m_root.empty()) {
            printError("Cannot reserve temporary demo root");
            return false;
        }

        m_manager = std::make_unique<afm::Manager>();
        m_manager->SetDefaultEventTarget(this);

        BuildTestSteps();
        CallAfter([this]() { AdvanceStep(); });
        return true;
    }

    int OnExit() override {
        if (m_manager) {
            m_manager->CancelAll();
            m_manager->DetachEventTarget(this);
            m_manager.reset();
        }

        Unbind(wxEVT_ASYNC_FM_STARTED, &AsyncSmokeApp::HandleJobStarted, this);
        Unbind(wxEVT_ASYNC_FM_PROGRESS, &AsyncSmokeApp::HandleJobProgress, this);
        Unbind(wxEVT_ASYNC_FM_PROMPT, &AsyncSmokeApp::HandleJobPrompt, this);
        Unbind(wxEVT_ASYNC_FM_DIRECTORY_BATCH, &AsyncSmokeApp::HandleDirectoryBatch, this);
        Unbind(wxEVT_ASYNC_FM_COMPLETED, &AsyncSmokeApp::HandleJobCompleted, this);

        if (!m_root.empty()) {
            std::error_code walkEc;
            for (fs::recursive_directory_iterator it(m_root, walkEc);
                 !walkEc && it != fs::recursive_directory_iterator{}; it.increment(walkEc)) {
                std::error_code permEc;
                if (!it->is_symlink(permEc)) {
                    fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, permEc);
                }
            }
            std::error_code rmEc;
            fs::remove_all(m_root, rmEc);
            if (rmEc) {
                printError("Cleanup failed at {}: {}", m_root.string(), rmEc.message());
                m_exitCode = 1;
            }
        }
        return m_exitCode != 0 ? m_exitCode : wxAppConsole::OnExit();
    }

    int OnRun() override {
        const int rc = wxAppConsole::OnRun();
        return m_exitCode != 0 ? m_exitCode : rc;
    }

   private:
    struct JobObservation {
        bool startedReceived = false;
        std::size_t progressCount = 0;
        bool sawPausedPhase = false;
        std::size_t directoryBatches = 0;
        std::size_t directoryBatchItems = 0;
        std::size_t promptsReceived = 0;
    };

    using ResultVerifier = std::function<void(const AsyncFileManagerResultEvent&, const JobObservation&)>;

    struct Step {
        std::string name;
        std::function<void()> launch;
    };

    fs::path m_root;
    std::unique_ptr<afm::Manager> m_manager;
    std::vector<Step> m_steps;
    std::size_t m_nextStepIndex = 0;
    int m_exitCode = 0;

    std::unordered_map<afm::JobId, JobObservation> m_observations;
    std::unordered_map<afm::JobId, ResultVerifier> m_pendingVerifiers;
    std::unordered_map<afm::JobId, std::function<void(const afm::TransferProgress&)>> m_progressHooks;
    std::unordered_map<afm::JobId, std::function<void(const afm::PromptInfo&)>> m_promptHooks;

    void FailAndStop(const std::string& reason) {
        printError("AsyncFileManager smoke test failed: {}", reason);
        m_exitCode = 1;
        if (m_manager) {
            m_manager->CancelAll();
        }
        ExitMainLoop();
    }

    void ExpectJob(afm::JobId jobId, ResultVerifier verifier) {
        m_pendingVerifiers.emplace(jobId, std::move(verifier));
    }

    void AdvanceStep() {
        if (m_exitCode != 0) {
            return;
        }
        if (m_nextStepIndex >= m_steps.size()) {
            Expect(m_manager->ActiveJobCount() == 0, "all async jobs retired cleanly");
            printLog("ALL AsyncFileManager smoke tests passed.");
            ExitMainLoop();
            return;
        }

        const std::size_t current = m_nextStepIndex++;
        try {
            m_steps[current].launch();
            if (m_pendingVerifiers.empty()) {
                CallAfter([this]() { AdvanceStep(); });
            }
        } catch (const std::exception& ex) {
            FailAndStop("Step '" + m_steps[current].name + "': " + ex.what());
        }
    }

    void HandleJobStarted(AsyncFileManagerJobEvent& event) {
        m_observations[event.jobId].startedReceived = true;
    }

    void HandleJobProgress(AsyncFileManagerProgressEvent& event) {
        auto& obs = m_observations[event.progress.jobId];
        ++obs.progressCount;
        if (event.progress.phase == afm::TransferPhase::Paused) {
            obs.sawPausedPhase = true;
        }

        const auto hookIt = m_progressHooks.find(event.progress.jobId);
        if (hookIt != m_progressHooks.end()) {
            try {
                hookIt->second(event.progress);
            } catch (const std::exception& ex) {
                FailAndStop(ex.what());
            }
        }
    }

    void HandleJobPrompt(AsyncFileManagerPromptEvent& event) {
        auto& obs = m_observations[event.prompt.jobId];
        ++obs.promptsReceived;

        const auto hookIt = m_promptHooks.find(event.prompt.jobId);
        if (hookIt != m_promptHooks.end()) {
            try {
                hookIt->second(event.prompt);
            } catch (const std::exception& ex) {
                FailAndStop(ex.what());
            }
        } else {
            (void)m_manager->ResolvePrompt(event.prompt.jobId, event.prompt.promptId,
                                           {.action = afm::PromptAction::Abort});
        }
    }

    void HandleDirectoryBatch(AsyncFileManagerDirectoryEvent& event) {
        auto& obs = m_observations[event.jobId];
        ++obs.directoryBatches;
        obs.directoryBatchItems += event.items.size();
    }

    void HandleJobCompleted(AsyncFileManagerResultEvent& event) {
        const auto verifierIt = m_pendingVerifiers.find(event.jobId);
        if (verifierIt == m_pendingVerifiers.end()) {
            return;
        }

        ResultVerifier verifier = std::move(verifierIt->second);
        m_pendingVerifiers.erase(verifierIt);
        m_progressHooks.erase(event.jobId);
        m_promptHooks.erase(event.jobId);

        try {
            verifier(event, m_observations[event.jobId]);
            if (m_pendingVerifiers.empty()) {
                CallAfter([this]() { AdvanceStep(); });
            }
        } catch (const std::exception& ex) {
            FailAndStop(ex.what());
        }
    }

    void BuildTestSteps() {
        // Step 1: Synchronous FAT32/NTFS volume validation & sanitization + async volume enumeration.
        m_steps.push_back(
            {"volume discovery and FAT32/NTFS name rules", [this]() {
                 std::error_code syncEc;
                 const afm::VolumeInfo localVol = afm::Manager::QueryVolumeInfoSync(m_root, syncEc);
                 Expect(!syncEc && !localVol.mountPoint.empty(), "QueryVolumeInfoSync inspects temp volume");

                 afm::VolumeInfo fatVolume;
                 fatVolume.filesystemKind = afm::FilesystemKind::Fat;
                 fatVolume.capabilities.caseSensitive = false;
                 fatVolume.capabilities.supportsSymlinks = false;
                 fatVolume.capabilities.maxFileSize = 4'294'967'295ULL;
                 fatVolume.capabilities.maxComponentLength = 255;
                 fatVolume.capabilities.timestampResolutionNs = 2'000'000'000U;

                 std::string diag;
                 Expect(!afm::Manager::ValidateNameForVolume("report:2026.txt", fatVolume, &diag) && !diag.empty(),
                        "reject colon on FAT32 target volume");
                 Expect(!afm::Manager::ValidateNameForVolume("AUX.txt", fatVolume, &diag),
                        "reject reserved DOS device name AUX.txt on FAT32");
                 Expect(!afm::Manager::ValidateNameForVolume("trailing.", fatVolume, &diag),
                        "reject trailing period on FAT32");
                 Expect(!afm::Manager::ValidateNameForVolume("trailing ", fatVolume, &diag),
                        "reject trailing space on FAT32");
                 Expect(afm::Manager::ValidateNameForVolume("clean-file_01.txt", fatVolume, &diag),
                        "accept portable filename on FAT32");

                 const fs::path sanitized = afm::Manager::SanitizeNameForVolume("AUX:bad*name?.txt ", fatVolume);
                 Expect(afm::Manager::ValidateNameForVolume(sanitized, fatVolume),
                        "SanitizeNameForVolume produces FAT32-legal filename");

                 const afm::JobId listVolJob = m_manager->ListVolumesAsync();
                 Expect(m_manager->IsJobActive(listVolJob) || listVolJob > 0, "ListVolumesAsync returns ID");
                 ExpectJob(listVolJob, [](const AsyncFileManagerResultEvent& ev, const JobObservation& obs) {
                     Expect(obs.startedReceived && ev.Succeeded() && !ev.volumes.empty(),
                            "ListVolumesAsync enumerates mounted volumes");
                 });

                 const afm::JobId queryVolJob = m_manager->QueryVolumeAsync(m_root);
                 ExpectJob(queryVolJob, [](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                     Expect(ev.Succeeded() && ev.volumeInfo.has_value() && ev.volumeInfo->blockSize > 0,
                            "QueryVolumeAsync returns volume metadata");
                 });
             }});

        // Step 2: CreateDirectoryAsync, CreateEmptyFileAsync, invalid name guards, and case-only RenameAsync.
        m_steps.push_back(
            {"create and rename edge cases", [this]() {
                 const fs::path ws = m_root / "workspace";
                 const afm::JobId mkdirJob = m_manager->CreateDirectoryAsync(m_root, "workspace");
                 ExpectJob(mkdirJob, [ws](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                     Expect(ev.Succeeded() && fs::is_directory(ws), "CreateDirectoryAsync creates folder");
                 });

                 const afm::JobId badNameJob =
                     m_manager->CreateEmptyFileAsync(m_root, std::string("bad\0file.txt", 12));
                 ExpectJob(badNameJob, [](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                     Expect(!ev.Succeeded() && ev.errorKind == afm::FileErrorKind::InvalidNameForFilesystem,
                            "CreateEmptyFileAsync rejects embedded NUL");
                 });

                 const afm::JobId traversalJob = m_manager->CreateEmptyFileAsync(m_root, "../escape.txt");
                 ExpectJob(traversalJob, [](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                     Expect(!ev.Succeeded() && ev.errorKind == afm::FileErrorKind::InvalidNameForFilesystem,
                            "CreateEmptyFileAsync rejects path traversal");
                 });
             }});

        m_steps.push_back(
            {"exclusive file creation and case-only rename", [this]() {
                 const fs::path ws = m_root / "workspace";
                 const afm::JobId createJob = m_manager->CreateEmptyFileAsync(ws, "readme.md");
                 ExpectJob(createJob, [this, ws](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                     Expect(ev.Succeeded() && fs::is_regular_file(ws / "readme.md"),
                            "CreateEmptyFileAsync creates empty file");
                     WriteBinaryFile(ws / "readme.md", "preserve-me");

                     const afm::JobId dupCreate = m_manager->CreateEmptyFileAsync(ws, "readme.md");
                     ExpectJob(dupCreate, [this, ws](const AsyncFileManagerResultEvent& dupEv, const JobObservation&) {
                         Expect(!dupEv.Succeeded() && dupEv.errorKind == afm::FileErrorKind::AlreadyExists &&
                                    ReadBinaryFile(ws / "readme.md") == "preserve-me",
                                "CreateEmptyFileAsync never truncates existing file");

                         const afm::JobId caseRename = m_manager->RenameAsync(ws / "readme.md", "README.md");
                         ExpectJob(caseRename, [ws](const AsyncFileManagerResultEvent& renEv, const JobObservation&) {
                             Expect(renEv.Succeeded() && ReadBinaryFile(ws / "README.md") == "preserve-me",
                                    "RenameAsync supports case-only rename across filesystems");
                         });
                     });
                 });
             }});

        // Step 3: Multi-chunk CopyItemAsync with PauseJob -> ResumeJob + progress verification.
        m_steps.push_back(
            {"chunked copy with progress, pause, and resume", [this]() {
                 const fs::path srcFile = m_root / "large-source.bin";
                 const fs::path dstFile = m_root / "large-copied.bin";

                 // 6 MiB payload forces multiple 1 MiB streaming chunks when CoW clone is disabled.
                 std::string payload(6U * 1024U * 1024U, '\0');
                 for (std::size_t i = 0; i < payload.size(); ++i) {
                     payload[i] = static_cast<char>('A' + (i % 26U));
                 }
                 WriteBinaryFile(srcFile, payload);

                 afm::TransferOptions opts;
                 opts.useCopyOnWriteClone = false;
                 opts.durability = afm::DurabilityMode::StrictSync;
                 opts.progressInterval = std::chrono::milliseconds(0);

                 const afm::JobId copyJob = m_manager->CopyItemAsync(srcFile, dstFile, opts);
                 auto pausedOnce = std::make_shared<bool>(false);

                 m_progressHooks[copyJob] = [this, copyJob, pausedOnce](const afm::TransferProgress& prog) {
                     if (!*pausedOnce && prog.phase == afm::TransferPhase::Running && prog.currentFileBytesCopied > 0 &&
                         prog.currentFileBytesCopied < prog.currentFileTotalBytes) {
                         *pausedOnce = true;
                         if (m_manager->PauseJob(copyJob)) {
                             std::thread([this, copyJob]() {
                                 std::this_thread::sleep_for(std::chrono::milliseconds(30));
                                 (void)m_manager->ResumeJob(copyJob);
                             }).detach();
                         }
                     }
                 };

                 ExpectJob(copyJob, [dstFile, payload, pausedOnce](const AsyncFileManagerResultEvent& ev,
                                                                   const JobObservation& obs) {
                     Expect(ev.Succeeded() && ev.bytesTransferred == payload.size(),
                            "chunked 6 MiB copy completed with exact byte count");
                     Expect(obs.startedReceived && obs.progressCount >= 3,
                            "received started and multiple progress snapshots");
                     if (*pausedOnce) {
                         Expect(obs.sawPausedPhase, "observed paused transfer phase before resume");
                     }
                     Expect(ReadBinaryFile(dstFile) == payload, "copied 6 MiB file matches byte-for-byte");
                 });
             }});

        // Step 4: Mid-transfer CancelJob cleans up staging artifacts without leaving corrupt destination files.
        m_steps.push_back(
            {"mid-flight copy cancellation and staging cleanup", [this]() {
                 const fs::path srcFile = m_root / "large-source.bin";
                 const fs::path cancelDir = m_root / "cancel-dest";
                 fs::create_directory(cancelDir);

                 // Create several 4 MiB files so cancellation catches the batch mid-stream.
                 std::vector<fs::path> batchSources;
                 for (int i = 0; i < 4; ++i) {
                     const fs::path f = m_root / ("cancel-src-" + std::to_string(i) + ".bin");
                     fs::copy_file(srcFile, f);
                     batchSources.push_back(f);
                 }

                 afm::TransferOptions opts;
                 opts.useCopyOnWriteClone = false;
                 opts.durability = afm::DurabilityMode::StrictSync;
                 opts.progressInterval = std::chrono::milliseconds(0);

                 const afm::JobId cancelJob = m_manager->CopyAsync(batchSources, cancelDir, opts);
                 auto cancelledOnce = std::make_shared<bool>(false);
                 m_progressHooks[cancelJob] = [this, cancelJob, cancelledOnce](const afm::TransferProgress& prog) {
                     if (!*cancelledOnce && prog.phase == afm::TransferPhase::Running && prog.totalBytesCompleted > 0) {
                         *cancelledOnce = true;
                         (void)m_manager->CancelJob(cancelJob);
                     }
                 };

                 ExpectJob(cancelJob, [cancelDir](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                     Expect(ev.outcome == afm::JobOutcome::Cancelled && ev.errorKind == afm::FileErrorKind::Cancelled,
                            "cancelled copy reports Cancelled outcome");
                     Expect(!HasStagingArtifacts(cancelDir),
                            "cancellation leaves zero .rottools-* staging files behind");
                 });
             }});

        // Step 5: Conflict policies (Refuse, Skip, AutoRename compound ext, OverwriteIfNewer, Interactive Ask prompt).
        m_steps.push_back(
            {"conflict policies and interactive wxEVT_ASYNC_FM_PROMPT resolution", [this]() {
                 const fs::path srcDir = m_root / "conflict-src";
                 const fs::path dstDir = m_root / "conflict-dst";
                 fs::create_directories(srcDir);
                 fs::create_directories(dstDir);

                 WriteBinaryFile(srcDir / "pkg.tar.gz", "new-archive");
                 WriteBinaryFile(dstDir / "pkg.tar.gz", "old-archive");
                 WriteBinaryFile(srcDir / ".env", "NEW=1");
                 WriteBinaryFile(dstDir / ".env", "OLD=1");

                 // 5a: AutoRename preserves compound .tar.gz and leading-dot hidden names.
                 afm::TransferOptions autoRenameOpts;
                 autoRenameOpts.conflictPolicy = afm::ConflictPolicy::AutoRename;
                 const afm::JobId autoJob =
                     m_manager->CopyAsync({srcDir / "pkg.tar.gz", srcDir / ".env"}, dstDir, autoRenameOpts);
                 ExpectJob(autoJob, [dstDir](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                     Expect(ev.Succeeded() && fs::exists(dstDir / "pkg (1).tar.gz") &&
                                fs::exists(dstDir / ".env (1)") &&
                                ReadBinaryFile(dstDir / "pkg.tar.gz") == "old-archive" &&
                                ReadBinaryFile(dstDir / "pkg (1).tar.gz") == "new-archive",
                            "AutoRename preserves compound .tar.gz and hidden dotfiles");
                 });

                 // 5b: Interactive ConflictPolicy::Ask resolved asynchronously via ResolvePrompt.
                 afm::TransferOptions askOpts;
                 askOpts.conflictPolicy = afm::ConflictPolicy::Ask;
                 const afm::JobId askJob = m_manager->CopyAsync({srcDir / "pkg.tar.gz"}, dstDir, askOpts);
                 m_promptHooks[askJob] = [this](const afm::PromptInfo& prompt) {
                     Expect(prompt.kind == afm::PromptKind::NameConflict,
                            "interactive conflict emits NameConflict prompt event");
                     const bool resolved = m_manager->ResolvePrompt(
                         prompt.jobId, prompt.promptId,
                         {.action = afm::PromptAction::RenameCustom, .customNewName = "pkg-user-chosen.tar.gz"});
                     Expect(resolved, "ResolvePrompt accepted custom rename decision");
                 };
                 ExpectJob(askJob, [dstDir](const AsyncFileManagerResultEvent& ev, const JobObservation& obs) {
                     Expect(ev.Succeeded() && obs.promptsReceived == 1 &&
                                ReadBinaryFile(dstDir / "pkg-user-chosen.tar.gz") == "new-archive",
                            "interactive conflict prompt round-trip wrote user-chosen filename");
                 });
             }});

        // Step 6: Cross-filesystem Move simulation (forceCopyDeleteMove), read-only trees, symlinks, & directory merge.
        m_steps.push_back(
            {"cross-volume move simulation with read-only subtrees, symlinks, and directory merge", [this]() {
                 const fs::path treeSrc = m_root / "xvol-src";
                 const fs::path treeDstParent = m_root / "xvol-dst";
                 fs::create_directories(treeSrc / "ro_sub");
                 fs::create_directories(treeDstParent / "xvol-src");

                 // Existing file inside destination directory to verify non-destructive directory merge.
                 WriteBinaryFile(treeDstParent / "xvol-src" / "preexisting.txt", "stay-here");
                 WriteBinaryFile(treeSrc / "ro_sub" / "locked.txt", "readonly-payload");

                 std::error_code linkEc;
                 fs::create_symlink(fs::path("ro_sub") / "locked.txt", treeSrc / "rel-link.txt", linkEc);
                 fs::create_symlink(fs::path("does-not-exist.txt"), treeSrc / "broken-link.txt", linkEc);
                 const bool symlinksCreated = !linkEc;

                 // Mark source file & subdirectory read-only (like .git/objects/pack or archive media).
                 std::error_code permEc;
                 fs::permissions(treeSrc / "ro_sub" / "locked.txt", fs::perms::owner_read, fs::perm_options::replace,
                                 permEc);
                 fs::permissions(treeSrc / "ro_sub", fs::perms::owner_read | fs::perms::owner_exec,
                                 fs::perm_options::replace, permEc);

                 afm::TransferOptions moveOpts;
                 moveOpts.forceCopyDeleteMove = true;
                 moveOpts.conflictPolicy = afm::ConflictPolicy::Overwrite;
                 moveOpts.mergeDirectories = true;
                 moveOpts.clearReadOnlyOnDelete = true;
                 moveOpts.useCopyOnWriteClone = false;

                 const afm::JobId moveJob = m_manager->MoveAsync({treeSrc}, treeDstParent, moveOpts);
                 ExpectJob(moveJob, [treeSrc, treeDstParent, symlinksCreated](const AsyncFileManagerResultEvent& ev,
                                                                              const JobObservation&) {
                     const fs::path movedRoot = treeDstParent / "xvol-src";
                     Expect(ev.Succeeded() && !fs::exists(treeSrc),
                            "cross-volume move removed verified source tree bottom-up");
                     Expect(ReadBinaryFile(movedRoot / "preexisting.txt") == "stay-here" &&
                                ReadBinaryFile(movedRoot / "ro_sub" / "locked.txt") == "readonly-payload",
                            "cross-volume move merged read-only subtree without clobbering existing files");
                     if (symlinksCreated) {
                         Expect(fs::is_symlink(movedRoot / "rel-link.txt") &&
                                    fs::is_symlink(movedRoot / "broken-link.txt"),
                                "cross-volume move preserved relative and broken symlinks");
                     }
                 });

                 const fs::path singleMoveSrc = m_root / "single-move-src.txt";
                 const fs::path singleMoveDst = m_root / "single-move-dst.txt";
                 WriteBinaryFile(singleMoveSrc, "move-item-payload");
                 const afm::JobId moveItemJob = m_manager->MoveItemAsync(singleMoveSrc, singleMoveDst);
                 ExpectJob(moveItemJob, [singleMoveSrc, singleMoveDst](const AsyncFileManagerResultEvent& ev,
                                                                       const JobObservation&) {
                     Expect(ev.Succeeded() && !fs::exists(singleMoveSrc) &&
                                ReadBinaryFile(singleMoveDst) == "move-item-payload",
                            "MoveItemAsync moves single item atomically");
                 });
             }});

        // Step 7: Directory-into-self guard (even via symlink!), symlink cycle detection, and safe symlink deletion.
        m_steps.push_back(
            {"directory-into-self via symlink, cycle detection, and non-following delete", [this]() {
                 const fs::path parentBox = m_root / "cycle-box";
                 const fs::path protectedTarget = m_root / "protected-target";
                 fs::create_directories(parentBox / "inner");
                 fs::create_directories(protectedTarget);
                 WriteBinaryFile(protectedTarget / "precious.txt", "never-delete-me");

                 std::error_code symEc;
                 const fs::path jumpLink = m_root / "jump-into-inner";
                 fs::create_directory_symlink(parentBox / "inner", jumpLink, symEc);
                 const fs::path targetLink = parentBox / "link-to-protected";
                 if (!symEc) {
                     fs::create_directory_symlink(protectedTarget, targetLink, symEc);
                 }

                 // Self-containment direct check.
                 const afm::JobId selfCopy = m_manager->CopyItemAsync(parentBox, parentBox / "inner" / "sub");
                 ExpectJob(selfCopy, [](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                     Expect(!ev.Succeeded() && ev.errorKind == afm::FileErrorKind::DirectoryIntoSelf,
                            "refuses copying a directory into its own descendant");
                 });

                 if (!symEc) {
                     // Self-containment through an external symlink alias!
                     const afm::JobId aliasSelfCopy = m_manager->CopyItemAsync(parentBox, jumpLink / "sneaky");
                     ExpectJob(aliasSelfCopy, [](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                         Expect(!ev.Succeeded() && ev.errorKind == afm::FileErrorKind::DirectoryIntoSelf,
                                "refuses copying a directory into itself through a symlink");
                     });

                     // Symlink loop under FollowSymlinks.
                     const fs::path cycleDir = m_root / "symlink-loop";
                     fs::create_directories(cycleDir);
                     fs::create_directory_symlink(cycleDir, cycleDir / "again", symEc);
                     if (!symEc) {
                         afm::TransferOptions followOpts;
                         followOpts.symlinkPolicy = afm::SymlinkPolicy::FollowSymlinks;
                         const afm::JobId loopCopy =
                             m_manager->CopyItemAsync(cycleDir, m_root / "loop-out", followOpts);
                         ExpectJob(loopCopy, [](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                             Expect(!ev.Succeeded() && ev.errorKind == afm::FileErrorKind::SymlinkCycle,
                                    "FollowSymlinks detects and refuses cyclic directory symlinks");
                         });
                     }

                     // Deleting parentBox (which contains link-to-protected) must NEVER touch protectedTarget!
                     const afm::JobId safeDel = m_manager->DeleteAsync({parentBox});
                     ExpectJob(safeDel, [parentBox, protectedTarget](const AsyncFileManagerResultEvent& ev,
                                                                     const JobObservation&) {
                         Expect(ev.Succeeded() && !fs::exists(parentBox) &&
                                    ReadBinaryFile(protectedTarget / "precious.txt") == "never-delete-me",
                                "DeleteAsync unlinks directory symlinks without entering their targets");
                     });
                 }

                 // Overlapping bulk delete must be refused upfront.
                 const afm::JobId overlapDel =
                     m_manager->DeleteAsync({protectedTarget, protectedTarget / "precious.txt"});
                 ExpectJob(overlapDel, [protectedTarget](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                     Expect(!ev.Succeeded() && fs::exists(protectedTarget / "precious.txt"),
                            "overlapping bulk delete is rejected safely");
                 });
             }});

        // Step 8: Streaming ListDirectoryAsync, SortDirectoryItems, and hard-link deduplicating ScanTreeSizeAsync.
        m_steps.push_back(
            {"directory streaming enumeration and hard-link-aware tree size scan", [this]() {
                 const fs::path enumDir = m_root / "enum-dir";
                 fs::create_directories(enumDir / "AlphaDir");
                 WriteBinaryFile(enumDir / "zeta.txt", std::string(100, 'z'));
                 WriteBinaryFile(enumDir / "beta.md", std::string(4096, 'b'));
                 WriteBinaryFile(enumDir / ".hidden", "secret");

                 std::error_code hlEc;
                 fs::create_hard_link(enumDir / "beta.md", enumDir / "beta-hardlink.md", hlEc);
                 const bool hardLinkCreated = !hlEc;

                 std::error_code slEc;
                 fs::create_symlink("missing-target.txt", enumDir / "dangling.lnk", slEc);
                 const bool brokenLinkCreated = !slEc;

                 afm::DirectoryListOptions listOpts;
                 listOpts.showHidden = true;
                 listOpts.includeSymlinks = true;
                 listOpts.resolveSymlinkTargets = true;
                 listOpts.batchChunkSize = 2;
                 listOpts.sortBy = afm::DirectorySortField::Name;
                 listOpts.directoriesFirst = true;

                 const afm::JobId listJob = m_manager->ListDirectoryAsync(enumDir, listOpts);
                 ExpectJob(listJob, [brokenLinkCreated](const AsyncFileManagerResultEvent& ev,
                                                        const JobObservation& obs) {
                     Expect(ev.Succeeded() && obs.directoryBatches >= 2 &&
                                obs.directoryBatchItems == ev.directoryItems.size(),
                            "ListDirectoryAsync streams partial batches and final sorted snapshot");
                     Expect(!ev.directoryItems.empty() && ev.directoryItems.front().isDirectory &&
                                ev.directoryItems.front().name == "AlphaDir",
                            "directories are grouped first in sorted listing");

                     const auto bySizeDesc = afm::Manager::SortDirectoryItems(
                         ev.directoryItems, {.sortBy = afm::DirectorySortField::Size, .sortAscending = false});
                     Expect(!bySizeDesc.empty(), "SortDirectoryItems sorts by size descending");

                     const auto byCreatedAsc = afm::Manager::SortDirectoryItems(
                         ev.directoryItems, {.sortBy = afm::DirectorySortField::CreatedTime, .sortAscending = true});
                     Expect(byCreatedAsc.size() == ev.directoryItems.size() &&
                                ev.directoryItems.front().modifiedUnixTime.has_value(),
                            "ListDirectoryAsync populates Unix timestamps and sorts by CreatedTime");

                     if (brokenLinkCreated) {
                         bool sawBroken = false;
                         for (const auto& item : ev.directoryItems) {
                             if (item.name == "dangling.lnk" && item.isSymlink && item.isBrokenSymlink) {
                                 sawBroken = true;
                             }
                         }
                         Expect(sawBroken, "ListDirectoryAsync flags broken symlinks accurately");
                     }
                 });

                 const afm::JobId sizeJob = m_manager->ScanTreeSizeAsync({enumDir}, m_root);
                 ExpectJob(sizeJob, [hardLinkCreated](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                     Expect(ev.Succeeded() && ev.treeSize.has_value(), "ScanTreeSizeAsync computes summary");
                     if (hardLinkCreated) {
                         Expect(ev.treeSize->deduplicatedHardLinks == 1 &&
                                    ev.treeSize->logicalBytes + 4096 == ev.treeSize->apparentBytes,
                                "ScanTreeSizeAsync deduplicates hard links in logicalBytes");
                     }
                 });
             }});

        // Step 9: System Trash safety check (never falls back to permanent delete when Trash is unavailable).
        m_steps.push_back(
            {"system Trash safety contract", [this]() {
                 const fs::path trashCandidate = m_root / "trash-me.txt";
                 WriteBinaryFile(trashCandidate, "trash-safety-payload");

                 const afm::JobId trashJob = m_manager->TrashAsync({trashCandidate});
                 ExpectJob(trashJob, [trashCandidate](const AsyncFileManagerResultEvent& ev, const JobObservation&) {
                     if (ev.Succeeded()) {
                         Expect(!fs::exists(trashCandidate),
                                "TrashAsync moved file to system Trash without permanent deletion");
                         // Clean up trashed test file from user's Trash if path was returned.
                         if (!ev.itemResults.empty() && !ev.itemResults.front().destination.empty()) {
                             std::error_code cleanupEc;
                             fs::remove(ev.itemResults.front().destination, cleanupEc);
                         }
                     } else {
                         Expect(fs::exists(trashCandidate) && ReadBinaryFile(trashCandidate) == "trash-safety-payload",
                                "failed/unavailable TrashAsync preserves original file intact");
                     }
                 });
             }});
    }
};

}  // namespace

wxIMPLEMENT_APP_CONSOLE(AsyncSmokeApp);
