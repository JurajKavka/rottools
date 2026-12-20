#pragma once

#include <wx/cmndata.h>
#include <wx/font.h>
#include <wx/gdicmn.h>
#include <wx/print.h>
#include <wx/string.h>

#include <cstddef>
#include <vector>

class wxDC;

namespace rottools::text_printout {

constexpr std::size_t kDefaultTabWidth = 4;

/** Expands tab characters to spaces using column-aligned tab stops. */
[[nodiscard]] wxString ExpandTabs(const wxString& line, std::size_t tabWidth = kDefaultTabWidth);

/** Splits text on LF, CRLF, or CR without adding a trailing blank line after a final newline. */
[[nodiscard]] std::vector<wxString> SplitLines(const wxString& text);

/** Wraps a single logical line to fit within @p maxWidth on @p dc. */
[[nodiscard]] std::vector<wxString> WrapLineToWidth(const wxString& line, int maxWidth, wxDC& dc);

/** Normalizes newlines, expands tabs, and wraps every line for @p dc. */
[[nodiscard]] std::vector<wxString> BuildWrappedLines(const wxString& text, int maxWidth, wxDC& dc,
                                                      std::size_t tabWidth = kDefaultTabWidth);

}  // namespace rottools::text_printout

/**
 * @brief Page margins and typography parameters for plain-text printing.
 */
struct TextPrintLayout {
    int topMarginMm = 20;
    int bottomMarginMm = 20;
    int leftMarginMm = 24;
    int rightMarginMm = 24;
    /// Dedicated print point size; <= 0 keeps the editor font's screen point size.
    int fontSizePt = 10;
    /// Extra inter-line leading expressed as a percentage of character height.
    int lineSpacingPercent = 25;
    std::size_t tabWidth = rottools::text_printout::kDefaultTabWidth;

    bool operator==(const TextPrintLayout&) const = default;
};

/**
 * @brief Native wxPrintout for plain-text documents rendered with an editor font.
 */
class TextPrintout final : public wxPrintout {
   public:
    TextPrintout(const wxString& title, const wxString& text, const wxFont& font,
                 const wxPageSetupDialogData& pageSetupData, const TextPrintLayout& layout = {});

    void OnPreparePrinting() override;
    void GetPageInfo(int* minPage, int* maxPage, int* selPageFrom, int* selPageTo) override;
    bool HasPage(int page) override;
    bool OnPrintPage(int page) override;

    [[nodiscard]] const wxFont& GetPrintFont() const {
        return m_font;
    }
    [[nodiscard]] wxRect GetContentRect() const {
        return m_contentRect;
    }
    [[nodiscard]] int GetLinesPerPage() const {
        return m_linesPerPage;
    }

   private:
    struct LayoutMetrics {
        wxSize dcSize;
        wxSize pageSizePixels;
        wxSize pageSizeMM;
        wxRect paperRectPixels;
        wxSize ppiPrinter;
        wxSize ppiScreen;

        bool operator==(const LayoutMetrics&) const = default;
    };

    void EnsureLayout(wxDC& dc);

    wxString m_text;
    wxFont m_font;
    wxPageSetupDialogData m_pageSetupData;
    TextPrintLayout m_layout;
    std::vector<wxString> m_wrappedLines;
    wxRect m_contentRect;
    LayoutMetrics m_lastMetrics;
    int m_lineHeight = 1;
    int m_linesPerPage = 1;
    int m_pageCount = 1;
    bool m_hasLayout = false;
};
