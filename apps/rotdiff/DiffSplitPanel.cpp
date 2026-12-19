#include "DiffSplitPanel.h"

#include <wx/filename.h>
#include <wx/intl.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <algorithm>
#include <utility>

#include "DiffEditorPanel.h"
#include "SyntaxHighlighter.h"

namespace {

wxString FormatByteSize(std::size_t bytes) {
    if (bytes < 1024) {
        return wxString::Format("%zu B", bytes);
    }
    if (bytes < 1024U * 1024U) {
        return wxString::Format("%.1f KB", static_cast<double>(bytes) / 1024.0);
    }
    return wxString::Format("%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
}

wxPanel* CreatePaneHeader(wxWindow* parent, wxStaticText*& outLabel) {
    auto* headerPanel = new wxPanel(parent);
    headerPanel->SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE));
    auto* sizer = new wxBoxSizer(wxHORIZONTAL);
    outLabel =
        new wxStaticText(headerPanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
    wxFont headerFont = outLabel->GetFont();
    headerFont.MakeBold();
    outLabel->SetFont(headerFont);
    sizer->Add(outLabel, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, headerPanel->FromDIP(8));
    headerPanel->SetSizer(sizer);
    headerPanel->SetMinSize(wxSize(-1, headerPanel->FromDIP(26)));
    return headerPanel;
}

}  // namespace

DiffSplitPanel::DiffSplitPanel(wxWindow* parent, OnStatsChangedCallback onStatsChanged)
    : wxPanel(parent), m_onStatsChanged(std::move(onStatsChanged)) {
    auto* rootSizer = new wxBoxSizer(wxVERTICAL);

    m_noticeBar = new wxPanel(this);
    m_noticeBar->SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_INFOBK));
    auto* noticeSizer = new wxBoxSizer(wxHORIZONTAL);
    m_noticeLabel = new wxStaticText(m_noticeBar, wxID_ANY, wxEmptyString);
    m_noticeLabel->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_INFOTEXT));
    noticeSizer->Add(m_noticeLabel, 1, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(6));
    m_noticeBar->SetSizer(noticeSizer);
    m_noticeBar->Hide();
    rootSizer->Add(m_noticeBar, 0, wxEXPAND);

    m_messagePanel = new wxPanel(this);
    auto* msgOuterSizer = new wxBoxSizer(wxVERTICAL);
    msgOuterSizer->AddStretchSpacer();
    m_messageTitle = new wxStaticText(m_messagePanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                      wxALIGN_CENTRE_HORIZONTAL);
    wxFont titleFont = m_messageTitle->GetFont();
    titleFont.SetPointSize(titleFont.GetPointSize() + 3);
    titleFont.MakeBold();
    m_messageTitle->SetFont(titleFont);
    m_messageDetail = new wxStaticText(m_messagePanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                       wxALIGN_CENTRE_HORIZONTAL);
    m_messageDetail->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
    msgOuterSizer->Add(m_messageTitle, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT, FromDIP(24));
    msgOuterSizer->AddSpacer(FromDIP(6));
    msgOuterSizer->Add(m_messageDetail, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT, FromDIP(24));
    msgOuterSizer->AddStretchSpacer();
    m_messagePanel->SetSizer(msgOuterSizer);
    rootSizer->Add(m_messagePanel, 1, wxEXPAND);

    m_splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_3D | wxSP_LIVE_UPDATE);
    m_splitter->SetMinimumPaneSize(FromDIP(120));
    m_splitter->SetSashGravity(0.5);

    m_leftPane = new wxPanel(m_splitter);
    auto* leftSizer = new wxBoxSizer(wxVERTICAL);
    leftSizer->Add(CreatePaneHeader(m_leftPane, m_leftHeader), 0, wxEXPAND);
    m_leftEditor = new DiffEditorPanel(
        m_leftPane, {.syntax = Syntax::None, .lineNumbers = true, .wordWrap = false, .readOnly = true}, {},
        [this](int firstLine, int xOffset) { HandleEditorScroll(true, firstLine, xOffset); });
    leftSizer->Add(m_leftEditor, 1, wxEXPAND);
    m_leftPane->SetSizer(leftSizer);

    m_rightPane = new wxPanel(m_splitter);
    auto* rightSizer = new wxBoxSizer(wxVERTICAL);
    rightSizer->Add(CreatePaneHeader(m_rightPane, m_rightHeader), 0, wxEXPAND);
    m_rightEditor = new DiffEditorPanel(
        m_rightPane, {.syntax = Syntax::None, .lineNumbers = true, .wordWrap = false, .readOnly = true}, {},
        [this](int firstLine, int xOffset) { HandleEditorScroll(false, firstLine, xOffset); });
    rightSizer->Add(m_rightEditor, 1, wxEXPAND);
    m_rightPane->SetSizer(rightSizer);

    m_splitter->SplitVertically(m_leftPane, m_rightPane);
    m_splitter->Bind(wxEVT_SIZE, &DiffSplitPanel::HandleSplitterSize, this);
    Bind(wxEVT_SYS_COLOUR_CHANGED, &DiffSplitPanel::HandleSystemColourChanged, this);
    m_splitter->Hide();
    rootSizer->Add(m_splitter, 1, wxEXPAND);

    SetSizer(rootSizer);
    ShowMessage(_("ROT Diff"), _("Select a changed file from the left panel to review its diff."));
}

