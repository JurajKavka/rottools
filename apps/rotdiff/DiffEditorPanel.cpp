#include "DiffEditorPanel.h"

#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/settings.h>
#include <wx/stc/stc.h>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace {

constexpr int kDiffAddedMarker = 0;
constexpr int kDiffDeletedMarker = 1;
constexpr int kDiffFillerMarker = 2;

constexpr int kDiffAddedInlineIndicator = 0;
constexpr int kDiffDeletedInlineIndicator = 1;

// Style offset above all lexer styles (0..255 byte range) so margin text never collides with syntax tokens.
constexpr int kDiffMarginStyleOffset = 240;
constexpr int kDiffMarginStyleNormal = 0;
constexpr int kDiffMarginStyleAdded = 1;
constexpr int kDiffMarginStyleDeleted = 2;
constexpr int kDiffMarginStyleFiller = 3;

double RelativeLuminance(const wxColour& colour) {
    return (0.2126 * colour.Red() + 0.7152 * colour.Green() + 0.0722 * colour.Blue()) / 255.0;
}

wxColour BlendColour(const wxColour& base, const wxColour& accent, double ratio) {
    const auto mix = [ratio](unsigned char b, unsigned char a) -> unsigned char {
        return static_cast<unsigned char>(std::clamp(static_cast<int>(std::lround(b + (a - b) * ratio)), 0, 255));
    };
    return wxColour(mix(base.Red(), accent.Red()), mix(base.Green(), accent.Green()), mix(base.Blue(), accent.Blue()));
}

wxString FormatDiffMarginText(const DiffEditorPanel::DiffLineDecoration& decoration, int numberWidth) {
    const wxChar sign = decoration.kind == DiffEditorPanel::DiffLineKind::Added
                            ? '+'
                            : (decoration.kind == DiffEditorPanel::DiffLineKind::Deleted ? '-' : ' ');
    const int numLen = static_cast<int>(decoration.lineNumberText.length());
    const int leftPad = std::max(0, numberWidth - numLen);
    wxString label(" ");
    if (leftPad > 0) {
        label.Append(' ', static_cast<std::size_t>(leftPad));
    }
    label.Append(decoration.lineNumberText);
    label.Append(' ');
    label.Append(sign);
    label.Append(' ');
    return label;
}

int MarginStyleForKind(DiffEditorPanel::DiffLineKind kind) {
    switch (kind) {
        case DiffEditorPanel::DiffLineKind::Added:
            return kDiffMarginStyleAdded;
        case DiffEditorPanel::DiffLineKind::Deleted:
            return kDiffMarginStyleDeleted;
        case DiffEditorPanel::DiffLineKind::Filler:
            return kDiffMarginStyleFiller;
        case DiffEditorPanel::DiffLineKind::None:
            return kDiffMarginStyleNormal;
    }
    return kDiffMarginStyleNormal;
}

}  // namespace

DiffEditorPanel::DiffEditorPanel(wxWindow* parent, Options options, Callbacks callbacks,
                                 OnScrollChangedCallback onScrollChanged)
    : ScintillaTextEditorPanel(parent, std::move(options), std::move(callbacks)),
      m_onScrollChanged(std::move(onScrollChanged)) {
    wxStyledTextCtrl* editor = GetTextEditor();
    editor->SetMarginType(0, wxSTC_MARGIN_TEXT);
    editor->MarginSetStyleOffset(kDiffMarginStyleOffset);
    editor->MarkerDefine(kDiffAddedMarker, wxSTC_MARK_BACKGROUND);
    editor->MarkerDefine(kDiffDeletedMarker, wxSTC_MARK_BACKGROUND);
    editor->MarkerDefine(kDiffFillerMarker, wxSTC_MARK_BACKGROUND);

    editor->Bind(wxEVT_STC_UPDATEUI, &DiffEditorPanel::HandleEditorUpdateUI, this);
    editor->Bind(wxEVT_STC_CLIPBOARD_COPY, &DiffEditorPanel::HandleEditorClipboardCopy, this);

    DiffEditorPanel::HandleApplyCustomStyles();
    UpdateLineNumberMarginWidth();
}

