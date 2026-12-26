#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/wx.h>

#include <numeric>
#include <utility>
#include <vector>

#include "FileManagerClipboard.h"

namespace {

class FileManagerClipboardDemoFrame final : public wxFrame {
   public:
    FileManagerClipboardDemoFrame()
        : wxFrame(nullptr, wxID_ANY, "Test: FileManagerClipboard", wxDefaultPosition, wxSize(520, 220)) {
        auto* root = new wxBoxSizer(wxVERTICAL);
        auto* buttons = new wxBoxSizer(wxHORIZONTAL);

        auto* copyBtn = new wxButton(this, wxID_ANY, "Copy Sample Files");
        auto* cutBtn = new wxButton(this, wxID_ANY, "Cut Sample Files");
        auto* textBtn = new wxButton(this, wxID_ANY, "Put Plain Text");
        auto* clearBtn = new wxButton(this, wxID_ANY, "Clear");
        auto* inspectBtn = new wxButton(this, wxID_ANY, "Inspect");

        buttons->Add(copyBtn, 0, wxRIGHT, 4);
        buttons->Add(cutBtn, 0, wxRIGHT, 4);
        buttons->Add(textBtn, 0, wxRIGHT, 4);
        buttons->Add(clearBtn, 0, wxRIGHT, 4);
        buttons->Add(inspectBtn, 0);

        m_statusLabel = new wxStaticText(this, wxID_ANY, wxEmptyString);
        root->Add(buttons, 0, wxALL, 8);
        root->Add(m_statusLabel, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
        SetSizer(root);

        copyBtn->Bind(wxEVT_BUTTON, &FileManagerClipboardDemoFrame::HandleCopySample, this);
        cutBtn->Bind(wxEVT_BUTTON, &FileManagerClipboardDemoFrame::HandleCutSample, this);
        textBtn->Bind(wxEVT_BUTTON, &FileManagerClipboardDemoFrame::HandlePutPlainText, this);
        clearBtn->Bind(wxEVT_BUTTON, &FileManagerClipboardDemoFrame::HandleClear, this);
        inspectBtn->Bind(wxEVT_BUTTON, &FileManagerClipboardDemoFrame::HandleInspect, this);

        UpdateStatus();
    }

   private:
    wxStaticText* m_statusLabel = nullptr;

    [[nodiscard]] static std::vector<wxFileName> SampleFiles() {
        return {wxFileName("/tmp/sample-alpha.txt"), wxFileName::DirName("/tmp/sample-folder")};
    }

    void UpdateStatus() {
        const auto contents = FileManagerClipboard::GetFiles();
        if (!contents) {
            m_statusLabel->SetLabel("Clipboard has no active file-manager entries.");
            return;
        }
        const wxString op = (contents->operation == FileManagerClipboard::Operation::Cut) ? "Cut" : "Copy";
        wxString text = std::accumulate(
            contents->files.begin(), contents->files.end(),
            wxString::Format("Operation: %s (%zu item(s))\n", op.c_str(), contents->files.size()),
            [](wxString acc, const wxFileName& path) { return std::move(acc) + "  - " + path.GetFullPath() + "\n"; });
        m_statusLabel->SetLabel(text);
    }

    void HandleCopySample(wxCommandEvent&) {
        FileManagerClipboard::Set(SampleFiles(), FileManagerClipboard::Operation::Copy);
        UpdateStatus();
    }

    void HandleCutSample(wxCommandEvent&) {
        FileManagerClipboard::Set(SampleFiles(), FileManagerClipboard::Operation::Cut);
        UpdateStatus();
    }

    void HandlePutPlainText(wxCommandEvent&) {
        {
            wxClipboardLocker clipboard;
            if (!clipboard) {
                UpdateStatus();
                return;
            }
            wxTheClipboard->SetData(new wxTextDataObject("Plain text invalidates file clipboard"));
        }
        UpdateStatus();
    }

    void HandleClear(wxCommandEvent&) {
        FileManagerClipboard::KeepFiles({});
        UpdateStatus();
    }

    void HandleInspect(wxCommandEvent&) {
        UpdateStatus();
    }
};

class FileManagerClipboardApp final : public wxApp {
   public:
    bool OnInit() override {
        auto* frame = new FileManagerClipboardDemoFrame();
        frame->Show(true);
        return true;
    }
};

}  // namespace

wxIMPLEMENT_APP(FileManagerClipboardApp);
