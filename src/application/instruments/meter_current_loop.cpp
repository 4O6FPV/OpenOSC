#include "openosc/application/controller.hpp"
#include "openosc/i18n/text.hpp"

namespace openosc {
// Measurement > 4-20 mA loop (GitHub #276): the panel and the one path for new settings (the panel,
// SCPI). Each committed field is saved at once and redrawn on the DMM screen.
ui::MeterCurrentLoopProperties ApplicationController::meterCurrentLoop() const {
    return ui::MeterCurrentLoopProperties(prefs_.meter.currentLoop);
}

void ApplicationController::meterCurrentLoopKeys(uint32_t keys, uint32_t now) {
    if (!keys) return;
    using Outcome = ui::PropertyNavigator::Outcome;
    const auto outcome = navigator_.keys(keys, currentLoopEditor_);
    if (outcome == Outcome::Back) {
        openMeterMenu(ui::MeterMenu::Page::Root, ui::MeterProperties::CurrentLoop);
        return;
    }
    if (outcome == Outcome::Activate) {
        currentLoopEditor_.reset();
        applyMeterCurrentLoop(currentLoopEditor_.settings(), now);
        view_.notify(Tooltip::Done, tr(TextId::CurrentLoopResetDone), now);
    } else if (outcome == Outcome::Changed) {
        applyMeterCurrentLoop(currentLoopEditor_.settings(), now);
    }
    view_.properties(currentLoopEditor_, navigator_);
}

void ApplicationController::applyMeterCurrentLoop(const dmm::CurrentLoopSettings &settings, uint32_t now) {
    if (!settings.valid() || settings == prefs_.meter.currentLoop) return;
    prefs_.meter.currentLoop = settings;
    data_.meter().configureCurrentLoop(settings); // The CSV log's loop columns.
    changed(now);
    dataRefresh_ = true;
}
} // namespace openosc