void DiffEditorPanel::LoadDiffText(const wxString& text, std::vector<DiffLineDecoration> decorations,
                                   const std::vector<DiffInlineSpan>& inlineSpans) {
    wxStyledTextCtrl* editor = GetTextEditor();
    ClearDiffVisuals();
    m_decorations = std::move(decorations);

    m_maxDiffDigits =
        std::accumulate(m_decorations.begin(), m_decorations.end(), 0, [](int best, const auto& decoration) {
            return std::max(best, static_cast<int>(decoration.lineNumberText.length()));
        });

    LoadTextInternal(text, LoadBehavior::ResetToTop);

    m_lastFirstVisibleLine = editor->GetFirstVisibleLine();
    m_lastXOffset = editor->GetXOffset();

    const int numberWidth = std::max(3, m_maxDiffDigits);
    const int lineCount = editor->GetLineCount();
    const int decoratedCount = std::min(lineCount, static_cast<int>(m_decorations.size()));

    for (int line = 0; line < decoratedCount; ++line) {
        const auto& decoration = m_decorations[static_cast<std::size_t>(line)];
        if (decoration.kind == DiffLineKind::Added) {
            editor->MarkerAdd(line, kDiffAddedMarker);
        } else if (decoration.kind == DiffLineKind::Deleted) {
            editor->MarkerAdd(line, kDiffDeletedMarker);
        } else if (decoration.kind == DiffLineKind::Filler) {
            editor->MarkerAdd(line, kDiffFillerMarker);
        }

        if (GetOptions().lineNumbers) {
            editor->MarginSetText(line, FormatDiffMarginText(decoration, numberWidth));
            editor->MarginSetStyle(line, MarginStyleForKind(decoration.kind));
        }
    }

    for (const auto& span : inlineSpans) {
        if (span.byteLength <= 0 || span.line < 0 || span.line >= lineCount) {
            continue;
        }
        const int lineStart = editor->PositionFromLine(span.line);
        const int lineEnd = editor->GetLineEndPosition(span.line);
        const int fillStart = std::min(lineEnd, lineStart + std::max(0, span.byteStart));
        const int fillLen = std::min(lineEnd - fillStart, span.byteLength);
        if (fillLen <= 0) {
            continue;
        }
        editor->SetIndicatorCurrent(span.kind == DiffInlineKind::Added ? kDiffAddedInlineIndicator
                                                                       : kDiffDeletedInlineIndicator);
        editor->IndicatorFillRange(fillStart, fillLen);
    }
}

void DiffEditorPanel::ClearDiffDecorations() {
    m_decorations.clear();
    m_maxDiffDigits = 0;
    ClearDiffVisuals();
    UpdateLineNumberMarginWidth();
}

void DiffEditorPanel::ClearDiffVisuals() {
    wxStyledTextCtrl* editor = GetTextEditor();
    editor->MarkerDeleteAll(kDiffAddedMarker);
    editor->MarkerDeleteAll(kDiffDeletedMarker);
    editor->MarkerDeleteAll(kDiffFillerMarker);
    editor->MarginTextClearAll();

    const int docLen = editor->GetTextLength();
    if (docLen > 0) {
        editor->SetIndicatorCurrent(kDiffAddedInlineIndicator);
        editor->IndicatorClearRange(0, docLen);
        editor->SetIndicatorCurrent(kDiffDeletedInlineIndicator);
        editor->IndicatorClearRange(0, docLen);
    }
}

void DiffEditorPanel::HandleBeforeLoadText() {
    m_decorations.clear();
    m_maxDiffDigits = 0;
    ClearDiffVisuals();
}

