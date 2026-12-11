#include "GitRepository.h"

#include <wx/intl.h>
#include <wx/utils.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <windows.h>

#include <thread>
#else
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

constexpr std::size_t kMaxProcessCaptureBytes = 16U * 1024U * 1024U;

struct ProcessResult {
    int exitCode = -1;
    std::string stdOut;
    std::string stdErr;
    bool launched = false;
};

#ifndef _WIN32
void ClosePipeFd(int& fd) {
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}

bool SetNonBlocking(int fd) {
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return false;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

ProcessResult RunGitProcess(const std::vector<std::string>& args) {
    ProcessResult result;
    int stdoutPipe[2] = {-1, -1};
    int stderrPipe[2] = {-1, -1};
    if (pipe(stdoutPipe) != 0) {
        return result;
    }
    if (pipe(stderrPipe) != 0) {
        ClosePipeFd(stdoutPipe[0]);
        ClosePipeFd(stdoutPipe[1]);
        return result;
    }

    const pid_t pid = fork();
    if (pid < 0) {
        ClosePipeFd(stdoutPipe[0]);
        ClosePipeFd(stdoutPipe[1]);
        ClosePipeFd(stderrPipe[0]);
        ClosePipeFd(stderrPipe[1]);
        return result;
    }

    if (pid == 0) {
        dup2(stdoutPipe[1], STDOUT_FILENO);
        dup2(stderrPipe[1], STDERR_FILENO);
        ClosePipeFd(stdoutPipe[0]);
        ClosePipeFd(stdoutPipe[1]);
        ClosePipeFd(stderrPipe[0]);
        ClosePipeFd(stderrPipe[1]);

        std::vector<char*> argv;
        argv.reserve(args.size() + 2);
        std::string gitExe = "git";
        argv.push_back(gitExe.data());
        std::ranges::transform(args, std::back_inserter(argv),
                               [](const std::string& arg) { return const_cast<char*>(arg.c_str()); });
        argv.push_back(nullptr);

        execvp("git", argv.data());
        _exit(127);
    }

    result.launched = true;
    ClosePipeFd(stdoutPipe[1]);
    ClosePipeFd(stderrPipe[1]);
    (void)SetNonBlocking(stdoutPipe[0]);
    (void)SetNonBlocking(stderrPipe[0]);

    std::array<char, 8192> chunk{};
    bool outOpen = true;
    bool errOpen = true;
    while (outOpen || errOpen) {
        std::array<pollfd, 2> fds{};
        nfds_t nfds = 0;
        if (outOpen) {
            fds[nfds++] = {.fd = stdoutPipe[0], .events = POLLIN, .revents = 0};
        }
        if (errOpen) {
            fds[nfds++] = {.fd = stderrPipe[0], .events = POLLIN, .revents = 0};
        }
        const int pollRet = poll(fds.data(), nfds, -1);
        if (pollRet < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        for (nfds_t i = 0; i < nfds; ++i) {
            const int fd = fds[i].fd;
            const bool isStdout = (fd == stdoutPipe[0]);
            std::string& target = isStdout ? result.stdOut : result.stdErr;
            while (true) {
                const ssize_t count = read(fd, chunk.data(), chunk.size());
                if (count > 0) {
                    const auto bytes = static_cast<std::size_t>(count);
                    if (target.size() < kMaxProcessCaptureBytes) {
                        const std::size_t room = kMaxProcessCaptureBytes - target.size();
                        target.append(chunk.data(), std::min(bytes, room));
                    }
                } else if (count == 0) {
                    if (isStdout) {
                        outOpen = false;
                        ClosePipeFd(stdoutPipe[0]);
                    } else {
                        errOpen = false;
                        ClosePipeFd(stderrPipe[0]);
                    }
                    break;
                } else {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        break;
                    }
                    if (errno == EINTR) {
                        continue;
                    }
                    if (isStdout) {
                        outOpen = false;
                        ClosePipeFd(stdoutPipe[0]);
                    } else {
                        errOpen = false;
                        ClosePipeFd(stderrPipe[0]);
                    }
                    break;
                }
            }
        }
    }

    ClosePipeFd(stdoutPipe[0]);
    ClosePipeFd(stderrPipe[0]);

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            result.exitCode = -1;
            return result;
        }
    }
    if (WIFEXITED(status)) {
        result.exitCode = WEXITSTATUS(status);
    } else {
        result.exitCode = -1;
    }
    return result;
}
#else
std::wstring Utf8ToWide(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), needed);
    return wide;
}

