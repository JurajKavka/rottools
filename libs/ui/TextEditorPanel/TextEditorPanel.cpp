#include "TextEditorPanel.h"

#include <wx/cmndata.h>
#include <wx/intl.h>
#include <wx/print.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>
#ifdef __WXOSX__
#include <wx/ustring.h>
#endif

#include <algorithm>

#include "TextPrintout.h"

namespace {
long TextEditorStyle(bool wordWrapEnabled) {
    return wxTE_MULTILINE | (wordWrapEnabled ? 0 : wxTE_DONTWRAP);
}
#ifdef __WXOSX__
wxString CocoaTextRange(const wxString& contents, long start, long end) {
    if (start >= end) {
        return {};
    }
    const auto utf16 = wxUString(contents).utf16_str();
    return wxUString::FromUTF16(utf16.data() + start, static_cast<size_t>(end - start));
}
#endif
}  // namespace

TextEditorPanel::TextEditorPanel(wxWindow* parent) : TextEditorPanelWx(parent) {
    m_textEditor = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                  TextEditorStyle(m_wordWrapEnabled));
    m_textEditor->SetFont(wxFontInfo(12).Family(wxFONTFAMILY_TELETYPE));
    GetSizer()->Add(m_textEditor, 1, wxEXPAND | wxALL, 2);
    Layout();

    m_textEditor->EmptyUndoBuffer();
    m_textEditor->DiscardEdits();
}

TextEditorPanel::~TextEditorPanel() = default;

void TextEditorPanel::LoadText(const wxString& text, bool keepPosition) {
    long selectionStart = 0;
    long selectionEnd = 0;
    m_textEditor->GetSelection(&selectionStart, &selectionEnd);
    const int scrollPosition = m_textEditor->GetScrollPos(wxVERTICAL);
    wxString normalized = text;
    normalized.Replace("\r\n", "\n");
    normalized.Replace("\r", "\n");
    m_textEditor->ChangeValue(normalized);
    m_textEditor->EmptyUndoBuffer();
    m_textEditor->DiscardEdits();
    if (keepPosition) {
        const long length = m_textEditor->GetLastPosition();
        m_textEditor->SetSelection(std::min(selectionStart, length), std::min(selectionEnd, length));
        m_textEditor->ScrollLines(scrollPosition - m_textEditor->GetScrollPos(wxVERTICAL));
    } else {
        m_textEditor->SetInsertionPoint(0);
        m_textEditor->ShowPosition(0);
    }
    // Compare against the control's representation (notably native newlines).
    m_savedText = m_textEditor->GetValue();
}

wxString TextEditorPanel::GetText() const {
    return m_textEditor->GetValue();
}

bool TextEditorPanel::HasUnsavedChanges() const {
    return m_textEditor->GetValue() != m_savedText;
}

void TextEditorPanel::MarkSaved() {
    m_savedText = m_textEditor->GetValue();
    m_textEditor->DiscardEdits();
}

void TextEditorPanel::Undo() {
    if (m_textEditor->CanUndo()) {
        m_textEditor->Undo();
    }
}

void TextEditorPanel::Redo() {
    if (m_textEditor->CanRedo()) {
        m_textEditor->Redo();
    }
}

void TextEditorPanel::Copy() {
    if (CanCopy()) {
        m_textEditor->Copy();
    }
}

void TextEditorPanel::Cut() {
    if (CanCut()) {
        m_textEditor->Cut();
    }
}

void TextEditorPanel::Paste() {
    if (CanPaste()) {
        m_textEditor->Paste();
    }
}

void TextEditorPanel::SelectAll() {
    m_textEditor->SelectAll();
}

wxString TextEditorPanel::GetSelectedText() const {
#ifdef __WXOSX__
    long start = 0;
    long end = 0;
    m_textEditor->GetSelection(&start, &end);
    return CocoaTextRange(m_textEditor->GetValue(), start, end);
#else
    return m_textEditor->GetStringSelection();
#endif
}

