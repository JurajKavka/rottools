#include <wx/filedlg.h>
#include <wx/log.h>
#include <wx/msgdlg.h>
#include <wx/stockitem.h>
#include <wx/wx.h>

#include <functional>

#include "CsvEditor.h"

namespace {
class CsvEditorTestFrame final : public wxFrame {
   public:
    CsvEditorTestFrame() : wxFrame(nullptr, wxID_ANY, "Test: CsvEditor", wxDefaultPosition, wxSize(900, 600)) {
        const long stockLabelFlags = wxSTOCK_WITH_MNEMONIC | wxSTOCK_WITH_ACCELERATOR;
        auto* menuBar = new wxMenuBar;
        auto* fileMenu = new wxMenu;
        fileMenu->Append(wxID_NEW, wxGetStockLabel(wxID_NEW, stockLabelFlags));
        fileMenu->Append(wxID_OPEN, wxGetStockLabel(wxID_OPEN, stockLabelFlags));
        fileMenu->Append(wxID_SAVE, wxGetStockLabel(wxID_SAVE, stockLabelFlags));
        fileMenu->Append(wxID_SAVEAS, wxGetStockLabel(wxID_SAVEAS, stockLabelFlags));
        menuBar->Append(fileMenu, _("&File"));

        auto* editMenu = new wxMenu;
        editMenu->Append(wxID_UNDO, wxGetStockLabel(wxID_UNDO, stockLabelFlags));
        editMenu->Append(wxID_REDO, wxGetStockLabel(wxID_REDO, stockLabelFlags));
        editMenu->AppendSeparator();
        editMenu->Append(wxID_CUT, wxGetStockLabel(wxID_CUT, stockLabelFlags));
        editMenu->Append(wxID_COPY, wxGetStockLabel(wxID_COPY, stockLabelFlags));
        editMenu->Append(wxID_PASTE, wxGetStockLabel(wxID_PASTE, stockLabelFlags));
        editMenu->Append(wxID_SELECTALL, wxGetStockLabel(wxID_SELECTALL, stockLabelFlags));
        menuBar->Append(editMenu, _("&Edit"));
        SetMenuBar(menuBar);

        CreateStatusBar();

        m_editor = new CsvEditor(
            this,
            {
                .documentChanged = std::bind_front(&CsvEditorTestFrame::HandleDocumentChanged, this),
                .confirmSaveBeforeDiscard = std::bind_front(&CsvEditorTestFrame::HandleConfirmSaveBeforeDiscard, this),
                .onError = std::bind_front(&CsvEditorTestFrame::HandleCsvError, this),
                .selectOpenFile = std::bind_front(&CsvEditorTestFrame::HandleSelectOpenFile, this),
                .selectSaveFile = std::bind_front(&CsvEditorTestFrame::HandleSelectSaveFile, this),
            });

        m_editor->LoadCsvText(
            "Name,Role,Score,Notes\n"
            "Alice,Engineer,98.5,\"This is a deliberately long single-line note that overflows the maximum auto-sized "
            "column width so double-clicking it opens the cell editor dialog automatically.\"\n"
            "Bob,Designer,91.0,\"Line 1: loves CSV, commas, and \"\"quoted\"\" text\n"
            "Line 2: second paragraph\nLine 3: third line\"\n"
            "Carol,Analyst,88.25,Ready\n"
            "Dave,Writer,95.0,\"Line 1\nLine 2\nLine 3\nLine 4\nLine 5\nLine 6\nLine 7\nLine 8\nLine 9\n"
            "Line 10 (capped row height)\"\n");

        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(m_editor, 1, wxEXPAND);
        SetSizer(sizer);

        Bind(wxEVT_MENU, &CsvEditorTestFrame::HandleNew, this, wxID_NEW);
        Bind(wxEVT_MENU, &CsvEditorTestFrame::HandleOpen, this, wxID_OPEN);
        Bind(wxEVT_MENU, &CsvEditorTestFrame::HandleSave, this, wxID_SAVE);
        Bind(wxEVT_MENU, &CsvEditorTestFrame::HandleSaveAs, this, wxID_SAVEAS);
        Bind(wxEVT_MENU, &CsvEditorTestFrame::HandleUndo, this, wxID_UNDO);
        Bind(wxEVT_MENU, &CsvEditorTestFrame::HandleRedo, this, wxID_REDO);
        Bind(wxEVT_MENU, &CsvEditorTestFrame::HandleCut, this, wxID_CUT);
        Bind(wxEVT_MENU, &CsvEditorTestFrame::HandleCopy, this, wxID_COPY);
        Bind(wxEVT_MENU, &CsvEditorTestFrame::HandlePaste, this, wxID_PASTE);
        Bind(wxEVT_MENU, &CsvEditorTestFrame::HandleSelectAll, this, wxID_SELECTALL);

        Bind(wxEVT_UPDATE_UI, &CsvEditorTestFrame::HandleUpdateUndo, this, wxID_UNDO);
        Bind(wxEVT_UPDATE_UI, &CsvEditorTestFrame::HandleUpdateRedo, this, wxID_REDO);
        Bind(wxEVT_UPDATE_UI, &CsvEditorTestFrame::HandleUpdateCut, this, wxID_CUT);
        Bind(wxEVT_UPDATE_UI, &CsvEditorTestFrame::HandleUpdateCopy, this, wxID_COPY);
        Bind(wxEVT_UPDATE_UI, &CsvEditorTestFrame::HandleUpdatePaste, this, wxID_PASTE);

        UpdateWindowTitle();
        m_editor->FocusGrid();
    }

