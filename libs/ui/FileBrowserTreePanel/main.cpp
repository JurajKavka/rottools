#include <wx/msgdlg.h>
#include <wx/stockitem.h>
#include <wx/textdlg.h>
#include <wx/wx.h>

#include <functional>
#include <optional>
#include <vector>

#include "FileBrowserTreePanel.h"

class FileBrowserTreePanelFrame : public wxFrame {
   public:
    FileBrowserTreePanelFrame()
        : wxFrame(nullptr, wxID_ANY, "Test: File Browser", wxDefaultPosition, wxSize(400, 600)) {
        auto* treePanel = new FileBrowserTreePanel(
            this, {.selectNewFileName = std::bind_front(&FileBrowserTreePanelFrame::HandleSelectNewFileName, this),
                   .onCreateFileError = std::bind_front(&FileBrowserTreePanelFrame::HandleCreateFileError, this),
                   .selectNewFolderName = std::bind_front(&FileBrowserTreePanelFrame::HandleSelectNewFolderName, this),
                   .onCreateFolderError = std::bind_front(&FileBrowserTreePanelFrame::HandleCreateFolderError, this),
                   .onConfirmMoveToTrash = std::bind_front(&FileBrowserTreePanelFrame::HandleConfirmMoveToTrash, this),
                   .onConfirmPermanentlyDelete =
                       std::bind_front(&FileBrowserTreePanelFrame::HandleConfirmPermanentlyDelete, this),
                   .onDeleteError = std::bind_front(&FileBrowserTreePanelFrame::HandleDeleteError, this),
                   .onMoveError = std::bind_front(&FileBrowserTreePanelFrame::HandleMoveError, this),
                   .onCopyError = std::bind_front(&FileBrowserTreePanelFrame::HandleCopyError, this),
                   .onConfirmOverwrite = std::bind_front(&FileBrowserTreePanelFrame::HandleConfirmOverwrite, this),
                   .onRenameError = std::bind_front(&FileBrowserTreePanelFrame::HandleRenameError, this)});

        auto* frameSizer = new wxBoxSizer(wxVERTICAL);
        frameSizer->Add(treePanel, 1, wxEXPAND);
        SetSizer(frameSizer);

        wxFileName homeDirectory;
        homeDirectory.AssignHomeDir();
        treePanel->ListDir(homeDirectory);
    }

   private:
    std::optional<wxString> HandleSelectNewFileName(const std::optional<wxString>& previousName) {
        wxTextEntryDialog dialog(this, _("Name for the new file:"), _("New File"),
                                 previousName.value_or(_("New File.txt")));
        if (dialog.ShowModal() != wxID_OK) {
            return std::nullopt;
        }
        return dialog.GetValue();
    }

    std::optional<wxString> HandleSelectNewFolderName(const std::optional<wxString>& previousName) {
        wxTextEntryDialog dialog(this, _("Name for the new folder:"), _("New Folder"),
                                 previousName.value_or(_("New Folder")));
        if (dialog.ShowModal() != wxID_OK) {
            return std::nullopt;
        }
        return dialog.GetValue();
    }

    void HandleCreateFileError(const FileBrowserTreePanel::CreateFileError& error) {
        const wxString detail = wxString::FromUTF8(error.error.message().c_str());
        const wxString message =
            wxString::Format(_("Could not create file \"%s\": %s"), error.name.c_str(), detail.c_str());
        wxMessageBox(message, _("New File"), wxOK | wxICON_ERROR, this);
    }

    void HandleCreateFolderError(const FileBrowserTreePanel::CreateFolderError& error) {
        const wxString detail = wxString::FromUTF8(error.error.message().c_str());
        const wxString message =
            wxString::Format(_("Could not create folder \"%s\": %s"), error.name.c_str(), detail.c_str());
        wxMessageBox(message, _("New Folder"), wxOK | wxICON_ERROR, this);
    }

    bool HandleConfirmMoveToTrash(const std::vector<FileBrowserTreePanel::DeletePrompt>& paths) {
        const wxString trashName = FileBrowserTreePanel::GetTrashName();
        wxString message;
        if (paths.size() == 1) {
            const auto& path = paths.front();
            const wxString name = path.isDirectory ? GetLastDirectoryName(path.path) : path.path.GetFullName();
            message = wxString::Format(_("Move \"%s\" to %s?"), name.c_str(), trashName.c_str());
        } else {
            message = wxString::Format(_("Move %zu selected items to %s?"), paths.size(), trashName.c_str());
        }
        const wxString action = wxString::Format(_("Move to %s"), trashName.c_str());
        wxMessageDialog dialog(this, message, action, wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_WARNING);
        dialog.SetOKCancelLabels(action, wxGetStockLabel(wxID_CANCEL));
        return dialog.ShowModal() == wxID_OK;
    }

