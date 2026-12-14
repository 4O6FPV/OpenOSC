#include "openosc/application/controller.hpp"

namespace openosc {
// Measurement > Voltage warning (GitHub #327): the panel and the one path for new settings (the panel,
// SCPI). The DMM screen decides each reading (dmm::VoltageWarning::warns) with what is saved here.
ui::MeterVoltageWarningProperties ApplicationController::meterVoltageWarning() const {
    return ui::MeterVoltageWarningProperties(prefs_.meter.voltageWarning, prefs_.meter.voltageWarningColor);
}
void ApplicationController::meterVoltageWarningKeys(uint32_t keys, uint32_t now) {
    if (!keys) return;
    using Outcome = ui::PropertyNavigator::Outcome;
    const auto outcome = navigator_.keys(keys, warningEditor_);
    if (outcome == Outcome::Back) {
        openMeterMenu(ui::MeterMenu::Page::Alerts, ui::MeterProperties::VoltageWarning);
        return;
    }
    if (outcome == Outcome::Changed) applyMeterVoltageWarning(warningEditor_, now);
    view_.properties(warningEditor_, navigator_);
}
// Valid settings saved and shown at the next reading; the same ones change nothing.
void ApplicationController::applyMeterVoltageWarning(const ui::MeterVoltageWarningProperties &editor, uint32_t now) {
    auto &meter = prefs_.meter;
    if (!editor.settings().valid() || !MeterPreferences::warningColorValid(editor.color())) return;
    if (editor.settings() == meter.voltageWarning && editor.color() == meter.voltageWarningColor) return;
    meter.voltageWarning = editor.settings();
    meter.voltageWarningColor = editor.color();
    changed(now); dataRefresh_ = true;
}
} // namespace openosc