DiffSplitPanel::~DiffSplitPanel() {
    if (m_leftEditor != nullptr) {
        m_leftEditor->SetScrollChangedCallback({});
    }
    if (m_rightEditor != nullptr) {
        m_rightEditor->SetScrollChangedCallback({});
    }
}

void DiffSplitPanel::ShowMessage(const wxString& title, const wxString& detail) {
    HideNotice();
    m_hunks.clear();
    m_addedLines = 0;
    m_deletedLines = 0;
    m_currentHunkIndex = -1;
    m_showingDiff = false;
    m_displayedPath.clear();
    m_displayedLeftLabel.clear();
    m_displayedRightLabel.clear();
    m_displayedLeftUtf8.clear();
    m_displayedRightUtf8.clear();

    m_messageTitle->SetLabel(title);
    m_messageDetail->SetLabel(detail);
    m_splitter->Hide();
    m_messagePanel->Show();
    m_messagePanel->Layout();
    Layout();
    NotifyStatsChanged();
}

void DiffSplitPanel::ShowSplitView() {
    m_messagePanel->Hide();
    m_splitter->Show();
    Layout();
    if (!m_initialSplitApplied) {
        const int width = m_splitter->GetClientSize().GetWidth();
        if (width > 0) {
            m_splitter->SetSashPosition(width / 2);
            m_initialSplitApplied = true;
        }
    }
    m_leftPane->Layout();
    m_rightPane->Layout();
}

void DiffSplitPanel::ShowNotice(const wxString& text) {
    m_noticeLabel->SetLabel(text);
    m_noticeBar->Show();
    Layout();
}

void DiffSplitPanel::HideNotice() {
    if (m_noticeBar->IsShown()) {
        m_noticeBar->Hide();
        Layout();
    }
}