std::wstring QuoteWindowsArg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring quoted = L"\"";
    for (auto it = arg.begin();; ++it) {
        std::size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == arg.end()) {
            quoted.append(backslashes * 2, L'\\');
            break;
        } else if (*it == L'"') {
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted.push_back(L'"');
        } else {
            quoted.append(backslashes, L'\\');
            quoted.push_back(*it);
        }
    }
    quoted.push_back(L'"');
    return quoted;
}

void DrainWindowsHandle(HANDLE handle, std::string& output) {
    std::array<char, 8192> buffer{};
    DWORD bytesRead = 0;
    while (ReadFile(handle, buffer.data(), static_cast<DWORD>(buffer.size()), &bytesRead, nullptr) && bytesRead > 0) {
        if (output.size() < kMaxProcessCaptureBytes) {
            const std::size_t room = kMaxProcessCaptureBytes - output.size();
            output.append(buffer.data(), std::min(static_cast<std::size_t>(bytesRead), room));
        }
    }
}

ProcessResult RunGitProcess(const std::vector<std::string>& args) {
    ProcessResult result;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outRead = nullptr;
    HANDLE outWrite = nullptr;
    HANDLE errRead = nullptr;
    HANDLE errWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0)) {
        return result;
    }
    if (!CreatePipe(&errRead, &errWrite, &sa, 0)) {
        CloseHandle(outRead);
        CloseHandle(outWrite);
        return result;
    }
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);

    std::wstring cmdLine = L"git";
    for (const std::string& arg : args) {
        cmdLine += L' ';
        cmdLine += QuoteWindowsArg(Utf8ToWide(arg));
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = outWrite;
    si.hStdError = errWrite;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                        &pi)) {
        CloseHandle(outRead);
        CloseHandle(outWrite);
        CloseHandle(errRead);
        CloseHandle(errWrite);
        return result;
    }

    result.launched = true;
    CloseHandle(outWrite);
    CloseHandle(errWrite);

    std::thread errThread([errRead, &result]() { DrainWindowsHandle(errRead, result.stdErr); });
    DrainWindowsHandle(outRead, result.stdOut);
    errThread.join();

    CloseHandle(outRead);
    CloseHandle(errRead);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    result.exitCode = static_cast<int>(exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return result;
}
#endif

std::string PathToUtf8(const std::filesystem::path& path) {
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::filesystem::path Utf8ToPath(const std::string& utf8) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

std::string TrimTrailingNewlines(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.pop_back();
    }
    return text;
}

ProcessResult RunGitInRepo(const std::filesystem::path& repoDir, std::vector<std::string> gitArgs) {
    std::vector<std::string> args;
    args.reserve(gitArgs.size() + 4);
    args.emplace_back("-C");
    args.push_back(PathToUtf8(repoDir));
    args.emplace_back("-c");
    args.emplace_back("core.quotepath=false");
    args.insert(args.end(), std::make_move_iterator(gitArgs.begin()), std::make_move_iterator(gitArgs.end()));
    return RunGitProcess(args);
}

