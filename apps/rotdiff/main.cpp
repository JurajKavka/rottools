#include <wx/filename.h>
#include <wx/wx.h>

#include "MainFrame.h"

class RotdiffApp final : public wxApp {
   public:
    bool OnInit() override;
};

wxIMPLEMENT_APP(RotdiffApp);

bool RotdiffApp::OnInit() {
    SetAppName("rotdiff-rottools");
    SetVendorName("Juraj Kavka");

#ifdef __WXOSX__
    OSXEnableAutomaticTabbing(false);
#endif
    MainFrame::ApplyConfiguredAppearance();

    wxFileName initialDir = wxFileName::DirName(wxGetCwd());
    if (argc > 1) {
        const wxFileName argPath(argv[1]);
        if (argPath.DirExists()) {
            initialDir = wxFileName::DirName(argPath.GetFullPath());
        } else if (argPath.FileExists()) {
            initialDir = wxFileName::DirName(argPath.GetPath());
        }
    }

    auto* frame = new MainFrame(nullptr, initialDir);
    frame->Show(true);
    return true;
}
