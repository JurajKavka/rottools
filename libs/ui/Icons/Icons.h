#pragma once

#include <wx/bmpbndl.h>

namespace rottools::ui::icons {

/** Supported square icon sizes in logical pixels. */
enum class Size { Px16 = 16 };

/** Default file icon with a platform-native file fallback. */
[[nodiscard]] wxBitmapBundle DefaultFile(Size size = Size::Px16);

/** Markdown file icon with a platform-native file fallback. */
[[nodiscard]] wxBitmapBundle MarkdownFile(Size size = Size::Px16);

/** Folder icon with a platform-native folder fallback. */
[[nodiscard]] wxBitmapBundle Folder(Size size = Size::Px16);

}  // namespace rottools::ui::icons