GitChangeKind ClassifyChange(char x, char y, CompareScope scope) {
    if (x == '?' && y == '?') {
        return GitChangeKind::Untracked;
    }
    if (x == 'U' || y == 'U' || (x == 'A' && y == 'A') || (x == 'D' && y == 'D')) {
        return GitChangeKind::Unmerged;
    }
    if (scope == CompareScope::Unstaged) {
        if (y == 'D') {
            return GitChangeKind::Deleted;
        }
        return GitChangeKind::Modified;
    }
    if (scope == CompareScope::Staged) {
        if (x == 'A') {
            return GitChangeKind::Added;
        }
        if (x == 'D') {
            return GitChangeKind::Deleted;
        }
        if (x == 'R') {
            return GitChangeKind::Renamed;
        }
        if (x == 'C') {
            return GitChangeKind::Copied;
        }
        return GitChangeKind::Modified;
    }

    // AllChanges (HEAD <-> Working Tree)
    if (x == 'R') {
        return GitChangeKind::Renamed;
    }
    if (x == 'C') {
        return GitChangeKind::Copied;
    }
    if (y == 'D' || (x == 'D' && y == ' ')) {
        return GitChangeKind::Deleted;
    }
    if (x == 'A') {
        return GitChangeKind::Added;
    }
    return GitChangeKind::Modified;
}

GitSideContent ValidateAndBuildSide(std::string bytes, wxString label) {
    GitSideContent side;
    side.exists = true;
    side.byteSize = bytes.size();
    side.label = std::move(label);

    if (bytes.size() > GitRepository::kMaxDiffFileBytes) {
        side.isTooLarge = true;
        return side;
    }

    if (bytes.starts_with("\xEF\xBB\xBF")) {
        bytes.erase(0, 3);
    }
    if (bytes.find('\0') != std::string::npos) {
        side.isBinary = true;
        return side;
    }

    const wxString decoded = wxString::FromUTF8(bytes.data(), bytes.size());
    const wxScopedCharBuffer roundTrip = decoded.utf8_str();
    if (roundTrip.length() != bytes.size() ||
        (!bytes.empty() && std::memcmp(roundTrip.data(), bytes.data(), bytes.size()) != 0)) {
        side.isValidUtf8 = false;
        side.isBinary = true;
        return side;
    }

    side.utf8Text = std::move(bytes);
    return side;
}

GitSideContent LoadGitObjectSide(const std::filesystem::path& repoRoot, const std::string& objectSpec,
                                 const wxString& label, const wxString& missingLabel) {
    const ProcessResult sizeProbe = RunGitInRepo(repoRoot, {"cat-file", "-s", objectSpec});
    if (sizeProbe.exitCode != 0) {
        GitSideContent missing;
        missing.exists = false;
        missing.label = missingLabel;
        return missing;
    }

    const std::string trimmedSize = TrimTrailingNewlines(sizeProbe.stdOut);
    try {
        const auto byteCount = static_cast<std::size_t>(std::stoull(trimmedSize));
        if (byteCount > GitRepository::kMaxDiffFileBytes) {
            GitSideContent large;
            large.exists = true;
            large.isTooLarge = true;
            large.byteSize = byteCount;
            large.label = label;
            return large;
        }
    } catch (...) {
        // Fall through to full read if size parsing fails unexpectedly.
    }

    const ProcessResult showResult = RunGitInRepo(repoRoot, {"show", objectSpec});
    if (showResult.exitCode != 0) {
        GitSideContent missing;
        missing.exists = false;
        missing.label = missingLabel;
        return missing;
    }

    return ValidateAndBuildSide(showResult.stdOut, label);
}

GitSideContent LoadWorkingTreeSide(const std::filesystem::path& repoRoot, const std::string& relativePath) {
    const std::filesystem::path fullPath = repoRoot / Utf8ToPath(relativePath);
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(fullPath, ec);
    if (ec || !std::filesystem::exists(status)) {
        GitSideContent missing;
        missing.exists = false;
        missing.label = _("Working Tree (deleted)");
        return missing;
    }
    if (std::filesystem::is_directory(status)) {
        GitSideContent dirSide;
        dirSide.exists = true;
        dirSide.isBinary = true;
        dirSide.label = _("Working Tree (directory / submodule)");
        return dirSide;
    }
    if (std::filesystem::is_symlink(status)) {
        const auto target = std::filesystem::read_symlink(fullPath, ec);
        return ValidateAndBuildSide(ec ? std::string{} : PathToUtf8(target), _("Working Tree (symlink)"));
    }

    const std::uintmax_t fileSize = std::filesystem::file_size(fullPath, ec);
    if (!ec && fileSize > GitRepository::kMaxDiffFileBytes) {
        GitSideContent large;
        large.exists = true;
        large.isTooLarge = true;
        large.byteSize = static_cast<std::size_t>(fileSize);
        large.label = _("Working Tree");
        return large;
    }

    std::ifstream input(fullPath, std::ios::binary);
    if (!input) {
        GitSideContent missing;
        missing.exists = false;
        missing.label = _("Working Tree (unreadable)");
        return missing;
    }

    std::ostringstream buffer;
    buffer << input.rdbuf();
    return ValidateAndBuildSide(buffer.str(), _("Working Tree"));
}

}  // namespace

