#include "TextPrintout.h"

#include <wx/colour.h>
#include <wx/dc.h>

#include <algorithm>
#include <iterator>
#include <utility>

namespace rottools::text_printout {

namespace {

[[nodiscard]] bool IsHighSurrogate(wxUniChar ch) {
    const wxUint32 value = ch.GetValue();
    return value >= 0xD800 && value <= 0xDBFF;
}

[[nodiscard]] std::size_t FindFitLength(const wxString& text, int maxWidth, wxDC& dc) {
    wxArrayInt partialWidths;
    std::size_t fit = 0;
    if (dc.GetPartialTextExtents(text, partialWidths) && partialWidths.size() == text.length()) {
        const auto it = std::upper_bound(partialWidths.begin(), partialWidths.end(), maxWidth);
        fit = static_cast<std::size_t>(it - partialWidths.begin());
    } else {
        std::size_t low = 1;
        std::size_t high = text.length();
        while (low <= high) {
            const std::size_t mid = low + (high - low) / 2;
            if (dc.GetTextExtent(text.Left(mid)).GetWidth() <= maxWidth) {
                fit = mid;
                low = mid + 1;
            } else {
                high = mid - 1;
            }
        }
    }

    if (fit == 0) {
        fit = 1;
    }
    if (fit < text.length() && IsHighSurrogate(text[fit - 1])) {
        if (fit > 1) {
            --fit;
        } else {
            ++fit;
        }
    }
    return fit;
}

[[nodiscard]] bool HasNonSpacePrefix(const wxString& text, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        if (text[i] != ' ') {
            return true;
        }
    }
    return false;
}

}  // namespace

wxString ExpandTabs(const wxString& line, std::size_t tabWidth) {
    if (tabWidth == 0 || line.Find('\t') == wxNOT_FOUND) {
        return line;
    }

    wxString expanded;
    expanded.reserve(line.length());
    std::size_t column = 0;
    for (const wxUniChar ch : line) {
        if (ch == '\t') {
            const std::size_t spaces = tabWidth - (column % tabWidth);
            expanded.Append(' ', spaces);
            column += spaces;
        } else {
            expanded.Append(ch);
            ++column;
        }
    }
    return expanded;
}

std::vector<wxString> SplitLines(const wxString& text) {
    std::vector<wxString> lines;
    if (text.IsEmpty()) {
        return lines;
    }

    wxString normalized = text;
    normalized.Replace("\r\n", "\n");
    normalized.Replace("\r", "\n");

    std::size_t start = 0;
    while (start < normalized.length()) {
        const std::size_t newlinePos = normalized.find('\n', start);
        if (newlinePos == wxString::npos) {
            lines.push_back(normalized.Mid(start));
            break;
        }
        lines.push_back(normalized.Mid(start, newlinePos - start));
        start = newlinePos + 1;
    }
    return lines;
}

std::vector<wxString> WrapLineToWidth(const wxString& line, int maxWidth, wxDC& dc) {
    std::vector<wxString> wrapped;
    if (line.IsEmpty() || maxWidth <= 0) {
        wrapped.push_back(line);
        return wrapped;
    }
    if (dc.GetTextExtent(line).GetWidth() <= maxWidth) {
        wrapped.push_back(line);
        return wrapped;
    }

    wxString remaining = line;
    while (!remaining.IsEmpty()) {
        if (dc.GetTextExtent(remaining).GetWidth() <= maxWidth) {
            wrapped.push_back(remaining);
            break;
        }

        const std::size_t fit = FindFitLength(remaining, maxWidth, dc);
        std::size_t emitLen = fit;
        std::size_t nextStart = fit;

        if (fit < remaining.length()) {
            if (remaining[fit] == ' ') {
                nextStart = fit + 1;
            } else {
                for (std::size_t i = fit; i > 0; --i) {
                    if (remaining[i - 1] == ' ') {
                        if (HasNonSpacePrefix(remaining, i - 1)) {
                            emitLen = i - 1;
                            nextStart = i;
                        }
                        break;
                    }
                }
            }
        }

        wrapped.push_back(remaining.Left(emitLen));
        remaining = remaining.Mid(nextStart);
    }

    return wrapped;
}

std::vector<wxString> BuildWrappedLines(const wxString& text, int maxWidth, wxDC& dc, std::size_t tabWidth) {
    std::vector<wxString> result;
    const std::vector<wxString> logicalLines = SplitLines(text);
    result.reserve(logicalLines.size());
    for (const wxString& logicalLine : logicalLines) {
        const wxString expanded = ExpandTabs(logicalLine, tabWidth);
        std::vector<wxString> wrapped = WrapLineToWidth(expanded, maxWidth, dc);
        result.insert(result.end(), std::make_move_iterator(wrapped.begin()), std::make_move_iterator(wrapped.end()));
    }
    return result;
}

}  // namespace rottools::text_printout

