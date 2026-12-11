#include "DiffEngine.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <iterator>
#include <string_view>
#include <utility>
#include <vector>

namespace {

enum class EditOp {
    Equal,
    Delete,
    Insert,
};

constexpr int kMaxLineDiffCost = 1600;
constexpr int kMaxTokenDiffCost = 128;
constexpr std::size_t kMaxInlineDiffLineLength = 1000;

std::vector<std::string_view> SplitLines(std::string_view text) {
    std::vector<std::string_view> lines;
    if (text.empty()) {
        return lines;
    }

    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t newline = text.find('\n', start);
        std::size_t end = (newline == std::string_view::npos) ? text.size() : newline;
        if (end > start && text[end - 1] == '\r') {
            --end;
        }
        lines.push_back(text.substr(start, end - start));
        if (newline == std::string_view::npos) {
            break;
        }
        start = newline + 1;
    }
    return lines;
}

std::uint64_t HashLine(std::string_view line) {
    // 64-bit FNV-1a gives fast integer pre-filtering before exact equality checks.
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char ch : line) {
        hash ^= ch;
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::vector<std::uint64_t> HashLines(const std::vector<std::string_view>& lines) {
    std::vector<std::uint64_t> hashes;
    hashes.reserve(lines.size());
    std::ranges::transform(lines, std::back_inserter(hashes), HashLine);
    return hashes;
}

template <typename EqualFn>
std::vector<EditOp> ComputeEditScript(int countA, int countB, EqualFn&& equal, int maxCost, bool& usedFallback) {
    usedFallback = false;
    int prefix = 0;
    while (prefix < countA && prefix < countB && equal(prefix, prefix)) {
        ++prefix;
    }

    int suffix = 0;
    while (suffix < (countA - prefix) && suffix < (countB - prefix) &&
           equal(countA - 1 - suffix, countB - 1 - suffix)) {
        ++suffix;
    }

    std::vector<EditOp> ops;
    ops.reserve(static_cast<std::size_t>(std::max(countA, countB) + prefix + suffix));
    ops.insert(ops.end(), static_cast<std::size_t>(prefix), EditOp::Equal);

    const int midN = countA - prefix - suffix;
    const int midM = countB - prefix - suffix;

    if (midN == 0) {
        ops.insert(ops.end(), static_cast<std::size_t>(midM), EditOp::Insert);
    } else if (midM == 0) {
        ops.insert(ops.end(), static_cast<std::size_t>(midN), EditOp::Delete);
    } else {
        const int limitD = std::min(midN + midM, maxCost);
        const int offset = limitD;
        std::vector<int> v(static_cast<std::size_t>(2 * limitD + 1), 0);
        std::vector<std::vector<int>> trace(static_cast<std::size_t>(limitD + 1));

        int foundD = -1;
        for (int d = 0; d <= limitD; ++d) {
            if (d > 0) {
                const int prevSpan = d - 1;
                trace[static_cast<std::size_t>(d)].assign(v.begin() + (offset - prevSpan),
                                                          v.begin() + (offset + prevSpan + 1));
            }
            for (int k = -d; k <= d; k += 2) {
                const bool down = (k == -d || (k != d && v[static_cast<std::size_t>(offset + k - 1)] <
                                                             v[static_cast<std::size_t>(offset + k + 1)]));
                int x = down ? v[static_cast<std::size_t>(offset + k + 1)]
                             : v[static_cast<std::size_t>(offset + k - 1)] + 1;
                int y = x - k;
                while (x < midN && y < midM && equal(prefix + x, prefix + y)) {
                    ++x;
                    ++y;
                }
                v[static_cast<std::size_t>(offset + k)] = x;
                if (x >= midN && y >= midM) {
                    foundD = d;
                    break;
                }
            }
            if (foundD >= 0) {
                break;
            }
        }

        if (foundD < 0) {
            usedFallback = true;
            ops.insert(ops.end(), static_cast<std::size_t>(midN), EditOp::Delete);
            ops.insert(ops.end(), static_cast<std::size_t>(midM), EditOp::Insert);
        } else {
            std::vector<EditOp> midReversed;
            midReversed.reserve(static_cast<std::size_t>(midN + midM));
            int x = midN;
            int y = midM;
            for (int d = foundD; d >= 1; --d) {
                const auto& prevV = trace[static_cast<std::size_t>(d)];
                const int prevOffset = d - 1;
                const int k = x - y;
                const bool down = (k == -d || (k != d && prevV[static_cast<std::size_t>(k - 1 + prevOffset)] <
                                                             prevV[static_cast<std::size_t>(k + 1 + prevOffset)]));
                const int prevK = down ? k + 1 : k - 1;
                const int prevX = prevV[static_cast<std::size_t>(prevK + prevOffset)];
                const int midX = down ? prevX : prevX + 1;
                const int midY = midX - k;

                while (x > midX && y > midY) {
                    midReversed.push_back(EditOp::Equal);
                    --x;
                    --y;
                }
                if (down) {
                    midReversed.push_back(EditOp::Insert);
                    --y;
                } else {
                    midReversed.push_back(EditOp::Delete);
                    --x;
                }
            }
            while (x > 0 && y > 0) {
                midReversed.push_back(EditOp::Equal);
                --x;
                --y;
            }
            ops.insert(ops.end(), midReversed.rbegin(), midReversed.rend());
        }
    }

    ops.insert(ops.end(), static_cast<std::size_t>(suffix), EditOp::Equal);
    return ops;
}

struct TokenSlice {
    int byteStart = 0;
    int byteLength = 0;
    std::string_view text;
};

bool IsWordByte(unsigned char ch) {
    return std::isalnum(ch) != 0 || ch == '_' || ch >= 0x80;
}

bool IsSpaceByte(unsigned char ch) {
    return ch == ' ' || ch == '\t';
}

std::vector<TokenSlice> TokenizeLine(std::string_view line) {
    std::vector<TokenSlice> tokens;
    const int length = static_cast<int>(line.size());
    int index = 0;
    while (index < length) {
        const int start = index;
        const auto ch = static_cast<unsigned char>(line[static_cast<std::size_t>(index)]);
        if (IsWordByte(ch)) {
            while (index < length && IsWordByte(static_cast<unsigned char>(line[static_cast<std::size_t>(index)]))) {
                ++index;
            }
        } else if (IsSpaceByte(ch)) {
            while (index < length && IsSpaceByte(static_cast<unsigned char>(line[static_cast<std::size_t>(index)]))) {
                ++index;
            }
        } else {
            ++index;
        }
        tokens.push_back(
            {.byteStart = start,
             .byteLength = index - start,
             .text = line.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(index - start))});
    }
    return tokens;
}

