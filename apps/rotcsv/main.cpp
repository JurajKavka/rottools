#include <wx/filename.h>
#include <wx/wx.h>

#include "AsyncFileManager.h"
#include "MainFrame.h"

class RotcsvApp final : public wxApp {
   public:
    bool OnInit() override;
#ifdef __WXOSX__
    void MacOpenFiles(const wxArrayString& fileNames) override;
#endif

   private:
    AsyncFileManager::Manager m_fileManager;
};

wxIMPLEMENT_APP(RotcsvApp);

bool RotcsvApp::OnInit() {
    SetAppName("rotcsv-rottools");
    SetVendorName("Juraj Kavka");

#ifdef __WXOSX__
    OSXEnableAutomaticTabbing(false);
#endif

    auto* frame = new MainFrame(nullptr, m_fileManager);
    frame->Show(true);

    if (argc > 1) {
        frame->HandleOpenFile(wxFileName(argv[1]));
    }

    return true;
}

#ifdef __WXOSX__
void RotcsvApp::MacOpenFiles(const wxArrayString& fileNames) {
    if (fileNames.IsEmpty()) {
        return;
    }

    MainFrame* frame = nullptr;
    for (auto* window : wxTopLevelWindows) {
        auto* candidate = dynamic_cast<MainFrame*>(window);
        if (candidate != nullptr && (frame == nullptr || candidate->IsActive())) {
            frame = candidate;
        }
    }
    if (frame == nullptr) {
        frame = new MainFrame(nullptr, m_fileManager);
        frame->Show(true);
    }
    frame->HandleOpenFile(wxFileName(fileNames[0]));
}
#endif
