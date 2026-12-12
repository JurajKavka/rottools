#include <wx/msgdlg.h>
#include <wx/stockitem.h>
#include <wx/textdlg.h>
#include <wx/wx.h>

#include <functional>
#include <optional>
#include <vector>

#include "FileManagerTreePanel.h"

namespace {

class FileManagerTreeFrame final : public wxFrame {
   public:
    FileManagerTreeFrame()
        : wxFrame(nullptr, wxID_ANY, "Test: FileManagerTreePanel", wxDefaultPosition, wxSize(600, 620)) {
        auto* sizer = new wxBoxSizer(wxVERTICAL);

        auto* bar = new wxBoxSizer(wxHORIZONTAL);
        auto* treeBtn = new wxButton(this, wxID_ANY, "Tree");
        auto* listBtn = new wxButton(this, wxID_ANY, "List");
        m_statusText = new wxStaticText(this, wxID_ANY, wxEmptyString);
        bar->Add(treeBtn, 0, wxRIGHT, 4);
        bar->Add(listBtn, 0, wxRIGHT, 8);
        bar->Add(m_statusText, 1, wxALIGN_CENTER_VERTICAL);
        sizer->Add(bar, 0, wxEXPAND | wxALL, 6);

        m_panel = new FileManagerTreePanel(
            this, {.onFileOpened =
                       [this](const wxFileName& path) { m_statusText->SetLabel("Opened: " + path.GetFullPath()); },
                   .onDirectoryChanged =
                       [this](const wxFileName& dir) { m_statusText->SetLabel("Dir: " + dir.GetFullPath()); },
                   .selectNewFolderName = std::bind_front(&FileManagerTreeFrame::HandleSelectNewFolderName, this),
                   .onConfirmMoveToTrash = std::bind_front(&FileManagerTreeFrame::HandleConfirmMoveToTrash, this),
                   .onConfirmPermanentlyDelete =
                       std::bind_front(&FileManagerTreeFrame::HandleConfirmPermanentlyDelete, this)});

        sizer->Add(m_panel, 1, wxEXPAND);
        SetSizer(sizer);

        treeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_panel->SetLayoutMode(FileTreeViewPanel::LayoutMode::Tree);
            m_panel->ReloadCurrentDir();
        });
        listBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_panel->SetLayoutMode(FileTreeViewPanel::LayoutMode::FlatList);
            m_panel->ReloadCurrentDir();
        });

        wxFileName homeDir;
        homeDir.AssignHomeDir();
        m_panel->ListDir(homeDir);
    }

   private:
    FileManagerTreePanel* m_panel = nullptr;
    wxStaticText* m_statusText = nullptr;

    std::optional<wxString> HandleSelectNewFolderName(const std::optional<wxString>& previousName) {
        wxTextEntryDialog dialog(this, _("Name for the new folder:"), _("New Folder"),
                                 previousName.value_or(_("New Folder")));
        if (dialog.ShowModal() != wxID_OK) {
            return std::nullopt;
        }
        return dialog.GetValue();
    }

    bool HandleConfirmMoveToTrash(const std::vector<FileManagerTreePanel::DeletePrompt>& paths) {
        wxMessageDialog dialog(this, wxString::Format(_("Move %zu item(s) to Trash?"), paths.size()),
                               FileManagerTreePanel::GetTrashName(), wxOK | wxCANCEL | wxICON_WARNING);
        return dialog.ShowModal() == wxID_OK;
    }

    bool HandleConfirmPermanentlyDelete(const std::vector<FileManagerTreePanel::DeletePrompt>& paths) {
        wxMessageDialog dialog(this, wxString::Format(_("Permanently delete %zu item(s)?"), paths.size()),
                               _("Delete Permanently"), wxOK | wxCANCEL | wxICON_WARNING);
        return dialog.ShowModal() == wxID_OK;
    }
};

class FileManagerTreeApp final : public wxApp {
   public:
    bool OnInit() override {
        auto* frame = new FileManagerTreeFrame();
        frame->Show(true);
        return true;
    }
};

}  // namespace

wxIMPLEMENT_APP(FileManagerTreeApp);