    bool HandleConfirmPermanentlyDelete(const std::vector<FileBrowserTreePanel::DeletePrompt>& paths) {
        wxString message;
        if (paths.size() == 1) {
            const auto& path = paths.front();
            const wxString name = path.isDirectory ? GetLastDirectoryName(path.path) : path.path.GetFullName();
            message =
                path.isDirectory
                    ? wxString::Format(_("Permanently delete the folder \"%s\" and all its contents?"), name.c_str())
                    : wxString::Format(_("Permanently delete the file \"%s\"?"), name.c_str());
            message += _("\n\nThis action cannot be undone.");
        } else {
            message = wxString::Format(_("Permanently delete %zu selected items and all folder contents?"
                                         "\n\nThis action cannot be undone."),
                                       paths.size());
        }
        const wxString action = _("Delete Permanently");
        wxMessageDialog dialog(this, message, action, wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxICON_WARNING);
        dialog.SetOKCancelLabels(action, wxGetStockLabel(wxID_CANCEL));
        return dialog.ShowModal() == wxID_OK;
    }

    void HandleMoveError(const std::vector<FileBrowserTreePanel::MoveError>& errors) {
        wxString message = _("Could not move the following items:") + "\n\n";
        for (const auto& error : errors) {
            const wxString detail = wxString::FromUTF8(error.error.message().c_str());
            message += wxString::Format("%s: %s\n", error.path.GetFullPath().c_str(), detail.c_str());
        }
        wxMessageBox(message, _("Move Files"), wxOK | wxICON_ERROR, this);
    }

    void HandleCopyError(const std::vector<FileBrowserTreePanel::CopyError>& errors) {
        wxString message = _("Could not copy the following items:") + "\n\n";
        for (const auto& error : errors) {
            const wxString detail = wxString::FromUTF8(error.error.message().c_str());
            message += wxString::Format("%s: %s\n", error.path.GetFullPath().c_str(), detail.c_str());
        }
        wxMessageBox(message, _("Copy Files"), wxOK | wxICON_ERROR, this);
    }

    void HandleRenameError(const FileBrowserTreePanel::RenameError& error) {
        const wxString detail = wxString::FromUTF8(error.error.message().c_str());
        const wxString message = wxString::Format(_("Could not rename \"%s\" to \"%s\": %s"), error.oldName.c_str(),
                                                  error.newName.c_str(), detail.c_str());
        wxMessageBox(message, _("Rename"), wxOK | wxICON_ERROR, this);
    }

    bool HandleConfirmOverwrite(const FileBrowserTreePanel::OverwritePrompt& prompt) {
        const wxString message =
            wxString::Format(_("A file already exists at:\n%s\n\nReplace it with:\n%s?"),
                             prompt.destination.GetFullPath().c_str(), prompt.source.GetFullPath().c_str());
        wxMessageDialog dialog(this, message, _("Replace File"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
        dialog.SetYesNoLabels(_("Replace"), _("Skip"));
        return dialog.ShowModal() == wxID_YES;
    }

    void HandleDeleteError(const std::vector<FileBrowserTreePanel::DeleteError>& errors,
                           FileBrowserTreePanel::DeleteMode mode) {
        const bool trash = mode == FileBrowserTreePanel::DeleteMode::Trash;
        const wxString trashName = FileBrowserTreePanel::GetTrashName();
        wxString message;
        if (errors.size() == 1) {
            const auto& error = errors.front();
            const wxString name = error.isDirectory ? GetLastDirectoryName(error.path) : error.path.GetFullName();
            const wxString detail = wxString::FromUTF8(error.error.message().c_str());
            message = trash
                          ? wxString::Format(_("Could not move \"%s\" to %s: %s"), name.c_str(), trashName.c_str(),
                                             detail.c_str())
                          : wxString::Format(_("Could not completely delete \"%s\": %s"), name.c_str(), detail.c_str());
        } else {
            message = trash ? wxString::Format(_("Could not move %zu items to %s:"), errors.size(), trashName.c_str())
                            : wxString::Format(_("Could not completely delete %zu items:"), errors.size());
            for (const auto& error : errors) {
                const wxString name = error.isDirectory ? GetLastDirectoryName(error.path) : error.path.GetFullName();
                const wxString detail = wxString::FromUTF8(error.error.message().c_str());
                message += wxString::Format("\n%s: %s", name.c_str(), detail.c_str());
            }
        }
        const wxString title = trash ? wxString::Format(_("Move to %s"), trashName.c_str()) : _("Delete");
        wxMessageBox(message, title, wxOK | wxICON_ERROR, this);
    }
};

class FileBrowserTreePanelApp : public wxApp {
   public:
    bool OnInit() override {
        auto* mainFrame = new FileBrowserTreePanelFrame;
        mainFrame->Show();
        return true;
    }
};

wxIMPLEMENT_APP(FileBrowserTreePanelApp);
