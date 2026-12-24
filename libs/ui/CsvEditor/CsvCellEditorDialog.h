#pragma once

#include <wx/font.h>
#include <wx/string.h>

#include "CsvCellEditorDialogWx.h"
#include "KeyboardBindings.h"

class ScintillaTextEditorPanel;
class wxCommandEvent;
class wxUpdateUIEvent;

/**
 * @brief Resizable modal dialog for editing multi-line or overflowing CSV cell values.
 */
class CsvCellEditorDialog final : public CsvCellEditorDialogWx {
   public:
    CsvCellEditorDialog(wxWindow* parent, const wxString& title, const wxString& initialText,
                        const wxFont& font = wxNullFont);

    [[nodiscard]] wxString GetText() const;

   private:
    void HandleWordWrap(wxCommandEvent& event);
    void HandleDialogCommand(wxCommandEvent& event);
    void HandleEditCommand(wxCommandEvent& event);
    void HandleUpdateEditCommand(wxUpdateUIEvent& event);
    void FinishDialog(int returnCode);

    ScintillaTextEditorPanel* m_editor = nullptr;
    KeyboardBindings m_keyboardBindings;
};
