#include "MarkdownPreviewPanel.h"

#include <wx/intl.h>

namespace {
wxString EscapeHtmlText(const wxString& text) {
    wxString escaped;
    escaped.reserve(text.length());
    for (wxUniChar ch : text) {
        switch (ch.GetValue()) {
            case '&':
                escaped << "&amp;";
                break;
            case '<':
                escaped << "&lt;";
                break;
            case '>':
                escaped << "&gt;";
                break;
            case '"':
                escaped << "&quot;";
                break;
            case '\'':
                escaped << "&#39;";
                break;
            default:
                escaped << ch;
                break;
        }
    }
    return escaped;
}
}  // namespace

MarkdownPreviewPanel::MarkdownPreviewPanel(wxWindow* parent, OnMarkdownReadyCallback onMarkdownReadyCallback,
                                           OnMarkdownErrorCallback onMarkdownErrorCallback)
    : WebViewPanel(parent),
      m_markdownParser(this),
      m_onMarkdownReadyCallback(std::move(onMarkdownReadyCallback)),
      m_onMarkdownErrorCallback(std::move(onMarkdownErrorCallback)) {
    Bind(EVT_MARKDOWN_READY, &MarkdownPreviewPanel::HandleMarkdownReady, this);
    Bind(EVT_MARKDOWN_ERROR, &MarkdownPreviewPanel::HandleMarkdownError, this);
};

void MarkdownPreviewPanel::LoadFile(const wxFileName& fileName, MarkdownPreviewOptions options) {
    m_options = std::move(options);
    m_origin = MarkdownOrigin::Disk;
    m_parsePending = true;
    m_hasCurrentParse = false;
    m_parseRequestId = m_markdownParser.ParseFile(fileName);
}

void MarkdownPreviewPanel::LoadMarkdown(const wxString& markdown, const wxFileName& fileName,
                                        MarkdownPreviewOptions options) {
    m_options = std::move(options);
    m_origin = MarkdownOrigin::Memory;
    m_parsePending = true;
    m_hasCurrentParse = false;
    m_parseRequestId = m_markdownParser.ParseText(markdown, fileName);
}

void MarkdownPreviewPanel::Render(MarkdownPreviewOptions options) {
    if (m_parsePending) {
        // A theme can change while a new document is parsing. Keep that style
        // for the pending result, but retain the load request's scroll behavior
        // and do not repaint the previous document as though it were current.
        m_options.injectStyle = std::move(options.injectStyle);
        m_options.injectPrintStyle = std::move(options.injectPrintStyle);
        m_options.injectScript = std::move(options.injectScript);
        return;
    }

    m_options = std::move(options);
    if (!m_hasCurrentParse) {
        return;
    }
    Paint();
}

void MarkdownPreviewPanel::Print() {
    if (CanPrint()) {
        WebViewPanel::Print();
    }
}

void MarkdownPreviewPanel::PrintWithStyle(const wxString& css) {
    if (CanPrint()) {
        WebViewPanel::PrintWithStyle("rottools-print-style", css);
    }
}

bool MarkdownPreviewPanel::CanPrint() const {
    return m_hasCurrentParse && !m_parsePending && WebViewPanel::CanPrint();
}

wxString MarkdownPreviewPanel::GetHtmlPage(const wxString& parsedMarkdownToHtml,
                                           const MarkdownPreviewOptions& options) const {
    const wxString documentTitle = m_fileName.IsOk() ? m_fileName.GetFullName() : wxString(_("Untitled"));
    const wxString titleTag = wxString::FromUTF8(std::format("<title>{}</title>", EscapeHtmlText(documentTitle)));
    wxString styleTag = options.injectStyle.IsEmpty()
                            ? wxString()
                            : wxString::FromUTF8(std::format("<style>{}</style>", options.injectStyle));
    wxString printStyleTag = options.injectPrintStyle.IsEmpty()
                                 ? wxString()
                                 : wxString::FromUTF8(std::format("<style id=\"rottools-print-style\">{}</style>",
                                                                  options.injectPrintStyle));
    wxString scriptTag =
        options.injectScript.IsEmpty()
            ? wxString()
            : wxString::FromUTF8(std::format("<script id=\"rotdown-theme-script\">{}</script>", options.injectScript));

    wxString finalHtml =
        wxString::FromUTF8(std::format(R"(
<!DOCTYPE html>
  <html>
  <head>
    <meta charset="utf-8">
    {}
    {}
    {}
    {}
  </head>
  <body>
    {}
  </body>
</html>)",
                                       titleTag, styleTag, printStyleTag, scriptTag, parsedMarkdownToHtml));
    return finalHtml;
}

void MarkdownPreviewPanel::Paint() {
    m_htmlPage = this->GetHtmlPage(m_parsedHtml, m_options);
    this->LoadHtml(m_htmlPage, m_options.scrollBehavior);

    if (m_onMarkdownReadyCallback) {
        MarkdownPreviewData markdownPreviewData = {.html = m_htmlPage,
                                                   .markdown = m_markdown,
                                                   .fileName = m_fileName,
                                                   .scrollBehavior = m_options.scrollBehavior,
                                                   .origin = m_origin};
        m_onMarkdownReadyCallback(markdownPreviewData);
    }
}

void MarkdownPreviewPanel::HandleMarkdownReady(MarkdownToHtmlAsyncEvent& event) {
    if (event.requestId != m_parseRequestId) {
        return;
    }

    m_parsePending = false;
    m_hasCurrentParse = true;
    m_parsedHtml = event.html;
    m_markdown = event.markdown;
    m_fileName = event.filePath;
    Paint();
}

void MarkdownPreviewPanel::HandleMarkdownError(MarkdownToHtmlAsyncEvent& event) {
    if (event.requestId != m_parseRequestId) {
        return;
    }

    m_parsePending = false;
    m_hasCurrentParse = false;
    if (m_onMarkdownErrorCallback) {
        m_onMarkdownErrorCallback(event.error);
    }
}
