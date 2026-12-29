#include "openosc/application/controller.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/platform/power.hpp"
#if OPENOSC_PLUGINS
#include "openosc/plugin/session.hpp"
#endif
#include "openosc/usb/instrument_usb.hpp"

namespace openosc {
// The one place the backlight follows the settings: the working brightness, or while idle the
// chosen idle level (never brighter than it). A confirmed power hold blanks it through shutdown.
void ApplicationController::applyBrightness() {
    if (!uiReady_) return;
    const unsigned level = dimmed_ ? prefs_.idle.dimmedBrightness(prefs_.brightness) : prefs_.brightness;
    PowerControl::brightness(shutdownBacklightOff_ ? 0 : level);
}
// The DMM's settled reading (Session::live: no resistance settling packet) is usable while fresh,
// confirmed (no selection under way) and not held (the manual HOLD, the meter's own, a hold mode's
// capture); a thermocouple reads millivolts, never a range. A fresh OL or blank is usable too: the
// Ohm group's open probes read OL (GitHub #460), and dmm::ActivityDetector decides per function.
// Off or another instrument on show: nothing else is read, only the trigger serial is followed.
bool ApplicationController::measurementActivity() {
    MeasurementWake::Pass pass;
    pass.wake = prefs_.idle.wake;
    pass.mode = state_.mode;
    pass.triggers = data_.scopeTriggerEvents();
    const bool meterWakes = prefs_.idle.meterWakes() && state_.mode == MeasurementMode::Multimeter;
    const bool scopeWakes = prefs_.idle.scopeWakes() && state_.mode == MeasurementMode::Oscilloscope;
    if (meterWakes || scopeWakes)
#if defined(OPENOSC_LITE)
        pass.instrument = shutdown_ == Shutdown::None && !autoBusy() && !data_.zeroBusy();
#else
        pass.instrument = shutdown_ == Shutdown::None && !autoBusy() && !bodeOwns() && !data_.zeroBusy();
#endif
    if (meterWakes && pass.instrument) {
        const auto &meter = data_.meter();
        const DataStatus status = meter.status(data_.nowUs(), 2000000);
        pass.reading = &meter.live();
        pass.usable = (status == DataStatus::Ok || status == DataStatus::Overload || status == DataStatus::NoReading) && !meter.awaitingFunction() &&
#if defined(OPENOSC_LITE)
                      data_.dmmSelectionStatus() != DataStatus::Busy && !meter.held() && !meter.holding();
#else
                      data_.dmmSelectionStatus() != DataStatus::Busy && !meter.held() && !meter.holding() && !meter.thermocouple();
#endif
    }
    return measurementWake_.poll(pass);
}
uint32_t ApplicationController::servicePower(uint32_t keys,uint32_t now,bool measured) {
    battery_.poll(now);
    if (uiReady_) { view_.batteryDisplay(prefs_.batteryDisplay, prefs_.batteryColor); view_.battery(battery_.state()); }
    // By the idle level the keys were pressed under, before their activity restores the working brightness.
    const uint32_t taken=prefs_.idle.wakeTakes(dimmed_,prefs_.brightness,keys);
    if (keys) idle_.activity(now);
    if (shutdown_!=Shutdown::None) return taken;
    if (measured) idle_.measured(now); // The backlight and the idle power-off restart; no key is taken.
    const auto low=lowBattery_.poll(battery_.state(),now);
    if (low.warning && uiReady_) view_.notify(Tooltip::Critical, tr(TextId::MsgLowBatteryPowerOffIn20Seconds),now);
    if (low.powerOff) {
        confirmAction_=ShutdownAction::PowerOff; requestShutdown(now); return taken;
    }
    // Work in progress keeps the instrument on: a configured USB host, Remote, GEN output, Serial DMM,
    // recordings, AUTO, calibrations, screenshots and image files. External power (PC9,
    // BatteryState::external) does not keep it on. PC9 is not proven VBUS: on a ZT703S it stayed HIGH on
    // battery after the cable was pulled (GitHub #23), and it then held the idle timer forever (#104).
#if defined(OPENOSC_LITE)
    const bool inhibited = remote_ || (usb_ && usb_->connected()) || data_.generator().enabled() ||
                           autoBusy() || data_.zeroBusy() || shots_.busy() || imageReader_.busy() || images_.clearing();
#else
    const bool inhibited=recorderBusy() || remote_ || (usb_ && usb_->connected()) || data_.generator().enabled() ||
#if OPENOSC_PLUGINS
        (pluginPicture() && plugin::Session::instance().armed()) ||
#endif
        autoBusy() || data_.zeroBusy() || shots_.busy() || imageReader_.busy() || images_.clearing() || data_.scopeRecording() || data_.meterLogger().active() || data_.meterSession().active() ||
        (captures_ && captures_->clearing()) || logsClearing() || data_.meterSerial().enabled();
#endif
    const auto state=idle_.poll(now,inhibited);
    if (state.dimmed!=dimmed_) {
        dimmed_=state.dimmed;
        applyBrightness();
    }
    if (state.warning && uiReady_) view_.notify(Tooltip::Critical, tr(TextId::MsgIdlePowerOffIn20Seconds),now);
    if (state.powerOff) { confirmAction_=ShutdownAction::PowerOff; requestShutdown(now); }
    return taken;
}
} // namespace openosc
