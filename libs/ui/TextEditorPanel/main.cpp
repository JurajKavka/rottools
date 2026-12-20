#include <wx/dcmemory.h>
#include <wx/wx.h>

#include <iostream>
#include <vector>

#include "TextEditorPanel.h"
#include "TextPrintout.h"

namespace {
bool Check(bool condition, const char* description) {
    if (!condition) {
        std::cerr << "FAIL: " << description << '\n';
    }
    return condition;
}

bool CheckEditing(TextEditorPanel& editor) {
    editor.LoadText("one\r\ntwo\r\none");
    bool passed = Check(!editor.HasUnsavedChanges(), "CRLF documents start clean");
    passed = Check(editor.FindText("two"), "find across a native newline") && passed;
    passed = Check(editor.ReplaceText("two", "three"), "replace the selected match") && passed;
    passed = Check(editor.GetText() == "one\nthree\none", "replace keeps surrounding lines") && passed;
    passed = Check(editor.HasUnsavedChanges() && editor.CanUndo(), "replacement is dirty and undoable") && passed;
    editor.Undo();
    passed =
        Check(editor.GetText() == "one\ntwo\none" && !editor.HasUnsavedChanges(), "undo returns to saved contents") &&
        passed;
    editor.Redo();
    passed = Check(editor.GetText() == "one\nthree\none", "redo restores replacement") && passed;

    editor.LoadText("cat scatter CAT");
    passed =
        Check(editor.ReplaceAllText("cat", "dog", {.wholeWord = true}) == 2, "case-insensitive whole words") && passed;
    passed = Check(editor.GetText() == "dog scatter dog", "whole-word replacement skips substrings") && passed;
    editor.Undo();
    passed = Check(editor.GetText() == "cat scatter CAT", "one undo restores Replace All") && passed;

    editor.LoadText(wxString::FromUTF8("Žltý 😀\nŽltý"));
    passed =
        Check(editor.FindText(wxString::FromUTF8("Žltý"), {.backwards = true}), "backwards search wraps to the end") &&
        passed;
    passed =
        Check(editor.ReplaceText(wxString::FromUTF8("Žltý"), "last"), "replace after a non-BMP character") && passed;
    passed =
        Check(editor.GetText() == wxString::FromUTF8("Žltý 😀\nlast"), "Unicode and native position mapping") && passed;

    editor.LoadText(wxString::FromUTF8("😀 x tail"));
    passed =
        Check(editor.FindText("x") && editor.GetSelectedText() == "x", "selected text after a non-BMP character") &&
        passed;
    passed = Check(editor.ReplaceAllText("x", "y") == 1 && editor.GetText() == wxString::FromUTF8("😀 y tail"),
                   "Replace All preserves text after a non-BMP character") &&
             passed;
    editor.Undo();
    passed = Check(editor.GetText() == wxString::FromUTF8("😀 x tail") && !editor.HasUnsavedChanges(),
                   "undo Unicode Replace All restores the saved document") &&
             passed;
    editor.LoadText(wxString::FromUTF8("😀 x 😀 x"));
    passed = Check(editor.ReplaceAllText("x", "y") == 2 && editor.GetText() == wxString::FromUTF8("😀 y 😀 y"),
                   "Replace All handles multiple non-BMP characters and a match at the end") &&
             passed;

    editor.LoadText("a a");
    passed = Check(editor.ReplaceAllText("a", "aa") == 2 && editor.GetText() == "aa aa",
                   "Replace All does not search its own replacements") &&
             passed;
    passed = Check(!editor.FindText("") && editor.ReplaceAllText("", "x") == 0, "empty search is a no-op") && passed;
    editor.LoadText("a a");
    passed = Check(editor.FindText("a", {.backwards = true, .wrap = false}) == false,
                   "backwards search at the start respects no-wrap") &&
             passed;
    passed = Check(editor.FindText("a", {.matchCase = true}), "case-sensitive match") && passed;
    editor.LoadText("a b", true);
    passed = Check(editor.GetSelectedText() == "a", "reload can retain the selection") && passed;
    editor.SelectAll();
    passed = Check(editor.GetSelectedText() == "a b", "Select All uses the native selection") && passed;
    editor.LoadText(wxString{});
    passed =
        Check(!editor.HasUnsavedChanges() && !editor.CanUndo(), "new contents reset dirty state and undo") && passed;
    return passed;
}

bool CheckPrinting() {
    bool passed = Check(rottools::text_printout::ExpandTabs("a\tb") == "a   b", "tab expands to next stop");
    passed = Check(rottools::text_printout::ExpandTabs("abcd\tx") == "abcd    x",
                   "tab on boundary expands to full tab width") &&
             passed;

    const auto splitEmpty = rottools::text_printout::SplitLines("");
    passed = Check(splitEmpty.empty(), "empty text produces no logical lines") && passed;

    const auto splitMixed = rottools::text_printout::SplitLines("one\r\ntwo\rthree\n");
    passed =
        Check(splitMixed.size() == 3 && splitMixed[0] == "one" && splitMixed[1] == "two" && splitMixed[2] == "three",
              "mixed newlines split without phantom trailing line") &&
        passed;

    const auto splitBlank = rottools::text_printout::SplitLines("a\n\nb");
    passed = Check(splitBlank.size() == 3 && splitBlank[1].IsEmpty(), "blank lines are preserved") && passed;

    wxBitmap bitmap(600, 800);
    wxMemoryDC dc(bitmap);
    const wxFont font(wxFontInfo(12).Family(wxFONTFAMILY_TELETYPE));
    dc.SetFont(font);

    const int fiveCharsWidth = dc.GetTextExtent("MMMMM").GetWidth();
    const auto wordWrapped = rottools::text_printout::WrapLineToWidth("one two three", fiveCharsWidth, dc);
    passed = Check(wordWrapped.size() >= 3 && wordWrapped[0] == "one", "word wrap breaks at spaces") && passed;

    const auto tokenWrapped = rottools::text_printout::WrapLineToWidth("    abcdefghijkl", fiveCharsWidth, dc);
    passed = Check(tokenWrapped.size() >= 2 && !tokenWrapped[0].Strip(wxString::leading).IsEmpty(),
                   "indented long token does not produce a blank leading line") &&
             passed;

    wxPageSetupDialogData pageSetupData;
    pageSetupData.SetMarginTopLeft(wxPoint(10, 10));
    pageSetupData.SetMarginBottomRight(wxPoint(10, 10));

    auto configurePrintout = [&dc](TextPrintout& printout) {
        printout.SetDC(&dc);
        printout.SetPageSizePixels(600, 800);
        printout.SetPageSizeMM(210, 297);
        printout.SetPaperRectPixels(wxRect(0, 0, 600, 800));
        printout.SetPPIScreen(72, 72);
        printout.SetPPIPrinter(72, 72);
    };

    TextPrintout emptyPrintout("Empty", "", font, pageSetupData);
    configurePrintout(emptyPrintout);
    emptyPrintout.OnPreparePrinting();
    int minPage = 0;
    int maxPage = 0;
    int fromPage = 0;
    int toPage = 0;
    emptyPrintout.GetPageInfo(&minPage, &maxPage, &fromPage, &toPage);
    passed = Check(minPage == 1 && maxPage == 1 && emptyPrintout.HasPage(1) && !emptyPrintout.HasPage(2) &&
                       emptyPrintout.OnPrintPage(1),
                   "empty document produces one printable page") &&
             passed;

    wxString longDocument;
    for (int i = 0; i < 120; ++i) {
        longDocument << wxString::Format("Line %03d: plain text printout check\n", i + 1);
    }
    TextPrintout multiPagePrintout("Long", longDocument, font, pageSetupData);
    configurePrintout(multiPagePrintout);
    multiPagePrintout.OnPreparePrinting();
    multiPagePrintout.GetPageInfo(&minPage, &maxPage, &fromPage, &toPage);
    passed = Check(minPage == 1 && maxPage > 1 && multiPagePrintout.OnPrintPage(1) &&
                       multiPagePrintout.OnPrintPage(maxPage) && !multiPagePrintout.HasPage(maxPage + 1),
                   "long document paginates across multiple pages") &&
             passed;
    passed = Check(multiPagePrintout.GetPrintFont().GetPointSize() == TextPrintLayout{}.fontSizePt,
                   "default print layout decouples print point size from the 12 pt screen font") &&
             passed;

    wxPageSetupDialogData wideMarginsSetup;
    wideMarginsSetup.SetMarginTopLeft(wxPoint(30, 20));
    wideMarginsSetup.SetMarginBottomRight(wxPoint(25, 22));
    const TextPrintLayout compactLayout{.topMarginMm = 20,
                                        .bottomMarginMm = 22,
                                        .leftMarginMm = 30,
                                        .rightMarginMm = 25,
                                        .fontSizePt = 9,
                                        .lineSpacingPercent = 20,
                                        .tabWidth = 2};
    TextPrintout compactPrintout("Compact", longDocument, font, wideMarginsSetup, compactLayout);
    configurePrintout(compactPrintout);
    compactPrintout.OnPreparePrinting();
    passed =
        Check(compactPrintout.GetPrintFont().GetPointSize() == 9, "custom print point size overrides screen size") &&
        passed;
    passed = Check(compactPrintout.GetContentRect().GetWidth() < multiPagePrintout.GetContentRect().GetWidth() &&
                       compactPrintout.GetContentRect().GetLeft() > multiPagePrintout.GetContentRect().GetLeft(),
                   "asymmetric left/right margins narrow and inset the printable content rect") &&
             passed;
    passed = Check(compactPrintout.GetLinesPerPage() != multiPagePrintout.GetLinesPerPage(),
                   "font size and line spacing adjust lines per page") &&
             passed;

    return passed;
}
}  // namespace

