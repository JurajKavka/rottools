#include "CsvCellEditorDialog.h"

#include <wx/checkbox.h>
#include <wx/sizer.h>

#include "ScintillaTextEditorPanel.h"

namespace {

constexpr int kDefaultWidthDip = 640;
constexpr int kDefaultHeightDip = 420;
constexpr int kMinWidthDip = 360;
constexpr int kMinHeightDip = 240;

}  // namespace

CsvCellEditorDialog::CsvCellEditorDialog(wxWindow* parent, const wxString& title, const wxString& initialText,
                                         const wxFont& font)
    : CsvCellEditorDialogWx(parent, wxID_ANY, title), m_keyboardBindings(*this) {
    m_editor = new ScintillaTextEditorPanel(
        this, {.syntax = Syntax::None, .lineNumbers = false, .wordWrap = true, .readOnly = false});

    if (font.IsOk()) {
        m_editor->SetEditorFont(font);
    }

    m_editor->LoadText(initialText);

    m_editorSizer->Add(m_editor, 1, wxEXPAND, 0);

    m_wordWrapCheckBox->SetValue(true);
    m_wordWrapCheckBox->Bind(wxEVT_CHECKBOX, &CsvCellEditorDialog::HandleWordWrap, this);

    for (const KeyboardOperation operation :
         {KeyboardOperation::Undo, KeyboardOperation::Redo, KeyboardOperation::Cut, KeyboardOperation::Copy,
          KeyboardOperation::Paste, KeyboardOperation::SelectAll}) {
        const int commandId = m_keyboardBindings.RegisterEvent(operation);
        Bind(wxEVT_MENU, &CsvCellEditorDialog::HandleEditCommand, this, commandId);
        Bind(wxEVT_UPDATE_UI, &CsvCellEditorDialog::HandleUpdateEditCommand, this, commandId);
    }

    const int confirmId = m_keyboardBindings.RegisterEvent(KeyboardOperation::ConfirmEdit);
    const int cancelId = m_keyboardBindings.RegisterEvent(KeyboardOperation::Cancel);
    Bind(wxEVT_MENU, &CsvCellEditorDialog::HandleDialogCommand, this, confirmId);
    Bind(wxEVT_MENU, &CsvCellEditorDialog::HandleDialogCommand, this, cancelId);

    SetMinSize(FromDIP(wxSize(kMinWidthDip, kMinHeightDip)));
    SetSize(FromDIP(wxSize(kDefaultWidthDip, kDefaultHeightDip)));
    Layout();
    CentreOnParent();
    m_editor->FocusEditor();
}

wxString CsvCellEditorDialog::GetText() const {
    return m_editor->GetText();
}

void CsvCellEditorDialog::HandleWordWrap(wxCommandEvent& event) {
    m_editor->SetWordWrap(event.IsChecked());
}

void CsvCellEditorDialog::HandleDialogCommand(wxCommandEvent& event) {
    FinishDialog(event.GetId());
}

void CsvCellEditorDialog::HandleEditCommand(wxCommandEvent& event) {
    switch (event.GetId()) {
        case wxID_UNDO:
            m_editor->Undo();
            break;
        case wxID_REDO:
            m_editor->Redo();
            break;
        case wxID_CUT:
            m_editor->Cut();
            break;
        case wxID_COPY:
            m_editor->Copy();
            break;
        case wxID_PASTE:
            m_editor->Paste();
            break;
        case wxID_SELECTALL:
            m_editor->SelectAll();
            break;
        default:
            event.Skip();
            break;
    }
}

void CsvCellEditorDialog::HandleUpdateEditCommand(wxUpdateUIEvent& event) {
    switch (event.GetId()) {
        case wxID_UNDO:
            event.Enable(m_editor->CanUndo());
            break;
        case wxID_REDO:
            event.Enable(m_editor->CanRedo());
            break;
        case wxID_CUT:
            event.Enable(m_editor->CanCut());
            break;
        case wxID_COPY:
            event.Enable(m_editor->CanCopy());
            break;
        case wxID_PASTE:
            event.Enable(m_editor->CanPaste());
            break;
        case wxID_SELECTALL:
            event.Enable(true);
            break;
        default:
            event.Skip();
            break;
    }
}

void CsvCellEditorDialog::FinishDialog(int returnCode) {
    if (IsModal()) {
        EndModal(returnCode);
    } else {
        SetReturnCode(returnCode);
        Close();
    }
}
