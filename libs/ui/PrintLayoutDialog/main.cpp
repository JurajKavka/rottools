#include <wx/wx.h>

#include <iostream>

#include "PrintLayoutDialog.h"

namespace {
bool Check(bool condition, const char* description) {
    if (!condition) {
        std::cerr << "FAIL: " << description << '\n';
    }
    return condition;
}

bool RunSelfTests() {
    const PrintLayoutValues defaults{};
    PrintLayoutDialog defaultDialog(nullptr, defaults, PrintLayoutDialog::Mode::PrintOnce);
    bool passed = Check(defaultDialog.GetLayout() == defaults, "default layout preserves initial values");
    passed = Check(!defaultDialog.IsCustomPresetSelected(), "default layout matches Standard preset") && passed;

    const PrintLayoutValues tiny{
        .fontSizePt = 7, .topMarginMm = 12, .bottomMarginMm = 12, .leftMarginMm = 14, .rightMarginMm = 14};
    defaultDialog.SetLayout(tiny);
    passed = Check(defaultDialog.GetLayout() == tiny && !defaultDialog.IsCustomPresetSelected(),
                   "Extra Compact preset values select matching preset") &&
             passed;

    const PrintLayoutValues custom{
        .fontSizePt = 6, .topMarginMm = 15, .bottomMarginMm = 18, .leftMarginMm = 22, .rightMarginMm = 16};
    defaultDialog.SetLayout(custom);
    passed = Check(defaultDialog.GetLayout() == custom && defaultDialog.IsCustomPresetSelected(),
                   "custom font size and asymmetric margins select Custom preset") &&
             passed;

    defaultDialog.SetLayout(
        {.fontSizePt = 3, .topMarginMm = -5, .bottomMarginMm = 90, .leftMarginMm = 10, .rightMarginMm = 10});
    const PrintLayoutValues clamped = defaultDialog.GetLayout();
    passed = Check(clamped.fontSizePt == PrintLayoutDialog::kMinFontSizePt &&
                       clamped.topMarginMm == PrintLayoutDialog::kMinMarginMm &&
                       clamped.bottomMarginMm == PrintLayoutDialog::kMaxMarginMm,
                   "out-of-range values are clamped to supported bounds") &&
             passed;

    defaultDialog.ResetToDefaults();
    passed = Check(defaultDialog.GetLayout() == defaults && !defaultDialog.IsCustomPresetSelected(),
                   "ResetToDefaults restores Standard preset") &&
             passed;

    return passed;
}
}  // namespace

class PrintLayoutDialogApp final : public wxApp {
   public:
    bool OnInit() override;
    int OnRun() override;

   private:
    bool m_selfTest = false;
    int m_testExitCode = 0;
};

wxIMPLEMENT_APP(PrintLayoutDialogApp);

bool PrintLayoutDialogApp::OnInit() {
    m_selfTest = argc > 1 && wxString(argv[1]) == "--self-test";
    if (m_selfTest) {
        return true;
    }

    auto* frame = new wxFrame(nullptr, wxID_ANY, "Test: Print Layout Dialog", wxDefaultPosition, wxSize(420, 180));
    auto* printButton = new wxButton(frame, wxID_ANY, "Open Print Once...");
    auto* settingsButton = new wxButton(frame, wxID_ANY, "Open Default Settings...");
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->AddStretchSpacer();
    sizer->Add(printButton, 0, wxALIGN_CENTER | wxALL, frame->FromDIP(6));
    sizer->Add(settingsButton, 0, wxALIGN_CENTER | wxALL, frame->FromDIP(6));
    sizer->AddStretchSpacer();
    frame->SetSizer(sizer);

    PrintLayoutValues savedSettings{};
    printButton->Bind(wxEVT_BUTTON, [frame, &savedSettings](wxCommandEvent&) {
        PrintLayoutDialog dialog(frame, savedSettings, PrintLayoutDialog::Mode::PrintOnce);
        if (dialog.ShowModal() == wxID_OK) {
            const PrintLayoutValues chosen = dialog.GetLayout();
            std::cout << "Print once: " << chosen.fontSizePt << "pt, margins " << chosen.topMarginMm << "/"
                      << chosen.rightMarginMm << "/" << chosen.bottomMarginMm << "/" << chosen.leftMarginMm << " mm\n";
        }
    });
    settingsButton->Bind(wxEVT_BUTTON, [frame, &savedSettings](wxCommandEvent&) {
        PrintLayoutDialog dialog(frame, savedSettings, PrintLayoutDialog::Mode::DefaultSettings);
        if (dialog.ShowModal() == wxID_OK) {
            savedSettings = dialog.GetLayout();
        }
    });

    frame->Show();
    return true;
}

int PrintLayoutDialogApp::OnRun() {
    if (m_selfTest) {
        m_testExitCode = RunSelfTests() ? 0 : 1;
        std::cout << (m_testExitCode == 0 ? "PrintLayoutDialog checks passed\n" : "PrintLayoutDialog checks failed\n");
        return m_testExitCode;
    }
    return wxApp::OnRun();
}
