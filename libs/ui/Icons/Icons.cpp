#include "Icons.h"

#include <wx/artprov.h>
#include <wx/bmpbndl.h>
#include <wx/gdicmn.h>

#include "IconsData.h"

namespace rottools::ui::icons {

namespace {

wxSize GetWxSize(Size size) {
    const int dimension = static_cast<int>(size);
    return {dimension, dimension};
}

wxBitmapBundle MakeBitmapBundle(const char* svg, Size size, const wxArtID& fallbackId,
                                const wxArtClient& fallbackClient) {
    const wxSize bitmapSize = GetWxSize(size);
#ifdef wxHAS_SVG
    if (svg != nullptr && svg[0] != '\0') {
        const wxBitmapBundle bundle = wxBitmapBundle::FromSVG(svg, bitmapSize);
        if (bundle.IsOk()) {
            return bundle;
        }
    }
#endif
    return wxArtProvider::GetBitmapBundle(fallbackId, fallbackClient, bitmapSize);
}

}  // namespace

wxBitmapBundle DefaultFile(Size size) {
    static const wxBitmapBundle bundle =
        MakeBitmapBundle(detail::kDefaultFileSvg, size, wxART_NORMAL_FILE, wxART_OTHER);
    return bundle;
}

wxBitmapBundle MarkdownFile(Size size) {
    static const wxBitmapBundle bundle =
        MakeBitmapBundle(detail::kMarkdownFileSvg, size, wxART_NORMAL_FILE, wxART_OTHER);
    return bundle;
}

wxBitmapBundle Folder(Size size) {
    static const wxBitmapBundle bundle = MakeBitmapBundle(detail::kFolderSvg, size, wxART_FOLDER, wxART_OTHER);
    return bundle;
}

}  // namespace rottools::ui::icons