void AppendInlineSpans(int displayLine, std::string_view leftLine, std::string_view rightLine,
                       std::vector<DiffEditorPanel::DiffInlineSpan>& leftSpans,
                       std::vector<DiffEditorPanel::DiffInlineSpan>& rightSpans) {
    if (leftLine.empty() || rightLine.empty() || leftLine.size() > kMaxInlineDiffLineLength ||
        rightLine.size() > kMaxInlineDiffLineLength) {
        return;
    }

    const std::vector<TokenSlice> leftTokens = TokenizeLine(leftLine);
    const std::vector<TokenSlice> rightTokens = TokenizeLine(rightLine);
    if (leftTokens.empty() || rightTokens.empty()) {
        return;
    }

    bool usedFallback = false;
    const std::vector<EditOp> tokenOps = ComputeEditScript(
        static_cast<int>(leftTokens.size()), static_cast<int>(rightTokens.size()),
        [&leftTokens, &rightTokens](int i, int j) {
            return leftTokens[static_cast<std::size_t>(i)].text == rightTokens[static_cast<std::size_t>(j)].text;
        },
        kMaxTokenDiffCost, usedFallback);

    if (usedFallback) {
        return;
    }

    // Coalesce contiguous token spans on each side so Scintilla draws one box per changed range.
    int leftIndex = 0;
    int rightIndex = 0;
    auto flushSpan = [&](int& spanStart, int& spanLength, std::vector<DiffEditorPanel::DiffInlineSpan>& target,
                         DiffEditorPanel::DiffInlineKind kind) {
        if (spanLength > 0) {
            target.push_back({.line = displayLine, .byteStart = spanStart, .byteLength = spanLength, .kind = kind});
            spanStart = -1;
            spanLength = 0;
        }
    };

    int leftSpanStart = -1;
    int leftSpanLen = 0;
    int rightSpanStart = -1;
    int rightSpanLen = 0;

    for (const EditOp op : tokenOps) {
        if (op == EditOp::Equal) {
            flushSpan(leftSpanStart, leftSpanLen, leftSpans, DiffEditorPanel::DiffInlineKind::Deleted);
            flushSpan(rightSpanStart, rightSpanLen, rightSpans, DiffEditorPanel::DiffInlineKind::Added);
            ++leftIndex;
            ++rightIndex;
        } else if (op == EditOp::Delete) {
            const TokenSlice& token = leftTokens[static_cast<std::size_t>(leftIndex++)];
            if (leftSpanLen == 0) {
                leftSpanStart = token.byteStart;
            }
            leftSpanLen += token.byteLength;
        } else {
            const TokenSlice& token = rightTokens[static_cast<std::size_t>(rightIndex++)];
            if (rightSpanLen == 0) {
                rightSpanStart = token.byteStart;
            }
            rightSpanLen += token.byteLength;
        }
    }
    flushSpan(leftSpanStart, leftSpanLen, leftSpans, DiffEditorPanel::DiffInlineKind::Deleted);
    flushSpan(rightSpanStart, rightSpanLen, rightSpans, DiffEditorPanel::DiffInlineKind::Added);
}

