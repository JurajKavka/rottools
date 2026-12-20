#pragma once

#include "PrintLayoutDialogWx.h"

class wxSpinEvent;

/**
 * @brief Configurable typography and margin values for printing.
 */
struct PrintLayoutValues {
    int fontSizePt = 10;
    int topMarginMm = 20;
    int bottomMarginMm = 20;
    int leftMarginMm = 24;
    int rightMarginMm = 24;

    bool operator==(const PrintLayoutValues&) const = default;
};

/**
 * @brief Modal dialog allowing preset or custom selection of print font size and page margins.
 */
class PrintLayoutDialog final : public PrintLayoutDialogWx {
   public:
    enum class Mode {
        PrintOnce,
        DefaultSettings,
    };

    static constexpr int kMinFontSizePt = 6;
    static constexpr int kMaxFontSizePt = 14;
    static constexpr int kMinMarginMm = 0;
    static constexpr int kMaxMarginMm = 60;

    PrintLayoutDialog(wxWindow* parent, const PrintLayoutValues& initialLayout, Mode mode = Mode::PrintOnce);

    [[nodiscard]] PrintLayoutValues GetLayout() const;
    void SetLayout(const PrintLayoutValues& layout);
    [[nodiscard]] int GetSelectedPresetIndex() const;
    [[nodiscard]] bool IsCustomPresetSelected() const;
    void ResetToDefaults();

   private:
    void HandlePresetSelected(wxCommandEvent& event);
    void HandleValueChanged(wxSpinEvent& event);
    void HandleValueTextChanged(wxCommandEvent& event);
    void HandleResetToDefaults(wxCommandEvent& event);
    void SyncControlsFromLayout(const PrintLayoutValues& layout);
    void UpdatePresetSelectionFromControls();

    bool m_updatingControls = false;
};
