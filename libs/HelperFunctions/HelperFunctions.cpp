#include "HelperFunctions.h"

#include <wx/artprov.h>
#include <wx/fdrepdlg.h>
#include <wx/intl.h>
#include <wx/menu.h>
#include <wx/platinfo.h>
#include <wx/window.h>
#include <wx/wxcrt.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <utility>

namespace detail {
void WriteLogLine(std::ostream& stream, const std::string& line) {
    static std::mutex logMutex;
    std::lock_guard lock(logMutex);
    stream << line << '\n';
}
}  // namespace detail

void printLog(const wxString& msg) {
    detail::WriteLogLine(std::cout, msg.ToStdString());
}

void printError(const wxString& msg) {
    detail::WriteLogLine(std::cerr, msg.ToStdString());
}

std::string trimToStdString(const wxString& str) {
    wxString copy = str;
    return copy.Trim(true).Trim(false).ToStdString();
}

bool IsMacOsPlatform() {
    return wxPlatformInfo::Get().GetPortId() == wxPORT_OSX;
}

wxString GetLastDirectoryName(const wxFileName& directory) {
    const wxArrayString& directories = directory.GetDirs();
    return directories.IsEmpty() ? directory.GetFullPath() : directories.Last();
}

bool IsSameFilePath(const wxFileName& left, const wxFileName& right) {
    return left.IsOk() && right.IsOk() && left.SameAs(right);
}

bool IsFileWithinDirectory(const wxFileName& file, const wxFileName& directory) {
    if (!file.IsOk() || !directory.IsOk()) {
        return false;
    }

    wxFileName parent = wxFileName::DirName(file.GetPath());
    while (true) {
        if (IsSameFilePath(parent, directory)) {
            return true;
        }
        if (parent.GetDirCount() == 0) {
            return false;
        }
        parent.RemoveLastDir();
    }
}

std::filesystem::path ToFilesystemPath(const wxString& value) {
    if (value.IsEmpty()) {
        return {};
    }

#ifdef _WIN32
    return std::filesystem::path(value.ToStdWstring());
#else
    const wxScopedCharBuffer utf8 = value.utf8_str();
    return std::filesystem::path(utf8.data());
#endif
}

wxString FromFilesystemPath(const std::filesystem::path& path) {
    const auto u8 = path.u8string();
    return wxString::FromUTF8(reinterpret_cast<const char*>(u8.data()), u8.size());
}

bool IsMarkdownFile(const wxFileName& filePath) {
    const wxString extension = filePath.GetExt().Lower();
    return extension == "md" || extension == "markdown";
}

void printCppVersion() {
#if __cplusplus == 202302L
    std::cout << "C++23" << std::endl;
#elif __cplusplus == 202002L
    std::cout << "C++20" << std::endl;
#elif __cplusplus == 201703L
    std::cout << "C++17" << std::endl;
#elif __cplusplus == 201402L
    std::cout << "C++14" << std::endl;
#elif __cplusplus == 201103L
    std::cout << "C++11" << std::endl;
#elif __cplusplus == 199711L
    std::cout << "C++98" << std::endl;
#else
    std::cout << "Unknown/Experimental (" << __cplusplus << ")" << std::endl;
#endif
}

