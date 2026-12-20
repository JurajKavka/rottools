#include "PrintPreviewCss.h"

#include <format>
#include <string>

#include "PrintLayoutDialog.h"

namespace {

constexpr auto kPrintPreviewBaseCss = R"CSS(
@media print {
    :root {
        color-scheme: light;
        --rd-canvas: #fff;
        --rd-surface: #f5f5f5;
        --rd-surface-strong: #ebebeb;
        --rd-border: #d4d4d4;
        --rd-ink: #000;
        --rd-ink-muted: #4a4a4a;
        --rd-ink-faint: #737373;
        --rd-accent: #005a9e;
        --rd-accent-hover: #000;
        --rd-mark-bg: #fbeaa8;
        --rd-mark-ink: #000;
        --rd-check-mark: url("data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 16 16'><path fill='none' stroke='%23ffffff' stroke-width='2.4' stroke-linecap='round' stroke-linejoin='round' d='M3.5 8.4l3 3 6-6.8'/></svg>");
    }
    pre + button[data-rd-copy-code] {
        display: none !important;
    }
    pre {
        overflow-x: visible;
    }
    pre > code {
        white-space: pre-wrap;
        overflow-wrap: anywhere;
    }
    table {
        display: table;
        width: auto;
        max-width: 100%;
        overflow-x: visible;
    }
    p {
        orphans: 3;
        widows: 3;
    }
    h1 {
        margin-block-end: var(--rd-space-4);
    }
    h1, h2, h3, h4, h5 {
        break-after: avoid;
        page-break-after: avoid;
    }
    tr, img, figure {
        break-inside: avoid;
        page-break-inside: avoid;
    }
}
)CSS";

}  // namespace

namespace print_preview_css {

wxString Build(const PrintLayoutValues& layout) {
    const char* lineHeight = layout.fontSizePt <= 8
                                 ? "1.45"
                                 : (layout.fontSizePt == 9 ? "1.5" : (layout.fontSizePt == 10 ? "1.55" : "1.65"));
    const std::string dynamicLayoutCss = std::format(
        R"CSS(
@page {{
    margin: 20mm 24mm;
}}
@media print {{
    :root {{
        --rd-font-size: 1rem;
        --rd-line-height: {};
        --rd-size-h1: 1.75rem;
        --rd-leading-h1: 2.2rem;
        --rd-size-h2: 1.4rem;
        --rd-leading-h2: 1.85rem;
        --rd-size-h3: 1.2rem;
        --rd-leading-h3: 1.6rem;
        --rd-size-h4: 1.05rem;
        --rd-leading-h4: 1.45rem;
        --rd-size-h5: 1rem;
        --rd-leading-h5: 1.4rem;
        --rd-size-code: 0.875rem;
        --rd-leading-code: 1.4rem;
        --rd-heading-space-before: 1.5rem;
        --rd-subheading-space-before: 1.2rem;
        --rd-block-gap: 0.75rem;
        --rd-rule-gap: 1.5rem;
    }}
    html {{
        font-size: {}pt;
    }}
    body {{
        max-width: calc(162mm + 12mm);
        padding: 0 6mm;
        margin: 0 auto;
        background: #fff;
    }}
}}
)CSS",
        lineHeight, layout.fontSizePt);

    return wxString::FromUTF8(kPrintPreviewBaseCss) + wxString::FromUTF8(dynamicLayoutCss);
}

}  // namespace print_preview_css
