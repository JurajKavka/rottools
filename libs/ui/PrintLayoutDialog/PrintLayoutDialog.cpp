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
    {"Extra Compact (7 pt)",
     {.fontSizePt = 7, .topMarginMm = 12, .bottomMarginMm = 12, .leftMarginMm = 14, .rightMarginMm = 14}},
    {"Compact (8 pt)",
     {.fontSizePt = 8, .topMarginMm = 15, .bottomMarginMm = 15, .leftMarginMm = 18, .rightMarginMm = 18}},
    {"Small (9 pt)",
     {.fontSizePt = 9, .topMarginMm = 18, .bottomMarginMm = 18, .leftMarginMm = 20, .rightMarginMm = 20}},
    {"Standard (10 pt)",
     {.fontSizePt = 10, .topMarginMm = 20, .bottomMarginMm = 20, .leftMarginMm = 24, .rightMarginMm = 24}},
    {"Comfortable (11 pt)",
     {.fontSizePt = 11, .topMarginMm = 24, .bottomMarginMm = 24, .leftMarginMm = 28, .rightMarginMm = 28}},
}};

constexpr int kCustomPresetIndex = static_cast<int>(kPrintLayoutPresets.size());

PrintLayoutValues ClampLayout(const PrintLayoutValues& layout) {
    return {
        .fontSizePt =
            std::clamp(layout.fontSizePt, PrintLayoutDialog::kMinFontSizePt, PrintLayoutDialog::kMaxFontSizePt),
        .topMarginMm = std::clamp(layout.topMarginMm, PrintLayoutDialog::kMinMarginMm, PrintLayoutDialog::kMaxMarginMm),
        .bottomMarginMm =
            std::clamp(layout.bottomMarginMm, PrintLayoutDialog::kMinMarginMm, PrintLayoutDialog::kMaxMarginMm),
        .leftMarginMm =
            std::clamp(layout.leftMarginMm, PrintLayoutDialog::kMinMarginMm, PrintLayoutDialog::kMaxMarginMm),
        .rightMarginMm =
            std::clamp(layout.rightMarginMm, PrintLayoutDialog::kMinMarginMm, PrintLayoutDialog::kMaxMarginMm),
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
                                  ? _("Applies to this print job only. Saved defaults are unchanged.")
                                  : _("Default layout preselected whenever you print.");
    m_hintLabel->SetLabel(hintText);
    m_hintLabel->Wrap(FromDIP(260));

    for (const auto& preset : kPrintLayoutPresets) {
        m_presetChoice->Append(wxGetTranslation(preset.label));
    }
    m_presetChoice->Append(_("Custom"));

    m_spinCtrl2->SetRange(kMinFontSizePt, kMaxFontSizePt);
    for (wxSpinCtrl* marginSpin : {m_topMarginSpin, m_bottomMarginSpin, m_leftMarginSpin, m_rightMarginSpin}) {
        marginSpin->SetRange(kMinMarginMm, kMaxMarginMm);
    }

    m_stdDialogSizerOK->SetLabel(mode == Mode::PrintOnce ? _("Print...") : _("Save"));
    m_stdDialogSizerOK->SetDefault();

    m_presetChoice->Bind(wxEVT_CHOICE, &PrintLayoutDialog::HandlePresetSelected, this);
    for (wxSpinCtrl* spin : {m_spinCtrl2, m_topMarginSpin, m_bottomMarginSpin, m_leftMarginSpin, m_rightMarginSpin}) {
        spin->Bind(wxEVT_SPINCTRL, &PrintLayoutDialog::HandleValueChanged, this);
        spin->Bind(wxEVT_TEXT, &PrintLayoutDialog::HandleValueTextChanged, this);
    }
    m_resetButton->Bind(wxEVT_BUTTON, &PrintLayoutDialog::HandleResetToDefaults, this);

    SetLayout(initialLayout);
    Fit();
    CentreOnParent();
    m_presetChoice->SetFocus();
}

PrintLayoutValues PrintLayoutDialog::GetLayout() const {
    return {
        .fontSizePt = m_spinCtrl2->GetValue(),
        .topMarginMm = m_topMarginSpin->GetValue(),
        .bottomMarginMm = m_bottomMarginSpin->GetValue(),
        .leftMarginMm = m_leftMarginSpin->GetValue(),
        .rightMarginMm = m_rightMarginSpin->GetValue(),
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
    m_topMarginSpin->SetValue(layout.topMarginMm);
    m_bottomMarginSpin->SetValue(layout.bottomMarginMm);
    m_leftMarginSpin->SetValue(layout.leftMarginMm);
    m_rightMarginSpin->SetValue(layout.rightMarginMm);
    m_presetChoice->SetSelection(FindMatchingPresetIndex(layout));
    m_updatingControls = false;
}

void PrintLayoutDialog::UpdatePresetSelectionFromControls() {
    m_updatingControls = true;
    m_presetChoice->SetSelection(FindMatchingPresetIndex(GetLayout()));
    m_updatingControls = false;
}
