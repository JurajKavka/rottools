#include "PrintLayoutDialog.h"

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/intl.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>

#include <algorithm>
#include <array>
#include <cstddef>

namespace {

struct PrintLayoutPresetEntry {
    const char* label = "";
    PrintLayoutValues layout{};
};

constexpr std::array<PrintLayoutPresetEntry, 5> kPrintLayoutPresets = {{
    {"Extra Compact (7 pt)", {.fontSizePt = 7}},
    {"Compact (8 pt)", {.fontSizePt = 8}},
    {"Small (9 pt)", {.fontSizePt = 9}},
    {"Standard (10 pt)", {.fontSizePt = 10}},
    {"Comfortable (11 pt)", {.fontSizePt = 11}},
}};

constexpr int kCustomPresetIndex = static_cast<int>(kPrintLayoutPresets.size());

PrintLayoutValues ClampLayout(const PrintLayoutValues& layout) {
    return {
        .fontSizePt =
            std::clamp(layout.fontSizePt, PrintLayoutDialog::kMinFontSizePt, PrintLayoutDialog::kMaxFontSizePt),
    };
}

int FindMatchingPresetIndex(const PrintLayoutValues& layout) {
    const auto it = std::ranges::find_if(
        kPrintLayoutPresets, [&layout](const PrintLayoutPresetEntry& entry) { return entry.layout == layout; });
    if (it == kPrintLayoutPresets.end()) {
        return kCustomPresetIndex;
    }
    return static_cast<int>(it - kPrintLayoutPresets.begin());
}

}  // namespace

PrintLayoutDialog::PrintLayoutDialog(wxWindow* parent, const PrintLayoutValues& initialLayout, Mode mode)
    : PrintLayoutDialogWx(parent, wxID_ANY, mode == Mode::PrintOnce ? _("Print Layout") : _("Default Print Layout")) {
    const wxString hintText = mode == Mode::PrintOnce
                                  ? _("Applies to this print job only.\nSaved defaults are unchanged.")
                                  : _("Default layout preselected whenever you print.");
    m_hintLabel->SetLabel(hintText);
    m_hintLabel->Wrap(FromDIP(260));

    for (const auto& preset : kPrintLayoutPresets) {
        m_presetChoice->Append(wxGetTranslation(preset.label));
    }
    m_presetChoice->Append(_("Custom"));

    m_spinCtrl2->SetRange(kMinFontSizePt, kMaxFontSizePt);

    m_stdDialogSizerOK->SetLabel(mode == Mode::PrintOnce ? _("Print...") : _("Save"));
    m_stdDialogSizerOK->SetDefault();

    m_presetChoice->Bind(wxEVT_CHOICE, &PrintLayoutDialog::HandlePresetSelected, this);
    m_spinCtrl2->Bind(wxEVT_SPINCTRL, &PrintLayoutDialog::HandleValueChanged, this);
    m_spinCtrl2->Bind(wxEVT_TEXT, &PrintLayoutDialog::HandleValueTextChanged, this);
    m_resetButton->Bind(wxEVT_BUTTON, &PrintLayoutDialog::HandleResetToDefaults, this);

    SetLayout(initialLayout);
    Fit();
    CentreOnParent();
    m_presetChoice->SetFocus();
}

PrintLayoutValues PrintLayoutDialog::GetLayout() const {
    return {
        .fontSizePt = m_spinCtrl2->GetValue(),
    };
}

void PrintLayoutDialog::SetLayout(const PrintLayoutValues& layout) {
    SyncControlsFromLayout(ClampLayout(layout));
}

int PrintLayoutDialog::GetSelectedPresetIndex() const {
    return m_presetChoice->GetSelection();
}

bool PrintLayoutDialog::IsCustomPresetSelected() const {
    return m_presetChoice->GetSelection() == kCustomPresetIndex;
}

void PrintLayoutDialog::ResetToDefaults() {
    SetLayout(PrintLayoutValues{});
}

void PrintLayoutDialog::HandlePresetSelected(wxCommandEvent& event) {
    (void)event;
    if (m_updatingControls) {
        return;
    }

    const int selection = m_presetChoice->GetSelection();
    if (selection >= 0 && selection < static_cast<int>(kPrintLayoutPresets.size())) {
        SyncControlsFromLayout(kPrintLayoutPresets[static_cast<std::size_t>(selection)].layout);
    }
}

void PrintLayoutDialog::HandleValueChanged(wxSpinEvent& event) {
    (void)event;
    if (!m_updatingControls) {
        UpdatePresetSelectionFromControls();
    }
}

void PrintLayoutDialog::HandleValueTextChanged(wxCommandEvent& event) {
    (void)event;
    if (!m_updatingControls) {
        UpdatePresetSelectionFromControls();
    }
}

void PrintLayoutDialog::HandleResetToDefaults(wxCommandEvent& event) {
    (void)event;
    ResetToDefaults();
}

void PrintLayoutDialog::SyncControlsFromLayout(const PrintLayoutValues& layout) {
    m_updatingControls = true;
    m_spinCtrl2->SetValue(layout.fontSizePt);
    m_presetChoice->SetSelection(FindMatchingPresetIndex(layout));
    m_updatingControls = false;
}

void PrintLayoutDialog::UpdatePresetSelectionFromControls() {
    m_updatingControls = true;
    m_presetChoice->SetSelection(FindMatchingPresetIndex(GetLayout()));
    m_updatingControls = false;
}
