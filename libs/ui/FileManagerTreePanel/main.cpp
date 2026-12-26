#include <wx/checkbox.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textdlg.h>
#include <wx/wx.h>

#include <functional>
#include <optional>
#include <vector>

#include "AsyncFileManager.h"
#include "FileManagerTreePanel.h"

namespace {

class FileManagerTreeFrame final : public wxFrame {
   public:
    explicit FileManagerTreeFrame(AsyncFileManager::Manager& fileManager)
        : wxFrame(nullptr, wxID_ANY, "Test: FileManagerTreePanel", wxDefaultPosition, wxSize(760, 620)),
          m_fileManager(fileManager) {
        m_sizer = new wxBoxSizer(wxVERTICAL);

        auto* bar = new wxBoxSizer(wxHORIZONTAL);
        auto* listBtn = new wxButton(this, wxID_ANY, "List");
        auto* treeBtn = new wxButton(this, wxID_ANY, "Tree");
        auto* reloadBtn = new wxButton(this, wxID_ANY, "Reload");
        auto* homeBtn = new wxButton(this, wxID_ANY, "Home");
        auto* showDetailsCheck = new wxCheckBox(this, wxID_ANY, "Show details");
        m_windowsKeysCheck = new wxCheckBox(this, wxID_ANY, "Windows shortcuts (F2)");
        bar->Add(listBtn, 0, wxRIGHT, 4);
        bar->Add(treeBtn, 0, wxRIGHT, 4);
        bar->Add(reloadBtn, 0, wxRIGHT, 4);
        bar->Add(homeBtn, 0, wxRIGHT, 8);
        bar->Add(showDetailsCheck, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
        bar->Add(m_windowsKeysCheck, 0, wxALIGN_CENTER_VERTICAL);
        m_sizer->Add(bar, 0, wxEXPAND | wxALL, 6);

        m_statusText = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_sizer->Add(m_statusText, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

        m_panel = CreateFileManagerPanel(FileManagerTreePanel::ViewMode::FlatList, false);
        m_sizer->Add(m_panel, 1, wxEXPAND);
        SetSizer(m_sizer);

        listBtn->Bind(wxEVT_BUTTON, &FileManagerTreeFrame::HandleListMode, this);
        treeBtn->Bind(wxEVT_BUTTON, &FileManagerTreeFrame::HandleTreeMode, this);
        reloadBtn->Bind(wxEVT_BUTTON, &FileManagerTreeFrame::HandleReload, this);
        homeBtn->Bind(wxEVT_BUTTON, &FileManagerTreeFrame::HandleHomeButton, this);
        showDetailsCheck->Bind(wxEVT_CHECKBOX, &FileManagerTreeFrame::HandleShowDetailsToggle, this);
        m_windowsKeysCheck->Bind(wxEVT_CHECKBOX, &FileManagerTreeFrame::HandleKeyboardLayoutToggle, this);

        HandleGoHome();
    }

   private:
    AsyncFileManager::Manager& m_fileManager;
    wxBoxSizer* m_sizer = nullptr;
    wxCheckBox* m_windowsKeysCheck = nullptr;
    FileManagerTreePanel* m_panel = nullptr;
    wxStaticText* m_statusText = nullptr;

    FileManagerTreePanel* CreateFileManagerPanel(FileManagerTreePanel::ViewMode viewMode, bool showDetails) {
        return new FileManagerTreePanel(
            this, m_fileManager,
            {.onFileOpened = std::bind_front(&FileManagerTreeFrame::HandleFileOpened, this),
             .onDirectoryChanged = std::bind_front(&FileManagerTreeFrame::HandleDirectoryChanged, this),
             .onDirectoryListError = std::bind_front(&FileManagerTreeFrame::HandleDirectoryListError, this),
             .onHomeRequested = std::bind_front(&FileManagerTreeFrame::HandleGoHome, this),
             .selectNewFileName = std::bind_front(&FileManagerTreeFrame::HandleSelectNewFileName, this),
             .onCreateFileError = std::bind_front(&FileManagerTreeFrame::HandleCreateFileError, this),
             .selectNewFolderName = std::bind_front(&FileManagerTreeFrame::HandleSelectNewFolderName, this),
             .onCreateFolderError = std::bind_front(&FileManagerTreeFrame::HandleCreateFolderError, this),
             .onConfirmMoveToTrash = std::bind_front(&FileManagerTreeFrame::HandleConfirmMoveToTrash, this),
             .onConfirmPermanentlyDelete = std::bind_front(&FileManagerTreeFrame::HandleConfirmPermanentlyDelete, this),
             .onDeleteError = std::bind_front(&FileManagerTreeFrame::HandleDeleteError, this),
             .onMoveError = std::bind_front(&FileManagerTreeFrame::HandleMoveError, this),
             .onCopyError = std::bind_front(&FileManagerTreeFrame::HandleCopyError, this),
             .onConfirmOverwrite = std::bind_front(&FileManagerTreeFrame::HandleConfirmOverwrite, this),
             .onRenameError = std::bind_front(&FileManagerTreeFrame::HandleRenameError, this),
             .onJobProgress = std::bind_front(&FileManagerTreeFrame::HandleJobProgress, this)},
            {{_("All files"), {FileManagerTreePanel::kFilterAllFiles}},
             {_("Markdown files"), {"md", "markdown"}},
             {_("Text files"), {"txt", "md", "csv"}}},
            {.viewMode = viewMode, .showMetadataColumns = showDetails});
    }

    void ApplyKeyboardLayout() {
        const auto layout = m_windowsKeysCheck->IsChecked() ? FileBrowserKeyboardLayout::LinuxStyle
                                                            : FileBrowserKeyboardLayout::MacOsStyle;
        m_panel->SetKeyboardLayout(layout);
    }

    void HandleListMode(wxCommandEvent&) {
        m_panel->SetViewMode(FileManagerTreePanel::ViewMode::FlatList);
    }

    void HandleTreeMode(wxCommandEvent&) {
        m_panel->SetViewMode(FileManagerTreePanel::ViewMode::Tree);
    }

    void HandleReload(wxCommandEvent&) {
        m_panel->ReloadCurrentDir();
    }

    void HandleHomeButton(wxCommandEvent&) {
        HandleGoHome();
    }

    void HandleShowDetailsToggle(wxCommandEvent& event) {
        const wxFileName currentDir = m_panel->GetCurrentDirectory();
        const FileManagerTreePanel::ViewMode viewMode = m_panel->GetViewMode();

        FileManagerTreePanel* oldPanel = m_panel;
        m_panel = CreateFileManagerPanel(viewMode, event.IsChecked());
        ApplyKeyboardLayout();

        m_sizer->Replace(oldPanel, m_panel);
        oldPanel->Hide();
        oldPanel->Destroy();
        Layout();

        if (currentDir.IsOk() && currentDir.DirExists()) {
            m_panel->ListDir(currentDir);
        } else {
            HandleGoHome();
        }
    }

    void HandleKeyboardLayoutToggle(wxCommandEvent&) {
        ApplyKeyboardLayout();
    }

    void HandleGoHome() {
        wxFileName homeDir;
        homeDir.AssignHomeDir();
        m_panel->ListDir(homeDir);
    }

    void HandleFileOpened(const wxFileName& path) {
        m_statusText->SetLabel("Opened: " + path.GetFullPath());
    }

    void HandleDirectoryChanged(const wxFileName& dir) {
        m_statusText->SetLabel("Dir: " + dir.GetFullPath());
    }

    void HandleDirectoryListError(const FileManagerTreePanel::DirectoryListError& error) {
        wxMessageBox(wxString::Format(_("Could not open directory '%s': %s"), error.directory.GetFullPath().c_str(),
                                      wxString::FromUTF8(error.error.message()).c_str()),
                     _("Open Directory"), wxOK | wxICON_ERROR, this);
    }

    void HandleJobProgress(const AsyncFileManager::TransferProgress& progress) {
        if (progress.totalItems > 0) {
            m_statusText->SetLabel(
                wxString::Format("Transfer: %zu/%zu item(s)", progress.itemsCompleted, progress.totalItems));
        }
    }

    std::optional<wxString> HandleSelectNewFileName(const std::optional<wxString>& previousName) {
        wxTextEntryDialog dialog(this, _("Name for the new file:"), _("New File"),
                                 previousName.value_or(_("Untitled.txt")));
        if (dialog.ShowModal() != wxID_OK) {
            return std::nullopt;
        }
        return dialog.GetValue();
    }

    void HandleCreateFileError(const FileManagerTreePanel::CreateFileError& error) {
        wxMessageBox(wxString::Format(_("Could not create '%s': %s"), error.name.c_str(),
                                      wxString::FromUTF8(error.error.message()).c_str()),
                     _("New File"), wxOK | wxICON_ERROR, this);
    }

    std::optional<wxString> HandleSelectNewFolderName(const std::optional<wxString>& previousName) {
        wxTextEntryDialog dialog(this, _("Name for the new folder:"), _("New Folder"),
                                 previousName.value_or(_("New Folder")));
        if (dialog.ShowModal() != wxID_OK) {
            return std::nullopt;
        }
        return dialog.GetValue();
    }

    void HandleCreateFolderError(const FileManagerTreePanel::CreateFolderError& error) {
        wxMessageBox(wxString::Format(_("Could not create folder '%s': %s"), error.name.c_str(),
                                      wxString::FromUTF8(error.error.message()).c_str()),
                     _("New Folder"), wxOK | wxICON_ERROR, this);
    }

    bool HandleConfirmMoveToTrash(const std::vector<FileManagerTreePanel::DeletePrompt>& paths) {
        wxMessageDialog dialog(
            this,
            wxString::Format(_("Move %zu item(s) to %s?"), paths.size(), FileManagerTreePanel::GetTrashName().c_str()),
            FileManagerTreePanel::GetTrashName(), wxOK | wxCANCEL | wxICON_WARNING);
        return dialog.ShowModal() == wxID_OK;
    }

    bool HandleConfirmPermanentlyDelete(const std::vector<FileManagerTreePanel::DeletePrompt>& paths) {
        wxMessageDialog dialog(this, wxString::Format(_("Permanently delete %zu item(s)?"), paths.size()),
                               _("Delete Permanently"), wxOK | wxCANCEL | wxICON_WARNING);
        return dialog.ShowModal() == wxID_OK;
    }

    void HandleDeleteError(const std::vector<FileManagerTreePanel::DeleteError>& errors,
                           FileManagerTreePanel::DeleteMode mode) {
        const wxString title = (mode == FileManagerTreePanel::DeleteMode::Trash) ? FileManagerTreePanel::GetTrashName()
                                                                                 : _("Delete Permanently");
        wxMessageBox(wxString::Format(_("Failed to remove %zu item(s)."), errors.size()), title, wxOK | wxICON_ERROR,
                     this);
    }

    void HandleMoveError(const std::vector<FileManagerTreePanel::MoveError>& errors) {
        wxMessageBox(wxString::Format(_("Failed to move %zu item(s)."), errors.size()), _("Move"), wxOK | wxICON_ERROR,
                     this);
    }

    void HandleCopyError(const std::vector<FileManagerTreePanel::CopyError>& errors) {
        wxMessageBox(wxString::Format(_("Failed to copy %zu item(s)."), errors.size()), _("Copy"), wxOK | wxICON_ERROR,
                     this);
    }

    bool HandleConfirmOverwrite(const FileManagerTreePanel::OverwritePrompt& prompt) {
        wxMessageDialog dialog(
            this, wxString::Format(_("Replace existing file '%s'?"), prompt.destination.GetFullName().c_str()),
            _("Confirm Overwrite"), wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
        return dialog.ShowModal() == wxID_YES;
    }

    void HandleRenameError(const FileManagerTreePanel::RenameError& error) {
        wxMessageBox(wxString::Format(_("Could not rename '%s' to '%s': %s"), error.oldName.c_str(),
                                      error.newName.c_str(), wxString::FromUTF8(error.error.message()).c_str()),
                     _("Rename"), wxOK | wxICON_ERROR, this);
    }
};

class FileManagerTreeApp final : public wxApp {
   public:
    bool OnInit() override {
        auto* frame = new FileManagerTreeFrame(m_fileManager);
        frame->Show(true);
        return true;
    }

   private:
    AsyncFileManager::Manager m_fileManager;
};

}  // namespace

wxIMPLEMENT_APP(FileManagerTreeApp);
