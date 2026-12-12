#pragma once

#include <wx/string.h>

#include <functional>
#include <vector>

#include "ScintillaTextEditorPanel.h"

class wxStyledTextEvent;

/**
 * Read-only split-diff specialization of ScintillaTextEditorPanel that renders
 * original file line numbers, added/deleted/filler backgrounds, inline change
 * indicators, filler-aware clipboard copy, and scroll synchronization hooks.
 */
class DiffEditorPanel final : public ScintillaTextEditorPanel {
   public:
    enum class DiffLineKind {
        None,
        Added,
        Deleted,
        Filler,
    };

    enum class DiffInlineKind {
        Added,
        Deleted,
    };

    struct DiffLineDecoration {
        DiffLineKind kind = DiffLineKind::None;
        wxString lineNumberText;
    };

    struct DiffInlineSpan {
        int line = 0;
        int byteStart = 0;
        int byteLength = 0;
        DiffInlineKind kind = DiffInlineKind::Added;
    };

    using OnScrollChangedCallback = std::function<void(int firstVisibleLine, int xOffset)>;

    explicit DiffEditorPanel(wxWindow* parent, Options options = {.lineNumbers = true, .readOnly = true},
                             Callbacks callbacks = {}, OnScrollChangedCallback onScrollChanged = {});

    void LoadDiffText(const wxString& text, std::vector<DiffLineDecoration> decorations,
                      const std::vector<DiffInlineSpan>& inlineSpans);
    void ClearDiffDecorations();

    void SetScrollChangedCallback(OnScrollChangedCallback onScrollChanged);
    [[nodiscard]] int GetFirstVisibleLine() const;
    void SetFirstVisibleLine(int line);
    [[nodiscard]] int GetXOffset() const;
    void SetXOffset(int offset);
    [[nodiscard]] int GetVisibleLineCount() const;
    void ScrollToLine(int line, bool centerInView = true);

    void Copy() override;
    [[nodiscard]] wxString GetSelectedText() const override;

   protected:
    void HandleBeforeLoadText() override;
    void HandleApplyCustomStyles() override;
    [[nodiscard]] int GetLineNumberMarginDigits() const override;

   private:
    std::vector<DiffLineDecoration> m_decorations;
    int m_maxDiffDigits = 0;
    OnScrollChangedCallback m_onScrollChanged;
    int m_lastFirstVisibleLine = 0;
    int m_lastXOffset = 0;

    void ClearDiffVisuals();
    [[nodiscard]] bool SelectionContainsFillerLines() const;
    void HandleEditorUpdateUI(wxStyledTextEvent& event);
    void HandleEditorClipboardCopy(wxStyledTextEvent& event);
};
