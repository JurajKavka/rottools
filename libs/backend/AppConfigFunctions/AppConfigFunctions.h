#pragma once

#include <wx/filename.h>
#include <wx/font.h>

#include <cstddef>
#include <vector>

namespace rottools {

enum class BookmarkKind {
    Directory,
    Document,
};

enum class AppAppearance {
    System,
    Light,
    Dark,
};

struct Bookmark {
    BookmarkKind kind = BookmarkKind::Document;
    wxFileName path;
};

inline constexpr std::size_t MaximumBookmarkCount = 10;

/** Load the persisted editor font, or return fallback if none is valid. */
[[nodiscard]] wxFont LoadEditorFont(const wxFont& fallback);

/** Persist the editor font in the current application's settings store. */
void SaveEditorFont(const wxFont& font);

[[nodiscard]] bool LoadMacOsStyleFileBrowserKeys();
void SaveMacOsStyleFileBrowserKeys(bool macOsStyle);

/** Load the configured default file browser directory, or an invalid wxFileName if unset. */
[[nodiscard]] wxFileName LoadDefaultFileBrowserDirectory();

/** Persist the default file browser directory, or clear it when invalid/empty. */
void SaveDefaultFileBrowserDirectory(const wxFileName& directory);

/** Return the configured default file browser directory if it exists, otherwise the user's home directory. */
[[nodiscard]] wxFileName ResolveDefaultFileBrowserDirectory();

/** Load path bookmarks from the current application's settings store. */
[[nodiscard]] std::vector<Bookmark> LoadBookmarks();

/** Replace the path bookmarks in the current application's settings store. */
void SaveBookmarks(const std::vector<Bookmark>& bookmarks);

/** Load the configured application appearance mode, defaulting to System. */
[[nodiscard]] AppAppearance LoadAppAppearance();

/** Persist the application appearance mode in the current application's settings store. */
void SaveAppAppearance(AppAppearance appearance);

}  // namespace rottools