void DiffEditorPanel::HandleApplyCustomStyles() {
    wxStyledTextCtrl* editor = GetTextEditor();
    const wxColour windowBg = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
    const wxColour mutedFg = wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT);
    const wxFont editorFont = GetEditorFont();
    const bool dark = RelativeLuminance(windowBg) < 0.5;

    const wxColour addedAccent = dark ? wxColour(63, 185, 80) : wxColour(34, 150, 62);
    const wxColour deletedAccent = dark ? wxColour(248, 81, 73) : wxColour(215, 58, 73);
    const wxColour addedLineBg = BlendColour(windowBg, addedAccent, dark ? 0.22 : 0.13);
    const wxColour deletedLineBg = BlendColour(windowBg, deletedAccent, dark ? 0.22 : 0.13);
    const wxColour fillerLineBg = BlendColour(windowBg, mutedFg, dark ? 0.14 : 0.11);

    editor->MarkerSetBackground(kDiffAddedMarker, addedLineBg);
    editor->MarkerSetBackground(kDiffDeletedMarker, deletedLineBg);
    editor->MarkerSetBackground(kDiffFillerMarker, fillerLineBg);

    editor->IndicatorSetStyle(kDiffAddedInlineIndicator, wxSTC_INDIC_ROUNDBOX);
    editor->IndicatorSetForeground(kDiffAddedInlineIndicator, addedAccent);
    editor->IndicatorSetAlpha(kDiffAddedInlineIndicator, dark ? 95 : 70);
    editor->IndicatorSetOutlineAlpha(kDiffAddedInlineIndicator, dark ? 150 : 120);
    editor->IndicatorSetUnder(kDiffAddedInlineIndicator, true);

    editor->IndicatorSetStyle(kDiffDeletedInlineIndicator, wxSTC_INDIC_ROUNDBOX);
    editor->IndicatorSetForeground(kDiffDeletedInlineIndicator, deletedAccent);
    editor->IndicatorSetAlpha(kDiffDeletedInlineIndicator, dark ? 95 : 70);
    editor->IndicatorSetOutlineAlpha(kDiffDeletedInlineIndicator, dark ? 150 : 120);
    editor->IndicatorSetUnder(kDiffDeletedInlineIndicator, true);

    const auto setMarginStyle = [editor, &editorFont](int localStyle, const wxColour& fg, const wxColour& bg) {
        const int styleId = kDiffMarginStyleOffset + localStyle;
        editor->StyleSetFont(styleId, editorFont);
        editor->StyleSetForeground(styleId, fg);
        editor->StyleSetBackground(styleId, bg);
    };

    const wxColour normalMarginBg = BlendColour(windowBg, mutedFg, dark ? 0.06 : 0.04);
    const wxColour addedMarginBg = BlendColour(addedLineBg, addedAccent, 0.10);
    const wxColour deletedMarginBg = BlendColour(deletedLineBg, deletedAccent, 0.10);

    setMarginStyle(kDiffMarginStyleNormal, mutedFg, normalMarginBg);
    setMarginStyle(kDiffMarginStyleAdded, BlendColour(mutedFg, addedAccent, 0.65), addedMarginBg);
    setMarginStyle(kDiffMarginStyleDeleted, BlendColour(mutedFg, deletedAccent, 0.65), deletedMarginBg);
    setMarginStyle(kDiffMarginStyleFiller, mutedFg, fillerLineBg);
}

int DiffEditorPanel::GetLineNumberMarginDigits() const {
    if (!m_decorations.empty()) {
        // Reserve leading space, line digits, trailing " + " sign so formatted margin strings never clip.
        return std::max(3, m_maxDiffDigits) + 4;
    }
    return ScintillaTextEditorPanel::GetLineNumberMarginDigits() + 4;
}

void DiffEditorPanel::SetScrollChangedCallback(OnScrollChangedCallback onScrollChanged) {
    m_onScrollChanged = std::move(onScrollChanged);
}

int DiffEditorPanel::GetFirstVisibleLine() const {
    return GetTextEditor()->GetFirstVisibleLine();
}

void DiffEditorPanel::SetFirstVisibleLine(int line) {
    wxStyledTextCtrl* editor = GetTextEditor();
    editor->SetFirstVisibleLine(std::max(0, line));
    m_lastFirstVisibleLine = editor->GetFirstVisibleLine();
}

int DiffEditorPanel::GetXOffset() const {
    return GetTextEditor()->GetXOffset();
}

void DiffEditorPanel::SetXOffset(int offset) {
    wxStyledTextCtrl* editor = GetTextEditor();
    editor->SetXOffset(std::max(0, offset));
    m_lastXOffset = editor->GetXOffset();
}

int DiffEditorPanel::GetVisibleLineCount() const {
    return GetTextEditor()->LinesOnScreen();
}

