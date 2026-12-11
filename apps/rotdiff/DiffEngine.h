#pragma once

#include <wx/string.h>

#include <string>
#include <vector>

#include "DiffEditorPanel.h"

struct DiffHunk {
    int displayStartLine = 0;
    int displayEndLine = 0;
    int leftStartLine = 0;
    int leftLineCount = 0;
    int rightStartLine = 0;
    int rightLineCount = 0;
};

struct SplitDiffResult {
    wxString leftText;
    wxString rightText;
    std::vector<DiffEditorPanel::DiffLineDecoration> leftDecorations;
    std::vector<DiffEditorPanel::DiffLineDecoration> rightDecorations;
    std::vector<DiffEditorPanel::DiffInlineSpan> leftInlineSpans;
    std::vector<DiffEditorPanel::DiffInlineSpan> rightInlineSpans;
    std::vector<DiffHunk> hunks;
    int addedLines = 0;
    int deletedLines = 0;
    bool usedFallbackDiff = false;
    bool onlyLineEndingsDiffer = false;
};

/** Computes an aligned side-by-side line diff and inline token highlights. */
namespace DiffEngine {

[[nodiscard]] SplitDiffResult ComputeSplitDiff(const std::string& leftUtf8, const std::string& rightUtf8);

}  // namespace DiffEngine
