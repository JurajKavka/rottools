#include <iostream>
#include <utility>

#include "HelperFunctions.h"

namespace {
bool Check(bool condition, const char* description) {
    if (!condition) {
        printError("FAIL: {}", description);
    }
    return condition;
}
}  // namespace

int main() {
    printCppVersion();
    printLog("Log as standard string.");
    printLog(wxString("Log as wxString string."));
    printLog("Test std::format - Hello {}", "World");
    printError("Printing to std error the error code {}", 123);

    const wxString sample = "cat scatter CAT";
    bool passed = Check(FindTextMatch(sample, "cat", {.wholeWord = true}) == std::pair<std::size_t, std::size_t>{0, 3},
                        "forward whole-word match at start");
    passed = Check(FindTextMatch(sample, "cat", {.wholeWord = true}, 3) == std::pair<std::size_t, std::size_t>{12, 15},
                   "case-insensitive whole-word match skips substring") &&
             passed;
    passed = Check(!FindTextMatch(sample, "cat", {.matchCase = true, .wholeWord = true}, 3).has_value(),
                   "case-sensitive match skips uppercase") &&
             passed;
    passed = Check(FindTextMatch(sample, "cat", {.backwards = true, .wholeWord = true}, 12) ==
                       std::pair<std::size_t, std::size_t>{0, 3},
                   "backwards whole-word match") &&
             passed;
    passed = Check(!FindTextMatch(sample, "cat", {.backwards = true}, 0).has_value(),
                   "backwards search at index 0 returns nullopt") &&
             passed;
    passed = Check(!ContainsLineBreak("single line"), "plain string literal has no line break") && passed;
    passed = Check(ContainsLineBreak(std::string("line1\nline2")), "std::string with LF has line break") && passed;
    passed =
        Check(ContainsLineBreak(std::string_view("line1\rline2")), "std::string_view with CR has line break") && passed;
    passed = Check(!ContainsLineBreak(wxString("single line")), "wxString without line break") && passed;
    passed = Check(ContainsLineBreak(wxString("line1\r\nline2")), "wxString with CRLF has line break") && passed;
    if (!passed) {
        return 1;
    }
    printLog("HelperFunctions smoke checks passed.");
    return 0;
}