std::optional<std::pair<long, long>> TextEditorPanel::FindMatch(const wxString& text, const TextSearchOptions& options,
                                                                long start) const {
    if (text.IsEmpty()) {
        return std::nullopt;
    }
#ifdef __WXOSX__
    // Cocoa search returns UTF-16 control positions, rather than wxString
    // character indices. Its end-of-document sentinel is -1.
    if (options.backwards && start == 0) {
        return std::nullopt;
    }
    wxTextSearch search(text);
    search.Start(options.backwards && start == m_textEditor->GetLastPosition() ? -1 : start)
        .MatchCase(options.matchCase)
        .MatchWholeWord(options.wholeWord)
        .SearchDirection(options.backwards ? wxTextSearch::Direction::Up : wxTextSearch::Direction::Down);
    const wxTextSearchResult result = m_textEditor->SearchText(search);
    if (result) {
        return std::pair{result.m_start, result.m_end};
    }
#else
    // wxGTK 3.2 has no SearchText API, and Windows only implements it for
    // RichEdit controls. Retain the existing native plain-text control.
    const wxString contents = m_textEditor->GetValue();
    const std::size_t offset = start > 0 ? m_textEditor->GetRange(0, start).length() : 0;
    if (const auto match = FindTextMatch(contents, text, options, offset)) {
#ifdef __WXMSW__
        // The plain Windows EDIT control counts UTF-16 units and CRLF pairs;
        // GetValue/GetRange normalize those pairs to LF in wxString.
        const auto nativePosition = [&contents](std::size_t index) {
            const wxString prefix = contents.Left(index);
            return static_cast<long>(prefix.ToStdWstring().length() + prefix.Freq('\n'));
        };
        return std::pair{nativePosition(match->first), nativePosition(match->second)};
#else
        return std::pair{static_cast<long>(match->first), static_cast<long>(match->second)};
#endif
    }
#endif
    return std::nullopt;
}

bool TextEditorPanel::FindText(const wxString& text, const TextSearchOptions& options) {
    long start = 0;
    long end = 0;
    m_textEditor->GetSelection(&start, &end);
    auto match = FindMatch(text, options, options.backwards ? start : end);
    if (!match && options.wrap) {
        match = FindMatch(text, options, options.backwards ? m_textEditor->GetLastPosition() : 0);
    }
    if (!match) {
        return false;
    }
    m_textEditor->SetSelection(match->first, match->second);
    m_textEditor->ShowPosition(match->first);
    return true;
}

bool TextEditorPanel::ReplaceText(const wxString& text, const wxString& replacement, const TextSearchOptions& options) {
    long start = 0;
    long end = 0;
    m_textEditor->GetSelection(&start, &end);
    TextSearchOptions forward = options;
    forward.backwards = false;
    const auto match = FindMatch(text, forward, start);
    if (!match || *match != std::pair{start, end}) {
        return FindText(text, options);
    }
    m_textEditor->Replace(start, end, replacement);
    // Replace() leaves the insertion point at the end of the replacement.
    // For backwards search, resume before it instead.
    if (options.backwards) {
        m_textEditor->SetInsertionPoint(start);
    }
    (void)FindText(text, options);
    return true;
}

int TextEditorPanel::ReplaceAllText(const wxString& text, const wxString& replacement,
                                    const TextSearchOptions& options) {
    TextSearchOptions forward = options;
    forward.backwards = false;
    wxString updated;
    long position = 0;
    int count = 0;
#ifdef __WXOSX__
    const wxString contents = m_textEditor->GetValue();
#endif
    while (const auto match = FindMatch(text, forward, position)) {
#ifdef __WXOSX__
        updated += CocoaTextRange(contents, position, match->first) + replacement;
#else
        updated += m_textEditor->GetRange(position, match->first) + replacement;
#endif
        position = match->second;
        ++count;
    }
    if (count > 0) {
#ifdef __WXOSX__
        updated += CocoaTextRange(contents, position, m_textEditor->GetLastPosition());
#else
        updated += m_textEditor->GetRange(position, m_textEditor->GetLastPosition());
#endif
        // One native replacement preserves Undo instead of loading new text
        // (which would reset the document's save point and undo history).
        m_textEditor->Replace(0, m_textEditor->GetLastPosition(), updated);
        m_textEditor->SetInsertionPoint(0);
    }
    return count;
}

bool TextEditorPanel::CanUndo() const {
    return m_textEditor->CanUndo();
}

bool TextEditorPanel::CanRedo() const {
    return m_textEditor->CanRedo();
}

