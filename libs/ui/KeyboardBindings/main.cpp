#include "KeyboardBindings.h"

#include <wx/app.h>
#include <wx/frame.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

using rottools::ui::KeyboardBindings;
using rottools::ui::KeyboardOperation;

class KeyboardBindingsFrame : public wxFrame {
   public:
    KeyboardBindingsFrame()
        : wxFrame(nullptr, wxID_ANY, "Keyboard bindings demo"),
          m_firstControl(new wxTextCtrl(this, wxID_ANY, "First control")),
          m_secondControl(new wxTextCtrl(this, wxID_ANY, "Second control")),
          m_status(new wxStaticText(this, wxID_ANY, "Focus a control and press the rename shortcut.")),
          m_firstBindings(*m_firstControl),
          m_secondBindings(*m_secondControl) {
        auto* layout = new wxBoxSizer(wxVERTICAL);
        layout->Add(new wxStaticText(this, wxID_ANY, "Rename: Return on macOS, F2 elsewhere"), 0, wxALL, 8);
        auto* controls = new wxBoxSizer(wxHORIZONTAL);
        controls->Add(m_firstControl, 1, wxALL | wxEXPAND, 8);
        controls->Add(m_secondControl, 1, wxALL | wxEXPAND, 8);
        controls->Add(new wxTextCtrl(this, wxID_ANY, "Unregistered control"), 1, wxALL | wxEXPAND, 8);
        layout->Add(controls, 0, wxEXPAND);
        layout->Add(m_status, 0, wxALL, 8);
        SetSizerAndFit(layout);

        const int firstId = m_firstBindings.RegisterEvent(KeyboardOperation::RenameFile);
        const int secondId = m_secondBindings.RegisterEvent(KeyboardOperation::RenameFile);
        m_firstControl->Bind(wxEVT_MENU, &KeyboardBindingsFrame::HandleFirstRename, this, firstId);
        m_secondControl->Bind(wxEVT_MENU, &KeyboardBindingsFrame::HandleSecondRename, this, secondId);
    }

   private:
    void HandleFirstRename(wxCommandEvent&) { m_status->SetLabel("First control received RenameFile"); }
    void HandleSecondRename(wxCommandEvent&) { m_status->SetLabel("Second control received RenameFile"); }

    wxTextCtrl* m_firstControl;
    wxTextCtrl* m_secondControl;
    wxStaticText* m_status;
    KeyboardBindings m_firstBindings;
    KeyboardBindings m_secondBindings;
};

class KeyboardBindingsApp : public wxApp {
   public:
    bool OnInit() override {
        (new KeyboardBindingsFrame())->Show();
        return true;
    }
};

wxIMPLEMENT_APP(KeyboardBindingsApp);
