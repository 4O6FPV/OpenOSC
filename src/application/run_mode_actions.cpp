#include "openosc/application/controller.hpp"
#if OPENOSC_PLUGINS
#include "openosc/application/plugin_capture.hpp"
#endif
#include "openosc/platform/clocks.hpp"
#include "openosc/platform/power.hpp"
#include "openosc/platform/usb_trace.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/platform/watchdog.hpp"
#include "openosc/usb/instrument_usb.hpp"
#ifdef OPENOSC_GD32H737
#include "openosc/companion/link.hpp"
#include "openosc/platform/interrupts.hpp"
#endif

namespace openosc {
namespace {
// The firmware's steps of a run-mode change: the data owners, PLL1, then the platform timers
// that are not data owners (backlight PWM, the USB trace sampler in trace builds).
class ClockSteps final : public RunModeSwitch::Steps {
public:
    ClockSteps(DataAccess &data, ReadoutScheduler &readouts, BootGuard *guard, BootConfirmation &confirmation)
        : data_(data), readouts_(readouts), guard_(guard), confirmation_(confirmation) {}
    ClockSuspend suspend() override {
#ifdef OPENOSC_GD32H737
        if (companion::link().clockBusy()) return ClockSuspend::Busy;
#endif
        readouts_.suspend(data_); // A background readout holds a frame lease; give it back first.
        return data_.suspendClockUsers();
    }
    // Arm before switching to the guarded profile. A failed start falls back to profile zero.
    bool prepare(uint32_t mode) override {
        if (mode != GuardedRunMode) return true;
        const bool armed = guard_ && guard_->arm();
        Watchdog::progress(); // A finished NOR step, written or not.
        return armed;
    }
    // A deliberate change away from an unconfirmed profile: "stopped", once. A
    // failed write leaves "starting" (conservative). An exit from a confirmed one writes nothing.
    void finished(uint32_t previous, uint32_t active) override {
#ifdef OPENOSC_GD32H737
        if (active != previous) companion::link().retime(TimerClock::apb2());
#endif
        if (!guard_ || !confirmation_.left(previous, active, GuardedRunMode)) return;
        guard_->stop();
        Watchdog::progress();
    }
    bool retime(uint32_t mode) override {
        const bool locked = ClockControl::selectPerformance(mode);
        PowerControl::retime(); // From whatever runs now, also after a failed attempt.
        usbtrace::start();
        return locked && ClockControl::activeMode() == mode;
    }
    bool resume() override { return data_.resumeClockUsers(); }
    uint32_t active() const override { return ClockControl::activeMode(); }
private:
    DataAccess &data_;
    ReadoutScheduler &readouts_;
    BootGuard *guard_;
    BootConfirmation &confirmation_;
};
// STM32 must detach before changing PLL1. GD32 keeps PLL1Q and the PHY
// running while switching PLL0P, so the host can keep its USB session.
class UsbLink final : public RunModeSwitch::Link {
public:
    explicit UsbLink(InstrumentUsb *usb) : usb_(usb) {}
    bool attached() const override { return usb_ && usb_->attached(); }
    void detach() override {
#ifndef OPENOSC_GD32H737
        usb_->stop();
#endif
    }
    void settle(uint32_t active) override {
        if (!usb_) return;
        usb_->followClock(active);
        if (!usb_->attached()) usb_->reattach(Board::milliseconds());
    }
private:
    InstrumentUsb *usb_;
};
bool runs(const RunModeSwitch::Result &result, uint32_t mode) {
    return result.active == mode && (result.settled() || result.outcome == RunModeSwitch::Outcome::ResumeFailed);
}
} // namespace
RunModeSwitch::Result ApplicationController::changeRunMode(uint32_t mode, uint32_t now) {
    const auto result = switchRunMode(mode, now);
    if (!runs(result, mode)) return result;
#if OPENOSC_PLUGINS
    if (pluginCapture_) pluginCapture_->clock.release(); // Chosen: it stays after the plugin.
#endif
    if (prefs_.scope.runMode != mode) {
        prefs_.scope.runMode = mode; // Saved to settings.json at power-off, no restart.
        changed(now);
    }
    return result;
}
RunModeSwitch::Result ApplicationController::switchRunMode(uint32_t mode, uint32_t now) {
    // Operations that time themselves or hold a file across polls finish first.
    if (autoBusy() || shots_.busy() || imageReader_.busy() || recoveryPending_ || shutdown_ != Shutdown::None)
        return {RunModeSwitch::Outcome::Refused, ClockControl::activeMode()};
    ClockSteps steps(data_, readouts_, guard_, guardConfirmation_);
    UsbLink link(usb_);
    const auto result = RunModeSwitch::change(steps, mode, link);
    // Armed and now running: confirmed after its stable time, like a boot on it.
    if (mode == GuardedRunMode && result.outcome != RunModeSwitch::Outcome::Unchanged && runs(result, mode)) guardConfirmation_.armed(now);
    readouts_.reset(data_); // Measurement caches and their timings start again.
    dataRefresh_ = true;
    return result;
}
} // namespace openosc
