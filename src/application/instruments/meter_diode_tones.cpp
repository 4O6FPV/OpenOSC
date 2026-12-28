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
constexpr uint16_t Pitch = companion::Beeper::DefaultHz; // Played at Settings > Wireless Module > Beeper's pitch (Link::scaled).
constexpr Note ShortHold{Pitch, 1200};
constexpr uint32_t HoldRefreshMs = 300;
static_assert(HoldRefreshMs < ShortHold.durationMs);
constexpr Note ShortNotes[] = {{Pitch, 400}};
constexpr Note JunctionNotes[] = {{Pitch, 120}};
constexpr Note SchottkyNotes[] = {{Pitch, 90}, {0, 90}, {Pitch, 90}};
// `notes` at the chosen pitch (Settings > Wireless Module > Beeper).
template <size_t N> bool play(companion::Link &link, const Note (&notes)[N]) {
    Note out[N];
    for (size_t i = 0; i < N; ++i) out[i] = link.scaled(notes[i]);
    return link.playBuzzer(out, N, false);
}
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
        const Note hold = link.scaled(ShortHold);
        if ((!diodeHoldQueued_ || uint32_t(now - diodeHoldAt_) >= HoldRefreshMs) && link.holdBuzzer(&hold)) {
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
    case Tone::Short: queued = play(link, ShortNotes); break;
    case Tone::Junction: queued = play(link, JunctionNotes); break;
    case Tone::Schottky: queued = play(link, SchottkyNotes); break;
    default: return;
    }
    if (queued) diodeTones_.played();
#else
    (void)now;
#endif
}
} // namespace openosc
