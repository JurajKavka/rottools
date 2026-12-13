#include <wx/filename.h>
#include <wx/wx.h>

#include "MainFrame.h"

class RotfmApp final : public wxApp {
   public:
    bool OnInit() override;
#ifdef __WXOSX__
    void MacOpenFiles(const wxArrayString& fileNames) override;
#endif
};

wxIMPLEMENT_APP(RotfmApp);

namespace {

wxFileName ResolveArgDirectory(const wxString& arg) {
    const wxFileName candidate(arg);
    if (candidate.DirExists()) {
        return wxFileName::DirName(candidate.GetFullPath());
    }
    if (candidate.FileExists()) {
        return wxFileName::DirName(candidate.GetPath());
    }
    return {};
}

}  // namespace

bool RotfmApp::OnInit() {
    SetAppName("rotfm-rottools");
    SetVendorName("Juraj Kavka");

#ifdef __WXOSX__
    OSXEnableAutomaticTabbing(false);
#endif
    MainFrame::ApplyConfiguredAppearance();

    wxFileName initialLeft;
    wxFileName initialRight;
    if (argc > 1) {
        initialLeft = ResolveArgDirectory(argv[1]);
    }
    if (argc > 2) {
        initialRight = ResolveArgDirectory(argv[2]);
    }

    auto* frame = new MainFrame(nullptr, initialLeft, initialRight);
    frame->Show(true);
    return true;
}

#ifdef __WXOSX__
void RotfmApp::MacOpenFiles(const wxArrayString& fileNames) {
    if (fileNames.IsEmpty()) {
        return;
    }
    MainFrame* frame = nullptr;
    for (wxWindow* window : wxTopLevelWindows) {
        auto* candidate = dynamic_cast<MainFrame*>(window);
        if (candidate != nullptr && (frame == nullptr || candidate->IsActive())) {
            frame = candidate;
        }
    }
    if (frame == nullptr) {
        frame = new MainFrame(nullptr);
        frame->Show(true);
    }
    frame->OpenPathInActivePane(wxFileName(fileNames[0]));
}
#endif
