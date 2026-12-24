#pragma once

#include <wx/filename.h>
#include <wx/string.h>

#include <concepts>
#include <cstddef>
#include <filesystem>
#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

class wxFindDialogEvent;
class wxMenu;
class wxMenuItem;
class wxWindow;

/**
 * @brief What happens to the scroll position when a panel's content is replaced.
 *
 * Shared by the content panels (web view, file browser tree): a live reload of
 * the same content keeps the view still, a navigation starts at the top.
 */
enum class ScrollBehavior {
    /// Start at the top, as a fresh load does
    ResetToTop,
    /// Keep the current vertical scroll offset across the update
    KeepPosition,
};

/**
 * @brief Options shared by text-searchable content panels.
 *
 * Each panel translates these semantic options to its native control's search
 * flags, keeping wxWebView and Scintilla details out of their callers.
 */
struct TextSearchOptions {
    bool backwards = false;
    bool matchCase = false;
    bool wholeWord = false;
    bool wrap = true;
};

/**
 * @brief Extracts search options from a wxFindReplaceDialog event.
 */
[[nodiscard]] TextSearchOptions GetTextSearchOptions(const wxFindDialogEvent& event);

/**
 * @brief Finds the next occurrence of @p text in @p contents.
 *
 * Searches forward from @p start, or backward ending at or before @p start
 * when @c options.backwards is set (clamped to @c contents.length()).
 * Does not wrap around; callers handle wrapping.
 *
 * @return Half-open [start, end) character indices in @p contents, or std::nullopt
 */
[[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> FindTextMatch(const wxString& contents,
                                                                               const wxString& text,
                                                                               const TextSearchOptions& options = {},
                                                                               std::size_t start = 0);

namespace detail {
// Serializes writes so a whole line stays atomic even when worker threads log
// concurrently (std::osyncstream is not available in Apple's libc++ yet).
void WriteLogLine(std::ostream& stream, const std::string& line);
}  // namespace detail

void printCppVersion();
std::string trimToStdString(const wxString& str);

/** Returns true when @p text contains CR ('\\r') or LF ('\\n'). */
[[nodiscard]] bool ContainsLineBreak(std::string_view text) noexcept;

/**
 * Returns true when @p text contains CR ('\\r') or LF ('\\n').
 * Constrained to exact wxString so std::string and string literals resolve
 * unambiguously to the std::string_view overload.
 */
template <std::same_as<wxString> T>
[[nodiscard]] bool ContainsLineBreak(const T& text) {
    return text.Find('\n') != wxNOT_FOUND || text.Find('\r') != wxNOT_FOUND;
}

/** Returns true when wxWidgets is using the macOS port. */
[[nodiscard]] bool IsMacOsPlatform();

/**
 * @brief Returns the last named directory component of a directory path.
 *
 * Root paths have no named directory components, so their full path is
 * returned instead (for example, "/" or "C:\\").
 *
 * @param directory Directory path to inspect
 * @return Last named directory component, or the full path for a root
 */
[[nodiscard]] wxString GetLastDirectoryName(const wxFileName& directory);

/**
 * @brief Tests whether two valid filesystem paths identify the same location.
 *
 * Path comparison follows the platform-specific rules implemented by
 * wxFileName::SameAs().
 *
 * @param left First path to compare
 * @param right Second path to compare
 * @return true when both paths are valid and compare equal
 */
[[nodiscard]] bool IsSameFilePath(const wxFileName& left, const wxFileName& right);

/** Return true when a file's path is below the given directory, including its direct children. */
[[nodiscard]] bool IsFileWithinDirectory(const wxFileName& file, const wxFileName& directory);

/** Convert wxString path text to a native filesystem path without losing Unicode. */
[[nodiscard]] std::filesystem::path ToFilesystemPath(const wxString& value);

/** Returns true for .md and .markdown files, ignoring extension case. */
[[nodiscard]] bool IsMarkdownFile(const wxFileName& filePath);

/**
 * @brief Reads a whole file as UTF-8 text.
 *
 * @param filePath File to read
 * @param contents Receives the text; untouched when the read fails
 * @return false when the file could not be opened or read
 */
bool ReadFileUtf8(const wxFileName& filePath, wxString& contents);

enum class TextFileReadResult {
    Ok,
    TooLarge,
    NotUtf8Text,
    IoError,
};

/**
 * @brief Reads a bounded UTF-8 text file for a quick preview.
 *
 * Removes a UTF-8 BOM and rejects NUL bytes or invalid UTF-8. The output is
 * untouched on failure. The size limit applies to the original file bytes.
 */
[[nodiscard]] TextFileReadResult ReadTextFileUtf8(const wxFileName& filePath, wxString& contents,
                                                  std::size_t maximumBytes);

/**
 * @brief Writes text to a file as UTF-8, replacing anything already there.
 *
 * @param filePath File to write
 * @param contents Text to write
 * @return false when the file could not be opened or written
 */
bool WriteFileUtf8(const wxFileName& filePath, const wxString& contents);

/**
 * @brief Tests whether a window is a candidate window or one of its ancestors.
 *
 * Composite controls often contain the native widget that actually receives
 * focus. Use this when routing a command to the containing panel should work
 * for both the panel itself and any focused child control.
 *
 * @param window Possible ancestor window
 * @param candidate Window to test
 * @return true when both windows exist and candidate is window or its descendant
 */
[[nodiscard]] bool IsWindowOrDescendant(const wxWindow* window, wxWindow* candidate);

/**
 * @brief Tests whether keyboard focus is inside a window's subtree.
 *
 * Use this to route frame-level actions such as Copy to the composite panel
 * that owns the focused native child.
 *
 * @param window Window whose subtree should be checked
 * @return true when window or one of its descendants has focus
 */
[[nodiscard]] bool ContainsFocus(const wxWindow* window);

namespace rottools::ui {

/** Add a localized Close item with a wxWidgets menu icon when available. */
wxMenuItem* PrependCloseMenuItem(wxMenu& menu);

}  // namespace rottools::ui

// 1. Keep this for simple, single wxString prints: printLog(myWxString);
void printLog(const wxString& msg);
void printError(const wxString& msg);

// 2. Teach C++20 std::format how to handle wxString automatically!
template <>
struct std::formatter<wxString> : std::formatter<std::string> {
    auto format(const wxString& str, std::format_context& ctx) const {
        // std::format produces a narrow string. Keep that string explicitly
        // UTF-8 instead of using wxString::ToStdString(), whose default
        // conversion depends on the process locale and can return an empty
        // string for otherwise valid Unicode text.
        const std::string utf8 = str.utf8_string();
        return std::formatter<std::string>::format(utf8, ctx);
    }
};

// 3. The magic variadic template for implicit formatting.
template <typename... Args>
void printLog(std::format_string<Args...> fmt, Args&&... args) {
    detail::WriteLogLine(std::cout, std::format(fmt, std::forward<Args>(args)...));
}

template <typename... Args>
void printError(std::format_string<Args...> fmt, Args&&... args) {
    detail::WriteLogLine(std::cerr, std::format(fmt, std::forward<Args>(args)...));
}
