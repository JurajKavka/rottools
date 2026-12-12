#pragma once

#include <wx/font.h>
#include <wx/panel.h>
#include <wx/splitter.h>
#include <wx/string.h>

#include <functional>
#include <vector>

#include "DiffEngine.h"
#include "GitRepository.h"
#include "HelperFunctions.h"

class DiffEditorPanel;
class wxStaticText;

/**
 * Side-by-side git diff viewer backed by two synchronized DiffEditorPanel widgets.
 */
class DiffSplitPanel final : public wxPanel {
   public:
    struct Stats {
        int addedLines = 0;
        int deletedLines = 0;
        int hunkCount = 0;
        int currentHunkIndex = -1;  // 0-based when hunks exist
        bool showingDiff = false;
    };

    using OnStatsChangedCallback = std::function<void(const Stats&)>;

    explicit DiffSplitPanel(wxWindow* parent, OnStatsChangedCallback onStatsChanged = {});
    ~DiffSplitPanel() override;

    void ShowMessage(const wxString& title, const wxString& detail);
    void ShowComparison(const GitFileComparison& comparison);

    void NextHunk();
    void PreviousHunk();
    [[nodiscard]] bool HasHunks() const;
    [[nodiscard]] Stats GetStats() const;

    void SetWordWrap(bool enabled);
    [[nodiscard]] bool IsWordWrapEnabled() const;
    void SetEditorFont(const wxFont& font);
    [[nodiscard]] wxFont GetEditorFont() const;

    void Copy();
    void SelectAll();
    [[nodiscard]] bool CanCopy() const;
    [[nodiscard]] bool CanSelectAll() const;
    [[nodiscard]] wxString GetSelectedText() const;
    [[nodiscard]] bool FindText(const wxString& text, const TextSearchOptions& options = {});
    [[nodiscard]] bool ContainsEditorFocus() const;
    void FocusEditor();

   private:
    wxPanel* m_noticeBar = nullptr;
    wxStaticText* m_noticeLabel = nullptr;
    wxPanel* m_messagePanel = nullptr;
    wxStaticText* m_messageTitle = nullptr;
    wxStaticText* m_messageDetail = nullptr;

    wxSplitterWindow* m_splitter = nullptr;
    wxPanel* m_leftPane = nullptr;
    wxPanel* m_rightPane = nullptr;
    wxStaticText* m_leftHeader = nullptr;
    wxStaticText* m_rightHeader = nullptr;
    DiffEditorPanel* m_leftEditor = nullptr;
    DiffEditorPanel* m_rightEditor = nullptr;

    OnStatsChangedCallback m_onStatsChanged;
    std::vector<DiffHunk> m_hunks;
    int m_addedLines = 0;
    int m_deletedLines = 0;
    int m_currentHunkIndex = -1;
    bool m_showingDiff = false;
    bool m_syncingScroll = false;
    bool m_initialSplitApplied = false;

    std::string m_displayedPath;
    wxString m_displayedLeftLabel;
    wxString m_displayedRightLabel;
    std::string m_displayedLeftUtf8;
    std::string m_displayedRightUtf8;

    void ShowNotice(const wxString& text);
    void HideNotice();
    void ShowSplitView();
    void NavigateToHunk(int index);
    void NotifyStatsChanged() const;
    [[nodiscard]] DiffEditorPanel* GetActiveEditor() const;
    void HandleEditorScroll(bool fromLeft, int firstVisibleLine, int xOffset);
    void HandleSplitterSize(wxSizeEvent& event);
    void HandleSystemColourChanged(wxSysColourChangedEvent& event);
};
