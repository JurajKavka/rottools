#pragma once

#include <wx/string.h>

struct PrintLayoutValues;

namespace print_preview_css {

[[nodiscard]] wxString Build(const PrintLayoutValues& layout);

}  // namespace print_preview_css