void AppendDisplayLine(std::string& buffer, bool& firstLine, std::string_view lineText) {
    if (!firstLine) {
        buffer.push_back('\n');
    }
    firstLine = false;
    buffer.append(lineText);
}

}  // namespace

namespace DiffEngine {

SplitDiffResult ComputeSplitDiff(const std::string& leftUtf8, const std::string& rightUtf8) {
    SplitDiffResult result;

    const std::vector<std::string_view> leftLines = SplitLines(leftUtf8);
    const std::vector<std::string_view> rightLines = SplitLines(rightUtf8);

    const std::vector<std::uint64_t> leftHashes = HashLines(leftLines);
    const std::vector<std::uint64_t> rightHashes = HashLines(rightLines);

    const std::vector<EditOp> ops = ComputeEditScript(
        static_cast<int>(leftLines.size()), static_cast<int>(rightLines.size()),
        [&leftLines, &rightLines, &leftHashes, &rightHashes](int i, int j) {
            return leftHashes[static_cast<std::size_t>(i)] == rightHashes[static_cast<std::size_t>(j)] &&
                   leftLines[static_cast<std::size_t>(i)] == rightLines[static_cast<std::size_t>(j)];
        },
        kMaxLineDiffCost, result.usedFallbackDiff);

    std::string leftBuffer;
    std::string rightBuffer;
    leftBuffer.reserve(leftUtf8.size() + 64);
    rightBuffer.reserve(rightUtf8.size() + 64);
    bool leftFirst = true;
    bool rightFirst = true;

    int leftIdx = 0;
    int rightIdx = 0;
    int displayLine = 0;
    std::size_t opIdx = 0;

    while (opIdx < ops.size()) {
        if (ops[opIdx] == EditOp::Equal) {
            const std::string_view leftLine = leftLines[static_cast<std::size_t>(leftIdx)];
            const std::string_view rightLine = rightLines[static_cast<std::size_t>(rightIdx)];
            AppendDisplayLine(leftBuffer, leftFirst, leftLine);
            AppendDisplayLine(rightBuffer, rightFirst, rightLine);
            result.leftDecorations.push_back(
                {.kind = DiffEditorPanel::DiffLineKind::None, .lineNumberText = wxString::Format("%d", leftIdx + 1)});
            result.rightDecorations.push_back(
                {.kind = DiffEditorPanel::DiffLineKind::None, .lineNumberText = wxString::Format("%d", rightIdx + 1)});
            ++leftIdx;
            ++rightIdx;
            ++displayLine;
            ++opIdx;
            continue;
        }

        int delCount = 0;
        int insCount = 0;
        while (opIdx < ops.size() && ops[opIdx] != EditOp::Equal) {
            if (ops[opIdx] == EditOp::Delete) {
                ++delCount;
            } else {
                ++insCount;
            }
            ++opIdx;
        }

        const int hunkDisplayStart = displayLine;
        const int hunkLeftStart = leftIdx + 1;
        const int hunkRightStart = rightIdx + 1;
        const int pairedCount = std::min(delCount, insCount);
        const int blockHeight = std::max(delCount, insCount);

        for (int i = 0; i < blockHeight; ++i) {
            if (i < pairedCount) {
                const std::string_view leftLine = leftLines[static_cast<std::size_t>(leftIdx + i)];
                const std::string_view rightLine = rightLines[static_cast<std::size_t>(rightIdx + i)];
                AppendDisplayLine(leftBuffer, leftFirst, leftLine);
                AppendDisplayLine(rightBuffer, rightFirst, rightLine);
                result.leftDecorations.push_back({.kind = DiffEditorPanel::DiffLineKind::Deleted,
                                                  .lineNumberText = wxString::Format("%d", leftIdx + i + 1)});
                result.rightDecorations.push_back({.kind = DiffEditorPanel::DiffLineKind::Added,
                                                   .lineNumberText = wxString::Format("%d", rightIdx + i + 1)});
                AppendInlineSpans(displayLine, leftLine, rightLine, result.leftInlineSpans, result.rightInlineSpans);
                ++result.deletedLines;
                ++result.addedLines;
            } else if (i < delCount) {
                const std::string_view leftLine = leftLines[static_cast<std::size_t>(leftIdx + i)];
                AppendDisplayLine(leftBuffer, leftFirst, leftLine);
                AppendDisplayLine(rightBuffer, rightFirst, "");
                result.leftDecorations.push_back({.kind = DiffEditorPanel::DiffLineKind::Deleted,
                                                  .lineNumberText = wxString::Format("%d", leftIdx + i + 1)});
                result.rightDecorations.push_back(
                    {.kind = DiffEditorPanel::DiffLineKind::Filler, .lineNumberText = wxString{}});
                ++result.deletedLines;
            } else {
                const std::string_view rightLine = rightLines[static_cast<std::size_t>(rightIdx + i)];
                AppendDisplayLine(leftBuffer, leftFirst, "");
                AppendDisplayLine(rightBuffer, rightFirst, rightLine);
                result.leftDecorations.push_back(
                    {.kind = DiffEditorPanel::DiffLineKind::Filler, .lineNumberText = wxString{}});
                result.rightDecorations.push_back({.kind = DiffEditorPanel::DiffLineKind::Added,
                                                   .lineNumberText = wxString::Format("%d", rightIdx + i + 1)});
                ++result.addedLines;
            }
            ++displayLine;
        }

        result.hunks.push_back({
            .displayStartLine = hunkDisplayStart,
            .displayEndLine = displayLine,
            .leftStartLine = hunkLeftStart,
            .leftLineCount = delCount,
            .rightStartLine = hunkRightStart,
            .rightLineCount = insCount,
        });

        leftIdx += delCount;
        rightIdx += insCount;
    }

    result.onlyLineEndingsDiffer = result.hunks.empty() && leftUtf8 != rightUtf8;
    result.leftText = wxString::FromUTF8(leftBuffer.data(), leftBuffer.size());
    result.rightText = wxString::FromUTF8(rightBuffer.data(), rightBuffer.size());
    return result;
}

}  // namespace DiffEngine
