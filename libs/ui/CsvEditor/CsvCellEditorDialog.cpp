#include "CsvCellEditorDialog.h"

#include <wx/accel.h>
#include <wx/checkbox.h>
#include <wx/sizer.h>

#include <vector>

#include "ScintillaTextEditorPanel.h"

namespace {

constexpr int kDefaultWidthDip = 640;
constexpr int kDefaultHeightDip = 420;
constexpr int kMinWidthDip = 360;
constexpr int kMinHeightDip = 240;

}  // namespace

CsvCellEditorDialog::CsvCellEditorDialog(wxWindow* parent, const wxString& title, const wxString& initialText,
                                         const wxFont& font)
    : CsvCellEditorDialogWx(parent, wxID_ANY, title) {

    m_editor = new ScintillaTextEditorPanel(
        this, {.syntax = Syntax::None, .lineNumbers = false, .wordWrap = true, .readOnly = false});

    if (font.IsOk()) {
        m_editor->SetEditorFont(font);
    }

    m_editor->LoadText(initialText);

    m_editorSizer->Add(m_editor, 1, wxEXPAND, 0);

    m_wordWrapCheckBox->SetValue(true);
    m_wordWrapCheckBox->Bind(wxEVT_CHECKBOX, &CsvCellEditorDialog::HandleWordWrap, this);

    Bind(wxEVT_CHAR_HOOK, &CsvCellEditorDialog::HandleCharHook, this);

    std::vector<wxAcceleratorEntry> accelerators = {
        {wxACCEL_CMD, 'Z', wxID_UNDO},
        {wxACCEL_CMD | wxACCEL_SHIFT, 'Z', wxID_REDO},
        {wxACCEL_CMD, 'X', wxID_CUT},
        {wxACCEL_CMD, 'C', wxID_COPY},
        {wxACCEL_CMD, 'V', wxID_PASTE},
        {wxACCEL_CMD, 'A', wxID_SELECTALL},
    };

#ifndef __WXOSX__
    accelerators.emplace_back(wxACCEL_CMD, 'Y', wxID_REDO);
#endif

    SetAcceleratorTable(wxAcceleratorTable(static_cast<int>(accelerators.size()), accelerators.data()));

    for (const int commandId : {wxID_UNDO, wxID_REDO, wxID_CUT, wxID_COPY, wxID_PASTE, wxID_SELECTALL}) {
        Bind(wxEVT_MENU, &CsvCellEditorDialog::HandleEditCommand, this, commandId);
        Bind(wxEVT_UPDATE_UI, &CsvCellEditorDialog::HandleUpdateEditCommand, this, commandId);
    }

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

void CsvCellEditorDialog::HandleCharHook(wxKeyEvent& event) {
    const int key = event.GetKeyCode();
    const int modifiers = event.GetModifiers();

    if ((key == WXK_RETURN || key == WXK_NUMPAD_ENTER) && modifiers == wxMOD_CMD) {
        FinishDialog(wxID_OK);
        return;
    }

    if (key == WXK_ESCAPE && modifiers == wxMOD_NONE) {
        FinishDialog(wxID_CANCEL);
        return;
    }

    event.Skip();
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
