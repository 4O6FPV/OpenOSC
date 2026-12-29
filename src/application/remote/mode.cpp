#include "openosc/application/controller.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/platform/power.hpp"
#include "openosc/platform/clocks.hpp"

namespace openosc {
// Remote keeps the profile that runs, and a host may change it as in Standalone. The HSI fallback has
// no USB data: no Remote on it.
bool ApplicationController::setRemote(bool enabled, const char *left) {
    // Without a UI the keys are locked anyway; leaving Remote then means bringing the display up.
    if (enabled == remote_ && (enabled || uiReady_)) return true;
#if defined(OPENOSC_LITE)
    if (shots_.busy() || data_.dmmBusy() || data_.zeroBusy() || panel_ == Panel::InterleaveMatch) return false;
#else
    if (recorder_ || shots_.busy() || data_.scopeRecording() || data_.dmmBusy() || data_.zeroBusy() || panel_ == Panel::InterleaveMatch) return false;
#endif
    const auto now = Board::milliseconds(); if (!cancelAuto(now)) return false;
#if !defined(OPENOSC_LITE)
    if (enabled && panel_ == Panel::Bode) finishBode(now, Tooltip::Done, nullptr); // Restored before the host takes over.
    if (enabled && bodeOwns()) return false; // Its restore refused (busy) or unconfirmed: tried again, then Remote.
#endif
    if (enabled) {
#if defined(OPENOSC_LITE)
        if (images_.clearing()) return false;
#else
        if (images_.clearing() || (captures_ && captures_->clearing()) || logsClearing()) return false;
#endif
        // Refused before anything is cancelled.
        if (imageReader_.busy() || recoveryPending_ || shutdown_ != Shutdown::None || ClockControl::activeMode() >= RunModeCount)
            return false;
        // The local panels, menus and image view close (their keys are locked); the display stays on.
        imageReader_.cancel(); imageShowing_ = false;
        dropEdit(now);
        panel_ = Panel::None; state_.settingsOpen = false;
        remote_ = true;
        if (uiReady_) { view_.measurement(state_); dataRefresh_ = true; }
    } else {
        if (!uiReady_) { // The headless fallback: the display is brought up now.
            uiReady_ = display_.initialize();
            if (!uiReady_) return false;
#if defined(OPENOSC_LITE)
            themes_.loadBuiltin();
#else
            if (prefs_.useBuiltinTheme()) themes_.loadBuiltin();
            else themes_.reload();
#endif
            buildView();
            display_.enabled(true);
        }
        remote_ = false;
        idle_.activity(now); dimmed_=false;
        applyBrightness();
        dataRefresh_ = true; view_.measurement(state_);
        if (left) view_.notify(Tooltip::Done, left, now);
    }
    return true;
}
} // namespace openosc