void DiffSplitPanel::ShowComparison(const GitFileComparison& comparison) {
    const wxString relPath = wxString::FromUTF8(comparison.file.path);
    const wxString oldRelPath = comparison.file.oldPath.empty() ? relPath : wxString::FromUTF8(comparison.file.oldPath);

    if (comparison.left.isTooLarge || comparison.right.isTooLarge) {
        const std::size_t maxSize = std::max(comparison.left.byteSize, comparison.right.byteSize);
        ShowMessage(relPath, wxString::Format(_("File is too large for inline diff preview (%s)."),
                                              FormatByteSize(maxSize).c_str()));
        return;
    }

    if (comparison.left.isBinary || comparison.right.isBinary) {
        const wxString leftSize = comparison.left.exists ? FormatByteSize(comparison.left.byteSize) : _("missing");
        const wxString rightSize = comparison.right.exists ? FormatByteSize(comparison.right.byteSize) : _("missing");
        const wxString detail =
            wxString::Format(wxString::FromUTF8("Binary or non-UTF-8 file (%s vs %s) — text diff is not available."),
                             leftSize.c_str(), rightSize.c_str());
        ShowMessage(relPath, detail);
        return;
    }

    if (m_showingDiff && m_displayedPath == comparison.file.path && m_displayedLeftLabel == comparison.left.label &&
        m_displayedRightLabel == comparison.right.label && m_displayedLeftUtf8 == comparison.left.utf8Text &&
        m_displayedRightUtf8 == comparison.right.utf8Text) {
        return;
    }

    SplitDiffResult diff = DiffEngine::ComputeSplitDiff(comparison.left.utf8Text, comparison.right.utf8Text);
    const Syntax syntax = SyntaxHighlighter::GetSyntaxForPath(wxFileName(wxString::FromUTF8(comparison.file.path)));

    m_displayedPath = comparison.file.path;
    m_displayedLeftLabel = comparison.left.label;
    m_displayedRightLabel = comparison.right.label;
    m_displayedLeftUtf8 = comparison.left.utf8Text;
    m_displayedRightUtf8 = comparison.right.utf8Text;

    m_hunks = std::move(diff.hunks);
    m_addedLines = diff.addedLines;
    m_deletedLines = diff.deletedLines;
    m_currentHunkIndex = m_hunks.empty() ? -1 : 0;
    m_showingDiff = true;

    m_leftHeader->SetLabel(comparison.left.label + wxString::FromUTF8("  —  ") + oldRelPath);
    m_rightHeader->SetLabel(wxString::Format(wxString::FromUTF8("%s  —  %s   (+%d  -%d)"),
                                             comparison.right.label.c_str(), relPath.c_str(), m_addedLines,
                                             m_deletedLines));

    if (diff.usedFallbackDiff) {
        ShowNotice(_("Diff is very large; simplified block alignment is shown."));
    } else if (diff.onlyLineEndingsDiffer) {
        ShowNotice(_("File contents match except for line endings (CRLF / LF)."));
    } else if (m_hunks.empty()) {
        ShowNotice(_("No textual differences between the compared sides."));
    } else {
        HideNotice();
    }

    ShowSplitView();

    m_syncingScroll = true;
    m_leftEditor->SetSyntax(syntax);
    m_rightEditor->SetSyntax(syntax);
    m_leftEditor->LoadDiffText(diff.leftText, std::move(diff.leftDecorations), std::move(diff.leftInlineSpans));
    m_rightEditor->LoadDiffText(diff.rightText, std::move(diff.rightDecorations), std::move(diff.rightInlineSpans));
    m_syncingScroll = false;

    if (!m_hunks.empty()) {
        const int firstHunkLine = m_hunks.front().displayStartLine;
        if (firstHunkLine > m_leftEditor->GetVisibleLineCount() / 2) {
            NavigateToHunk(0);
        } else {
            NotifyStatsChanged();
        }
    } else {
        NotifyStatsChanged();
    }
}

void DiffSplitPanel::NavigateToHunk(int index) {
    if (m_hunks.empty()) {
        return;
    }
    const int count = static_cast<int>(m_hunks.size());
    const int wrapped = ((index % count) + count) % count;
    m_currentHunkIndex = wrapped;

    const int targetLine = m_hunks[static_cast<std::size_t>(wrapped)].displayStartLine;
    m_syncingScroll = true;
    m_leftEditor->ScrollToLine(targetLine, true);
    m_rightEditor->ScrollToLine(targetLine, true);
    m_rightEditor->SetFirstVisibleLine(m_leftEditor->GetFirstVisibleLine());
    m_rightEditor->SetXOffset(m_leftEditor->GetXOffset());
    m_syncingScroll = false;

    NotifyStatsChanged();
}

void DiffSplitPanel::NextHunk() {
    if (m_hunks.empty()) {
        return;
    }
    NavigateToHunk(m_currentHunkIndex + 1);
}