namespace {
[[nodiscard]] wxFont MakePrintFont(const wxFont& editorFont, int fontSizePt) {
    wxFont printFont = editorFont.IsOk() ? editorFont : wxFont(wxFontInfo(10).Family(wxFONTFAMILY_TELETYPE));
    if (fontSizePt > 0) {
        printFont.SetPointSize(fontSizePt);
    }
    return printFont;
}
}  // namespace

TextPrintout::TextPrintout(const wxString& title, const wxString& text, const wxFont& font,
                           const wxPageSetupDialogData& pageSetupData, const TextPrintLayout& layout)
    : wxPrintout(title),
      m_text(text),
      m_font(MakePrintFont(font, layout.fontSizePt)),
      m_pageSetupData(pageSetupData),
      m_layout(layout) {}

void TextPrintout::OnPreparePrinting() {
    wxDC* dc = GetDC();
    if (dc != nullptr) {
        EnsureLayout(*dc);
    }
}

void TextPrintout::GetPageInfo(int* minPage, int* maxPage, int* selPageFrom, int* selPageTo) {
    wxDC* dc = GetDC();
    if (dc != nullptr) {
        EnsureLayout(*dc);
    }

    if (minPage != nullptr) {
        *minPage = 1;
    }
    if (maxPage != nullptr) {
        *maxPage = m_pageCount;
    }
    if (selPageFrom != nullptr) {
        *selPageFrom = 1;
    }
    if (selPageTo != nullptr) {
        *selPageTo = m_pageCount;
    }
}

bool TextPrintout::HasPage(int page) {
    return page >= 1 && page <= m_pageCount;
}

bool TextPrintout::OnPrintPage(int page) {
    wxDC* dc = GetDC();
    if (dc == nullptr) {
        return false;
    }

    EnsureLayout(*dc);
    if (page < 1 || page > m_pageCount) {
        return false;
    }

    dc->SetFont(m_font);
    dc->SetTextForeground(*wxBLACK);
    dc->SetBackgroundMode(wxTRANSPARENT);

    const std::size_t startLine = static_cast<std::size_t>(page - 1) * static_cast<std::size_t>(m_linesPerPage);
    const std::size_t endLine = std::min(m_wrappedLines.size(), startLine + static_cast<std::size_t>(m_linesPerPage));

    int y = m_contentRect.GetTop();
    for (std::size_t lineIndex = startLine; lineIndex < endLine; ++lineIndex) {
        if (!m_wrappedLines[lineIndex].IsEmpty()) {
            dc->DrawText(m_wrappedLines[lineIndex], m_contentRect.GetLeft(), y);
        }
        y += m_lineHeight;
    }

    return true;
}

void TextPrintout::EnsureLayout(wxDC& dc) {
    MapScreenSizeToPage();

    LayoutMetrics metrics;
    metrics.dcSize = dc.GetSize();
    GetPageSizePixels(&metrics.pageSizePixels.x, &metrics.pageSizePixels.y);
    GetPageSizeMM(&metrics.pageSizeMM.x, &metrics.pageSizeMM.y);
    metrics.paperRectPixels = GetPaperRectPixels();
    GetPPIPrinter(&metrics.ppiPrinter.x, &metrics.ppiPrinter.y);
    GetPPIScreen(&metrics.ppiScreen.x, &metrics.ppiScreen.y);

    if (m_hasLayout && metrics == m_lastMetrics) {
        return;
    }

    const wxRect pageRect = GetLogicalPageRect();
    const wxRect marginRect = GetLogicalPageMarginsRect(m_pageSetupData);
    m_contentRect = pageRect.Intersect(marginRect);
    if (m_contentRect.IsEmpty()) {
        m_contentRect = pageRect;
    }

    dc.SetFont(m_font);
    const int charHeight = std::max(1, dc.GetTextExtent("Mg").GetHeight());
    const int spacingPercent = std::max(0, m_layout.lineSpacingPercent);
    const int lineSpacing = spacingPercent > 0 ? std::max(1, (charHeight * spacingPercent + 50) / 100) : 0;
    m_lineHeight = charHeight + lineSpacing;
    m_linesPerPage = std::max(1, m_contentRect.GetHeight() / m_lineHeight);

    m_wrappedLines =
        rottools::text_printout::BuildWrappedLines(m_text, m_contentRect.GetWidth(), dc, m_layout.tabWidth);
    const std::size_t linesPerPage = static_cast<std::size_t>(m_linesPerPage);
    const std::size_t pages = m_wrappedLines.empty() ? 1 : (m_wrappedLines.size() + linesPerPage - 1) / linesPerPage;
    m_pageCount = std::max(1, static_cast<int>(pages));
    m_lastMetrics = metrics;
    m_hasLayout = true;
}