bool ReadFileUtf8(const wxFileName& filePath, wxString& contents) {
    std::ifstream in(filePath.GetFullPath().fn_str(), std::ios::binary);
    if (!in) {
        return false;
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    contents = wxString::FromUTF8(buffer.str());
    return true;
}

TextFileReadResult ReadTextFileUtf8(const wxFileName& filePath, wxString& contents, std::size_t maximumBytes) {
    std::ifstream input(filePath.GetFullPath().fn_str(), std::ios::binary);
    if (!input) {
        return TextFileReadResult::IoError;
    }

    std::array<char, 8192> chunk;
    std::string bytes;
    bytes.reserve(std::min(maximumBytes, chunk.size()));
    while (input) {
        input.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        const auto count = static_cast<std::size_t>(input.gcount());
        if (count > maximumBytes - bytes.size()) {
            return TextFileReadResult::TooLarge;
        }
        bytes.append(chunk.data(), count);
    }
    if (input.bad() || !input.eof()) {
        return TextFileReadResult::IoError;
    }
    if (bytes.starts_with("\xEF\xBB\xBF")) {
        bytes.erase(0, 3);
    }
    if (bytes.find('\0') != std::string::npos) {
        return TextFileReadResult::NotUtf8Text;
    }

    wxString decoded = wxString::FromUTF8(bytes);
    const wxScopedCharBuffer encoded = decoded.utf8_str();
    if (encoded.length() != bytes.size() ||
        (!bytes.empty() && std::memcmp(encoded.data(), bytes.data(), bytes.size()) != 0)) {
        return TextFileReadResult::NotUtf8Text;
    }
    contents = std::move(decoded);
    return TextFileReadResult::Ok;
}

bool WriteFileUtf8(const wxFileName& filePath, const wxString& contents) {
    const wxScopedCharBuffer utf8 = contents.utf8_str();
    std::ofstream out(filePath.GetFullPath().fn_str(), std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write(utf8.data(), static_cast<std::streamsize>(utf8.length()));
    out.close();
    return static_cast<bool>(out);
}

bool IsWindowOrDescendant(const wxWindow* window, wxWindow* candidate) {
    return window != nullptr && candidate != nullptr && (candidate == window || window->IsDescendant(candidate));
}

bool ContainsFocus(const wxWindow* window) {
    return IsWindowOrDescendant(window, wxWindow::FindFocus());
}

TextSearchOptions GetTextSearchOptions(const wxFindDialogEvent& event) {
    const int flags = event.GetFlags();
    return {
        .backwards = (flags & wxFR_DOWN) == 0,
        .matchCase = (flags & wxFR_MATCHCASE) != 0,
        .wholeWord = (flags & wxFR_WHOLEWORD) != 0,
        .wrap = true,
    };
}

std::optional<std::pair<std::size_t, std::size_t>> FindTextMatch(const wxString& contents, const wxString& text,
                                                                 const TextSearchOptions& options, std::size_t start) {
    const std::size_t length = contents.length();
    const std::size_t needleLength = text.length();
    if (text.IsEmpty() || needleLength > length) {
        return std::nullopt;
    }

    const std::size_t offset = std::min(start, length);
    if (options.backwards && offset < needleLength) {
        return std::nullopt;
    }

    const auto isWordCharacter = [](wxUniChar character) { return character == '_' || wxIsalnum(character); };
    const auto matchesAt = [&](std::size_t position) {
        if (!contents.Mid(position, needleLength).IsSameAs(text, options.matchCase)) {
            return false;
        }
        if (options.wholeWord &&
            ((position > 0 && isWordCharacter(contents[position - 1])) ||
             (position + needleLength < length && isWordCharacter(contents[position + needleLength])))) {
            return false;
        }
        return true;
    };

    if (options.backwards) {
        for (std::size_t position = offset - needleLength;; --position) {
            if (matchesAt(position)) {
                return std::pair{position, position + needleLength};
            }
            if (position == 0) {
                break;
            }
        }
        return std::nullopt;
    }

    for (std::size_t position = offset; position + needleLength <= length; ++position) {
        if (matchesAt(position)) {
            return std::pair{position, position + needleLength};
        }
    }
    return std::nullopt;
}

namespace rottools::ui {

wxMenuItem* PrependCloseMenuItem(wxMenu& menu) {
    wxMenuItem* closeItem = menu.Prepend(wxID_ANY, _("Close"));
    const wxBitmap closeIcon = wxArtProvider::GetBitmap(wxART_CLOSE, wxART_MENU);
    if (closeIcon.IsOk()) {
        closeItem->SetBitmap(closeIcon);
    }
    return closeItem;
}

}  // namespace rottools::ui