void DiffSplitPanel::PreviousHunk() {
    if (m_hunks.empty()) {
        return;
    }
    NavigateToHunk(m_currentHunkIndex <= 0 ? static_cast<int>(m_hunks.size()) - 1 : m_currentHunkIndex - 1);
}

bool DiffSplitPanel::HasHunks() const {
    return m_showingDiff && !m_hunks.empty();
}

DiffSplitPanel::Stats DiffSplitPanel::GetStats() const {
    return {
        .addedLines = m_addedLines,
        .deletedLines = m_deletedLines,
        .hunkCount = static_cast<int>(m_hunks.size()),
        .currentHunkIndex = m_currentHunkIndex,
        .showingDiff = m_showingDiff,
    };
}

void DiffSplitPanel::SetWordWrap(bool enabled) {
    m_leftEditor->SetWordWrap(enabled);
    m_rightEditor->SetWordWrap(enabled);
}

bool DiffSplitPanel::IsWordWrapEnabled() const {
    return m_rightEditor->IsWordWrapEnabled();
}

void DiffSplitPanel::SetEditorFont(const wxFont& font) {
    m_leftEditor->SetEditorFont(font);
    m_rightEditor->SetEditorFont(font);
}

wxFont DiffSplitPanel::GetEditorFont() const {
    return m_rightEditor->GetEditorFont();
}

DiffEditorPanel* DiffSplitPanel::GetActiveEditor() const {
    if (ContainsFocus(m_leftEditor)) {
        return m_leftEditor;
    }
    return m_rightEditor;
}

void DiffSplitPanel::Copy() {
    GetActiveEditor()->Copy();
}

void DiffSplitPanel::SelectAll() {
    GetActiveEditor()->SelectAll();
}

bool DiffSplitPanel::CanCopy() const {
    return GetActiveEditor()->CanCopy();
}

bool DiffSplitPanel::CanSelectAll() const {
    return m_showingDiff;
}

wxString DiffSplitPanel::GetSelectedText() const {
    return GetActiveEditor()->GetSelectedText();
}

bool DiffSplitPanel::FindText(const wxString& text, const TextSearchOptions& options) {
    if (!m_showingDiff) {
        return false;
    }
    return GetActiveEditor()->FindText(text, options);
}

bool DiffSplitPanel::ContainsEditorFocus() const {
    return ContainsFocus(m_leftEditor) || ContainsFocus(m_rightEditor);
}

void DiffSplitPanel::FocusEditor() {
    if (m_showingDiff) {
        GetActiveEditor()->FocusEditor();
    }
}

void DiffSplitPanel::NotifyStatsChanged() const {
    if (m_onStatsChanged) {
        m_onStatsChanged(GetStats());
    }
}

void DiffSplitPanel::HandleEditorScroll(bool fromLeft, int firstVisibleLine, int xOffset) {
    if (m_syncingScroll || !m_showingDiff) {
        return;
    }
    m_syncingScroll = true;
    DiffEditorPanel* target = fromLeft ? m_rightEditor : m_leftEditor;
    target->SetFirstVisibleLine(firstVisibleLine);
    target->SetXOffset(xOffset);
    m_syncingScroll = false;
}

void DiffSplitPanel::HandleSplitterSize(wxSizeEvent& event) {
    if (!m_initialSplitApplied && m_splitter->IsSplit()) {
        const int width = event.GetSize().GetWidth();
        if (width > 0) {
            m_splitter->SetSashPosition(width / 2);
            m_initialSplitApplied = true;
        }
    }
    event.Skip();
}

void DiffSplitPanel::HandleSystemColourChanged(wxSysColourChangedEvent& event) {
    m_noticeBar->SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_INFOBK));
    m_noticeLabel->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_INFOTEXT));
    m_messagePanel->SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW));
    m_messageTitle->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
    m_messageDetail->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
    m_leftHeader->GetParent()->SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE));
    m_rightHeader->GetParent()->SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE));
    m_leftHeader->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT));
    m_rightHeader->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_BTNTEXT));
    Refresh();
    event.Skip();
}