class TextEditorPanelApp final : public wxApp {
   public:
    bool OnInit() override;
    int OnRun() override;
    void OnAssertFailure(const wxChar* file, int line, const wxChar* function, const wxChar* condition,
                         const wxChar* message) override;

   private:
    void HandleRunSelfTests();
    TextEditorPanel* m_editor = nullptr;
    bool m_selfTest = false;
    int m_testExitCode = 0;
    bool m_assertionFailed = false;
};

wxIMPLEMENT_APP(TextEditorPanelApp);

bool TextEditorPanelApp::OnInit() {
    m_selfTest = argc > 1 && wxString(argv[1]) == "--self-test";
    if (m_selfTest) {
        std::cerr << "Running native text editor checks\n";
    }
    auto* mainFrame = new wxFrame(nullptr, wxID_ANY, "Test: Text Editor", wxDefaultPosition, wxSize(800, 600));
    auto* editorPanel = new TextEditorPanel(mainFrame);
    m_editor = editorPanel;

    auto* frameSizer = new wxBoxSizer(wxVERTICAL);
    frameSizer->Add(editorPanel, 1, wxEXPAND | wxALL, 0);
    mainFrame->SetSizer(frameSizer);
    mainFrame->Layout();
    if (!m_selfTest) {
        mainFrame->Show(true);
        editorPanel->FocusEditor();
    }
    return true;
}

int TextEditorPanelApp::OnRun() {
    if (m_selfTest) {
        // Exercise native controls directly without waiting for a visible
        // window or a desktop activation event to start the checks.
        HandleRunSelfTests();
        return m_testExitCode;
    }
    return wxApp::OnRun();
}

void TextEditorPanelApp::HandleRunSelfTests() {
    const bool passed = CheckEditing(*m_editor) && CheckPrinting();
    m_testExitCode = passed && !m_assertionFailed ? 0 : 1;
    std::cout << (m_testExitCode == 0 ? "Text editor checks passed\n" : "Text editor checks failed\n");
}

void TextEditorPanelApp::OnAssertFailure(const wxChar* file, int line, const wxChar* function, const wxChar* condition,
                                         const wxChar* message) {
    if (!m_selfTest) {
        wxApp::OnAssertFailure(file, line, function, condition, message);
        return;
    }
    m_assertionFailed = true;
    std::cerr << "wxWidgets assertion at " << wxString(file).ToStdString() << ':' << line << ": "
              << wxString(condition).ToStdString() << " " << wxString(message).ToStdString() << '\n';
}