bool TextEditorPanel::CanCopy() const {
    long selectionStart = 0;
    long selectionEnd = 0;
    m_textEditor->GetSelection(&selectionStart, &selectionEnd);
    return selectionStart != selectionEnd;
}

bool TextEditorPanel::CanCut() const {
    return CanCopy() && m_textEditor->IsEditable();
}

bool TextEditorPanel::CanPaste() const {
    return m_textEditor->CanPaste();
}

void TextEditorPanel::SetWordWrap(bool enabled) {
    if (m_wordWrapEnabled == enabled) {
        return;
    }

    RecreateTextEditor(enabled);
}

bool TextEditorPanel::IsWordWrapEnabled() const {
    return m_wordWrapEnabled;
}

void TextEditorPanel::SetEditorFont(const wxFont& font) {
    m_textEditor->SetFont(font);
}

wxFont TextEditorPanel::GetEditorFont() const {
    return m_textEditor->GetFont();
}

void TextEditorPanel::SetPrintLayout(const TextPrintLayout& layout) {
    m_printLayout = layout;
}

const TextPrintLayout& TextEditorPanel::GetPrintLayout() const {
    return m_printLayout;
}

TextEditorPanel::PrintResult TextEditorPanel::Print(wxWindow* dialogParent, const wxString& documentTitle) {
    return Print(dialogParent, documentTitle, m_printLayout);
}

TextEditorPanel::PrintResult TextEditorPanel::Print(wxWindow* dialogParent, const wxString& documentTitle,
                                                    const TextPrintLayout& layout) {
    if (!m_printData) {
        m_printData = std::make_unique<wxPrintData>();
    }

    wxPrintDialogData printDialogData(*m_printData);
    printDialogData.EnablePageNumbers(true);
    printDialogData.EnableSelection(false);
    printDialogData.EnablePrintToFile(true);
    printDialogData.SetMinPage(1);

    wxPageSetupDialogData pageSetupData(*m_printData);
    pageSetupData.SetMarginTopLeft(wxPoint(layout.leftMarginMm, layout.topMarginMm));
    pageSetupData.SetMarginBottomRight(wxPoint(layout.rightMarginMm, layout.bottomMarginMm));

    const wxString title = documentTitle.IsEmpty() ? wxString(_("Untitled")) : documentTitle;
    TextPrintout printout(title, GetText(), GetEditorFont(), pageSetupData, layout);
    wxPrinter printer(&printDialogData);
    wxWindow* parent = dialogParent != nullptr ? dialogParent : this;
    if (!printer.Print(parent, &printout, true)) {
        if (wxPrinter::GetLastError() == wxPRINTER_ERROR) {
            return PrintResult::Error;
        }
        return PrintResult::Cancelled;
    }

    *m_printData = printer.GetPrintDialogData().GetPrintData();
    return PrintResult::Printed;
}

void TextEditorPanel::FocusEditor() {
    m_textEditor->SetFocus();
}

void TextEditorPanel::RecreateTextEditor(bool wordWrapEnabled) {
    wxTextCtrl* previousEditor = m_textEditor;
    const wxString text = previousEditor->GetValue();
    const wxFont font = previousEditor->GetFont();
    const bool hadFocus = wxWindow::FindFocus() == previousEditor;

    long selectionStart = 0;
    long selectionEnd = 0;
    previousEditor->GetSelection(&selectionStart, &selectionEnd);
    const long insertionPoint = previousEditor->GetInsertionPoint();

    auto* replacementEditor = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                             TextEditorStyle(wordWrapEnabled));
    replacementEditor->SetFont(font);
    replacementEditor->ChangeValue(text);
    replacementEditor->EmptyUndoBuffer();
    if (text == m_savedText) {
        replacementEditor->DiscardEdits();
    } else {
        replacementEditor->MarkDirty();
    }

    if (selectionStart != selectionEnd) {
        replacementEditor->SetSelection(selectionStart, selectionEnd);
    } else {
        replacementEditor->SetInsertionPoint(insertionPoint);
    }

    GetSizer()->Replace(previousEditor, replacementEditor);
    m_textEditor = replacementEditor;
    m_wordWrapEnabled = wordWrapEnabled;
    previousEditor->Destroy();
    Layout();

    if (hadFocus) {
        replacementEditor->SetFocus();
    }
}