void DiffEditorPanel::ScrollToLine(int line, bool centerInView) {
    wxStyledTextCtrl* editor = GetTextEditor();
    const int lineCount = editor->GetLineCount();
    if (lineCount <= 0) {
        return;
    }
    const int clampedLine = std::clamp(line, 0, lineCount - 1);
    editor->GotoLine(clampedLine);
    const int visibleLines = editor->LinesOnScreen();
    const int topLine = centerInView ? std::max(0, clampedLine - visibleLines / 3) : clampedLine;
    editor->SetFirstVisibleLine(topLine);
    m_lastFirstVisibleLine = editor->GetFirstVisibleLine();
    m_lastXOffset = editor->GetXOffset();
}

bool DiffEditorPanel::SelectionContainsFillerLines() const {
    if (m_decorations.empty()) {
        return false;
    }
    const wxStyledTextCtrl* editor = GetTextEditor();
    const int selStart = editor->GetSelectionStart();
    const int selEnd = editor->GetSelectionEnd();
    if (selStart >= selEnd) {
        return false;
    }
    const int startLine = editor->LineFromPosition(selStart);
    const int endLine = editor->LineFromPosition(selEnd);
    for (int line = startLine; line <= endLine; ++line) {
        if (line >= 0 && static_cast<std::size_t>(line) < m_decorations.size() &&
            m_decorations[static_cast<std::size_t>(line)].kind == DiffLineKind::Filler) {
            return true;
        }
    }
    return false;
}

wxString DiffEditorPanel::GetSelectedText() const {
    if (!SelectionContainsFillerLines()) {
        return ScintillaTextEditorPanel::GetSelectedText();
    }

    wxStyledTextCtrl* editor = GetTextEditor();
    const int selStart = editor->GetSelectionStart();
    const int selEnd = editor->GetSelectionEnd();
    const int startLine = editor->LineFromPosition(selStart);
    const int endLine = editor->LineFromPosition(selEnd);
    const int lineCount = editor->GetLineCount();
    const int totalLength = editor->GetTextLength();

    wxString filtered;
    for (int line = startLine; line <= endLine; ++line) {
        if (line >= 0 && static_cast<std::size_t>(line) < m_decorations.size() &&
            m_decorations[static_cast<std::size_t>(line)].kind == DiffLineKind::Filler) {
            continue;
        }
        const int lineStart = editor->PositionFromLine(line);
        const int lineEndWithEol = (line + 1 < lineCount) ? editor->PositionFromLine(line + 1) : totalLength;
        const int chunkStart = std::max(selStart, lineStart);
        const int chunkEnd = std::min(selEnd, lineEndWithEol);
        if (chunkStart < chunkEnd) {
            filtered.Append(editor->GetTextRange(chunkStart, chunkEnd));
        }
    }
    return filtered;
}

void DiffEditorPanel::Copy() {
    if (!CanCopy()) {
        FocusEditor();
        return;
    }
    if (!SelectionContainsFillerLines()) {
        ScintillaTextEditorPanel::Copy();
        return;
    }
    const wxString text = GetSelectedText();
    if (!text.IsEmpty()) {
        wxClipboardLocker clipboard;
        if (!!clipboard) {
            wxTheClipboard->SetData(new wxTextDataObject(text));
        }
    }
    FocusEditor();
}

void DiffEditorPanel::HandleEditorUpdateUI(wxStyledTextEvent& event) {
    event.Skip();
    if ((event.GetUpdated() & (wxSTC_UPDATE_V_SCROLL | wxSTC_UPDATE_H_SCROLL)) == 0) {
        return;
    }

    const wxStyledTextCtrl* editor = GetTextEditor();
    const int firstVisibleLine = editor->GetFirstVisibleLine();
    const int xOffset = editor->GetXOffset();
    if (firstVisibleLine == m_lastFirstVisibleLine && xOffset == m_lastXOffset) {
        return;
    }
    m_lastFirstVisibleLine = firstVisibleLine;
    m_lastXOffset = xOffset;
    if (m_onScrollChanged) {
        m_onScrollChanged(firstVisibleLine, xOffset);
    }
}

void DiffEditorPanel::HandleEditorClipboardCopy(wxStyledTextEvent& event) {
    if (SelectionContainsFillerLines()) {
        event.SetString(GetSelectedText());
    }
    event.Skip();
}
