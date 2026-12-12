#pragma once

#include <wx/string.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

enum class CompareScope {
    AllChanges,  // HEAD <-> Working Tree
    Unstaged,    // Index <-> Working Tree
    Staged,      // HEAD <-> Index
};

enum class GitChangeKind {
    Modified,
    Added,
    Deleted,
    Renamed,
    Copied,
    Untracked,
    Unmerged,
};

struct GitChangedFile {
    char indexStatus = ' ';
    char worktreeStatus = ' ';
    GitChangeKind kind = GitChangeKind::Modified;
    std::string path;
    std::string oldPath;
    bool isStaged = false;
    bool hasUnstaged = false;
};

struct GitRepoInfo {
    bool isGitRepo = false;
    bool hasHead = false;
    std::filesystem::path repoRoot;
    wxString branchName;
    wxString errorMessage;
};

struct GitSideContent {
    bool exists = false;
    bool isBinary = false;
    bool isTooLarge = false;
    bool isValidUtf8 = true;
    std::size_t byteSize = 0;
    std::string utf8Text;
    wxString label;
};

struct GitFileComparison {
    GitChangedFile file;
    GitSideContent left;
    GitSideContent right;
    wxString errorMessage;
};

/** Inspects git repositories and loads file states for side-by-side comparison. */
namespace GitRepository {

inline constexpr std::size_t kMaxDiffFileBytes = 4U * 1024U * 1024U;

[[nodiscard]] GitRepoInfo InspectRepository(const std::filesystem::path& directory);
[[nodiscard]] std::vector<GitChangedFile> ListChangedFiles(const std::filesystem::path& repoRoot, CompareScope scope,
                                                           wxString* errorOut = nullptr);
[[nodiscard]] GitFileComparison LoadFileComparison(const GitRepoInfo& repo, const GitChangedFile& file,
                                                   CompareScope scope);
[[nodiscard]] wxString GetStatusBadge(const GitChangedFile& file);
[[nodiscard]] wxString GetScopeDescription(CompareScope scope);

}  // namespace GitRepository
