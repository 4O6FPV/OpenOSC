#include "openosc/application/scpi_backend.hpp"
#include "openosc/application/controller.hpp"
#include "openosc/application/menu_rows.hpp"
#include "openosc/settings/setting_paths.hpp"
#include "openosc/platform/clocks.hpp"

// SYSTem:SET (GitHub #333): the Settings pages by their settings.json keys. A write is checked by
// SettingPaths and applied through applySettings, as a committed Settings row is.
namespace openosc {
namespace {
int16_t code(SettingPaths::Status status) {
    using S = SettingPaths::Status;
    switch (status) {
    case S::Ok: return 0;
    case S::Unknown: case S::Illegal: return -224;
    case S::Type: return -104;
    case S::Range: return -222;
    default: return -221; // Unavailable on this board, Busy.
    }
}
} // namespace
int16_t InstrumentBackend::settingRead(const char *path, char *out, size_t size) {
    if (size) *out = 0;
    const auto *setting = SettingPaths::find(path);
    return setting ? code(SettingPaths::read(application_.prefs_, *setting, out, size)) : -224;
}
int16_t InstrumentBackend::settingKeys(const char *path, uint32_t start, char *out, size_t size, uint32_t &count, uint32_t &total) {
    return code(SettingPaths::keys(application_.prefs_, path, start, out, size, count, total));
}
int16_t ApplicationController::remoteSetting(const char *path, const char *value, const MenuRequest &request, uint32_t now) {
    const auto *setting = SettingPaths::find(path);
    if (!setting) return -224;
    // Headless (no display): no view to apply a setting to. Where the keys are refused too: a Bode
    // sweep's settings, a calibration, AutoSetup, a shutdown or Recovery.
#if defined(OPENOSC_LITE)
    if (!uiReady_ || data_.zeroBusy() || data_.interleaveMeasurement().active() || autoBusy() ||
#else
    if (!uiReady_ || data_.zeroBusy() || data_.interleaveMeasurement().active() || autoBusy() || bodeOwns() ||
#endif
        shutdown_ != ShutdownAction::None || recoveryPending_) return -221;
    const bool runMode = SettingPaths::runMode(*setting);
    Preferences chosen;
    bool changes = false;
    if (const auto status = SettingPaths::choose(prefs_, *setting, value, chosen, changes); status != SettingPaths::Status::Ok) return code(status);
    // A language rebuilds every view: an open panel's menu would go while its keys still lead to it.
    if (chosen.language != prefs_.language && panel_ != Panel::None) return -221;
    // An unconfirmed Settings edit is undone first, never applied with this: the value on what remains.
    if (state_.settingsOpen && dropEdit(now)) {
        if (const auto status = SettingPaths::choose(prefs_, *setting, value, chosen, changes); status != SettingPaths::Status::Ok) return code(status);
    }
    // Channel and Acquisition commit a whole request. Give a local edit priority, and refresh
    // the request held by a browsing panel after applying a new capture setting.
    const bool restarts = SettingPaths::capture(*setting) &&
                          (changes || (runMode && chosen.scope.runMode != ClockControl::activeMode()));
    ui::ScopeEditor *shown = nullptr;
    if (restarts && panel_ == Panel::Acquisition) shown = &acquisitionEditor_;
    if (restarts && panel_ == Panel::Channel) shown = &channelEditor_;
    if (shown && navigator_.mode() != ui::PropertyNavigator::Mode::Browse) return -221;
    // As CHAN:SCAL: this session's kept record does not hold back the capture the change restarts.
    if (restarts) request.releaseCapture();
    applySettings(chosen, now, runMode);
    if (state_.settingsOpen) showSettings();
    if (shown) {
        shown->begin(data_.scopeRequest(), view_.waveform().options(), shown->channel());
        showScopeMenu(); // As its keys show it.
    }
    // The setter's own refusal (run mode, interleave, record memory, a language without its fonts): the
    // setting in force stays, and says so.
    if (!SettingPaths::same(prefs_, chosen, *setting)) return -221;
    if (runMode && ClockControl::activeMode() != chosen.scope.runMode) return -221; // Saved, but not running.
    return 0;
}
} // namespace openosc