   private:
    CsvEditor* m_editor = nullptr;

    void HandleDocumentChanged(const CsvEditor::DocumentChange&) {
        UpdateWindowTitle();
        SetStatusText(wxString::Format("CSV length: %zu bytes", m_editor->GetCsvText().length()));
    }

    CsvEditor::SavePromptDecision HandleConfirmSaveBeforeDiscard(const CsvEditor::SavePrompt&) {
        const int res = wxMessageBox("Save changes before continuing?", "Unsaved Changes",
                                     wxYES_NO | wxCANCEL | wxICON_QUESTION, this);
        if (res == wxYES) {
            return CsvEditor::SavePromptDecision::Save;
        }
        if (res == wxNO) {
            return CsvEditor::SavePromptDecision::Discard;
        }
        return CsvEditor::SavePromptDecision::Cancel;
    }

    void HandleCsvError(const CsvEditor::ErrorInfo& error) {
        wxMessageBox(
            wxString::Format("CSV error (%d) at record %zu", static_cast<int>(error.code), error.csvRecordNumber),
            "Error", wxOK | wxICON_ERROR, this);
    }

    std::optional<wxFileName> HandleSelectOpenFile() {
        wxFileDialog dlg(this, "Open CSV", {}, {}, "CSV files (*.csv)|*.csv|All files (*.*)|*.*",
                         wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (dlg.ShowModal() == wxID_OK) {
            return wxFileName(dlg.GetPath());
        }
        return std::nullopt;
    }

    std::optional<wxFileName> HandleSelectSaveFile(const wxFileName& current) {
        wxFileDialog dlg(this, "Save CSV", current.GetPath(),
                         current.IsOk() ? current.GetFullName() : wxString("Untitled.csv"),
                         "CSV files (*.csv)|*.csv|All files (*.*)|*.*", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dlg.ShowModal() == wxID_OK) {
            return wxFileName(dlg.GetPath());
        }
        return std::nullopt;
    }

    void HandleNew(wxCommandEvent&) {
        (void)m_editor->NewDocument();
    }
    void HandleOpen(wxCommandEvent&) {
        (void)m_editor->ShowOpenDialog();
    }
    void HandleSave(wxCommandEvent&) {
        (void)m_editor->Save();
    }
    void HandleSaveAs(wxCommandEvent&) {
        (void)m_editor->SaveAs();
    }
    void HandleUndo(wxCommandEvent&) {
        m_editor->Undo();
    }
    void HandleRedo(wxCommandEvent&) {
        m_editor->Redo();
    }
    void HandleCut(wxCommandEvent&) {
        m_editor->Cut();
    }
    void HandleCopy(wxCommandEvent&) {
        m_editor->Copy();
    }
    void HandlePaste(wxCommandEvent&) {
        m_editor->Paste();
    }
    void HandleSelectAll(wxCommandEvent&) {
        m_editor->SelectAll();
    }
    void HandleUpdateUndo(wxUpdateUIEvent& event) {
        event.Enable(m_editor->CanUndo());
    }
    void HandleUpdateRedo(wxUpdateUIEvent& event) {
        event.Enable(m_editor->CanRedo());
    }
    void HandleUpdateCut(wxUpdateUIEvent& event) {
        event.Enable(m_editor->CanCut());
    }
    void HandleUpdateCopy(wxUpdateUIEvent& event) {
        event.Enable(m_editor->CanCopy());
    }
    void HandleUpdatePaste(wxUpdateUIEvent& event) {
        event.Enable(m_editor->CanPaste());
    }

    void UpdateWindowTitle() {
        const wxString prefix = m_editor->HasUnsavedChanges() ? "*" : "";
        const wxString name = m_editor->GetCurrentFile().IsOk() ? m_editor->GetCurrentFile().GetFullName() : "Sample";
        SetTitle(prefix + name + " - Test: CsvEditor");
    }
};

class CsvEditorApp final : public wxApp {
   public:
    bool OnInit() override {
        delete wxLog::SetActiveTarget(new wxLogStderr());
        auto* frame = new CsvEditorTestFrame();
        frame->Show(true);
        return true;
    }
};
}  // namespace

wxIMPLEMENT_APP(CsvEditorApp);
