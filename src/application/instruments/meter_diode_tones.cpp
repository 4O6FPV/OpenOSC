#include "openosc/application/controller.hpp"
#if defined(__arm__) && OPENOSC_BOARD == 703
#include "openosc/companion/link.hpp"
#include <iterator>
#endif

namespace openosc {
#if defined(__arm__) && OPENOSC_BOARD == 703
namespace {
using Tone = dmm::DiodeTones::Tone;
using Note = companion::BuzzerNote;
constexpr uint16_t Pitch = 2700;
constexpr Note ShortHold{Pitch, 1200};
constexpr uint32_t HoldRefreshMs = 300;
static_assert(HoldRefreshMs < ShortHold.durationMs);
constexpr Note ShortNotes[] = {{Pitch, 400}};
constexpr Note JunctionNotes[] = {{Pitch, 120}};
constexpr Note SchottkyNotes[] = {{Pitch, 90}, {0, 90}, {Pitch, 90}};
} // namespace
#endif
bool ApplicationController::diodeTonesSilent() const {
#if defined(__arm__) && OPENOSC_BOARD == 703
    return !companion::link().buzzerStatus().available;
#else
    return false;
#endif
}
void ApplicationController::serviceDiodeTones(uint32_t now) {
#if defined(__arm__) && OPENOSC_BOARD == 703
    auto &link = companion::link();
    const auto buzzer = link.buzzerStatus();
    auto tone = Tone::None;
    if (!prefs_.meter.diodeTones || !buzzer.available || shutdown_ != Shutdown::None ||
        state_.mode != MeasurementMode::Multimeter || !data_.meterEnabled()) {
        diodeTones_ = {};
    } else {
        const auto &meter = data_.meter();
        const auto status = meter.status(data_.nowUs(), 2000000);
        const bool applicable = status != DataStatus::Stale && status != DataStatus::NoData &&
                                meterSelecting() == dmm::Function::Unknown && !meter.held() && !meter.holding() &&
                                !meter.relative().active() && !meter.live().peerRelative;
        tone = diodeTones_.update(meter.live(), applicable);
    }
    if (buzzer.holdAvailable && diodeTones_.shorting()) {
        if ((!diodeHoldQueued_ || uint32_t(now - diodeHoldAt_) >= HoldRefreshMs) && link.holdBuzzer(&ShortHold)) {
            diodeHoldQueued_ = true;
            diodeHoldAt_ = now;
            diodeTones_.played();
        }
        return;
    }
    if (diodeHoldQueued_) {
        if (!buzzer.holdAvailable || link.holdBuzzer(nullptr)) diodeHoldQueued_ = false;
        return;
    }
    bool queued;
    switch (tone) {
    case Tone::Short: queued = link.playBuzzer(ShortNotes, std::size(ShortNotes), false); break;
    case Tone::Junction: queued = link.playBuzzer(JunctionNotes, std::size(JunctionNotes), false); break;
    case Tone::Schottky: queued = link.playBuzzer(SchottkyNotes, std::size(SchottkyNotes), false); break;
    default: return;
    }
    if (queued) diodeTones_.played();
#else
    (void)now;
#endif
}
} // namespace openosc