namespace GitRepository {

GitRepoInfo InspectRepository(const std::filesystem::path& directory) {
    GitRepoInfo info;
    std::error_code ec;
    if (directory.empty() || !std::filesystem::exists(directory, ec)) {
        info.errorMessage = _("Directory does not exist.");
        return info;
    }

    const ProcessResult topLevel = RunGitInRepo(directory, {"rev-parse", "--show-toplevel"});
    if (!topLevel.launched) {
        info.errorMessage = _("Could not execute git. Ensure git is installed and available on PATH.");
        return info;
    }
    if (topLevel.exitCode != 0) {
        info.errorMessage = _("Current directory is not inside a Git repository.");
        return info;
    }

    const std::string rootUtf8 = TrimTrailingNewlines(topLevel.stdOut);
    if (rootUtf8.empty()) {
        info.errorMessage = _("Could not determine Git repository root.");
        return info;
    }

    info.isGitRepo = true;
    info.repoRoot = Utf8ToPath(rootUtf8);

    const ProcessResult headCheck = RunGitInRepo(info.repoRoot, {"rev-parse", "--verify", "-q", "HEAD"});
    info.hasHead = (headCheck.exitCode == 0);

    const ProcessResult branch = RunGitInRepo(info.repoRoot, {"symbolic-ref", "--short", "-q", "HEAD"});
    if (branch.exitCode == 0 && !TrimTrailingNewlines(branch.stdOut).empty()) {
        info.branchName = wxString::FromUTF8(TrimTrailingNewlines(branch.stdOut));
    } else if (info.hasHead) {
        const ProcessResult sha = RunGitInRepo(info.repoRoot, {"rev-parse", "--short", "HEAD"});
        info.branchName = _("detached @ ") + wxString::FromUTF8(TrimTrailingNewlines(sha.stdOut));
    } else {
        info.branchName = _("initial (no commits)");
    }

    return info;
}

std::vector<GitChangedFile> ListChangedFiles(const std::filesystem::path& repoRoot, CompareScope scope,
                                             wxString* errorOut) {
    std::vector<GitChangedFile> files;
    const ProcessResult statusResult = RunGitInRepo(repoRoot, {"status", "--porcelain=v1", "-z", "-uall"});
    if (!statusResult.launched || statusResult.exitCode != 0) {
        if (errorOut != nullptr) {
            *errorOut = wxString::FromUTF8(TrimTrailingNewlines(statusResult.stdErr));
        }
        return files;
    }

    const std::string& raw = statusResult.stdOut;
    std::size_t pos = 0;
    while (pos < raw.size()) {
        const std::size_t nulPos = raw.find('\0', pos);
        const std::size_t entryEnd = (nulPos == std::string::npos) ? raw.size() : nulPos;
        const std::string_view entry(raw.data() + pos, entryEnd - pos);
        pos = (nulPos == std::string::npos) ? raw.size() : nulPos + 1;

        if (entry.size() < 4 || entry[2] != ' ') {
            continue;
        }

        const char x = entry[0];
        const char y = entry[1];
        std::string path(entry.substr(3));
        std::string oldPath;

        if (x == 'R' || x == 'C' || y == 'R' || y == 'C') {
            if (pos < raw.size()) {
                const std::size_t oldNulPos = raw.find('\0', pos);
                const std::size_t oldEnd = (oldNulPos == std::string::npos) ? raw.size() : oldNulPos;
                oldPath.assign(raw.data() + pos, oldEnd - pos);
                pos = (oldNulPos == std::string::npos) ? raw.size() : oldNulPos + 1;
            }
        }

        const bool isUntracked = (x == '?' && y == '?');
        const bool isStaged = (!isUntracked && x != ' ');
        const bool hasUnstaged = (isUntracked || y != ' ');

        if (scope == CompareScope::Staged && !isStaged) {
            continue;
        }
        if (scope == CompareScope::Unstaged && !hasUnstaged) {
            continue;
        }

        GitChangedFile changed;
        changed.indexStatus = x;
        changed.worktreeStatus = y;
        changed.kind = ClassifyChange(x, y, scope);
        changed.path = std::move(path);
        changed.oldPath = std::move(oldPath);
        changed.isStaged = isStaged;
        changed.hasUnstaged = hasUnstaged;
        files.push_back(std::move(changed));
    }

    return files;
}

GitFileComparison LoadFileComparison(const GitRepoInfo& repo, const GitChangedFile& file, CompareScope scope) {
    GitFileComparison comparison;
    comparison.file = file;

    const std::string& leftRepoPath = file.oldPath.empty() ? file.path : file.oldPath;
    if (scope == CompareScope::AllChanges) {
        if (!repo.hasHead || file.kind == GitChangeKind::Untracked || file.kind == GitChangeKind::Added) {
            comparison.left.exists = false;
            comparison.left.label = _("HEAD (file not present)");
        } else {
            comparison.left =
                LoadGitObjectSide(repo.repoRoot, "HEAD:" + leftRepoPath, _("HEAD"), _("HEAD (file not present)"));
        }
        comparison.right = LoadWorkingTreeSide(repo.repoRoot, file.path);
    } else if (scope == CompareScope::Unstaged) {
        if (file.kind == GitChangeKind::Untracked) {
            comparison.left.exists = false;
            comparison.left.label = _("Index (untracked file)");
        } else {
            comparison.left =
                LoadGitObjectSide(repo.repoRoot, ":" + file.path, _("Index (Staged)"), _("Index (not present)"));
        }
        comparison.right = LoadWorkingTreeSide(repo.repoRoot, file.path);
    } else {
        if (!repo.hasHead || file.kind == GitChangeKind::Added) {
            comparison.left.exists = false;
            comparison.left.label = _("HEAD (file not present)");
        } else {
            comparison.left =
                LoadGitObjectSide(repo.repoRoot, "HEAD:" + leftRepoPath, _("HEAD"), _("HEAD (file not present)"));
        }
        if (file.kind == GitChangeKind::Deleted) {
            comparison.right.exists = false;
            comparison.right.label = _("Index (deleted)");
        } else {
            comparison.right =
                LoadGitObjectSide(repo.repoRoot, ":" + file.path, _("Index (Staged)"), _("Index (not present)"));
        }
    }

    return comparison;
}

wxString GetStatusBadge(const GitChangedFile& file) {
    switch (file.kind) {
        case GitChangeKind::Modified:
            return "M";
        case GitChangeKind::Added:
            return "A";
        case GitChangeKind::Deleted:
            return "D";
        case GitChangeKind::Renamed:
            return "R";
        case GitChangeKind::Copied:
            return "C";
        case GitChangeKind::Untracked:
            return "U";
        case GitChangeKind::Unmerged:
            return "!";
    }
    return "?";
}

wxString GetScopeDescription(CompareScope scope) {
    switch (scope) {
        case CompareScope::AllChanges:
            return _("All Changes (HEAD vs Working Tree)");
        case CompareScope::Unstaged:
            return _("Unstaged (Index vs Working Tree)");
        case CompareScope::Staged:
            return _("Staged (HEAD vs Index)");
    }
    return {};
}

}  // namespace GitRepository
