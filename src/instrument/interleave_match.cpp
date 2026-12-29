#include "openosc/instrument/data_access.hpp"
#if OPENOSC_BOARD == 703
#include "openosc/calibration/interleave_match_wizard.hpp"
#include "openosc/platform/clocks.hpp"
#include "openosc/platform/interrupts.hpp"
#include "stm32h7xx.h"

namespace openosc {
void DataAccess::interleaveMatchCalibrating(bool on) {
    matchTimerHz_ = on ? TimerClock::apb1() : 0;
    matchClockChanges_ = ClockControl::changes();
}
DataStatus DataAccess::interleaveMatchReady() const {
#if defined(OPENOSC_LITE)
    if (interleaveMeasure_.active() || zeroBusy() || zeroBlocked_ || internalCapture() ||
#else
    if (interleaveMeasure_.active() || zeroBusy() || zeroBlocked_ || internalCapture() || recorder_.busy() ||
#endif
        scopeHeld_ || holdPending_ || !active_ || stopping_ || !scopeEnabled() ||
        generator_.enabled()) return DataStatus::Busy;
    if (matchTimerHz_ && ClockControl::changes() != matchClockChanges_) return DataStatus::InvalidArgument; // Stale clock.
    const uint32_t timerHz = matchTimerHz_ ? matchTimerHz_ : TimerClock::apb1();
    // A real factory record: the profile is bound to its CRC (the defaults' scale is no identity).
    if (!calibration_.valid() || (!factoryInterleave() && !interleaveOffsetAtClock(timerHz)) || !configuration_.channels[0].calibrated) return DataStatus::Uncalibrated;
    if (interleaveBlockers(request_, timerHz) || configuration_.layout != scope::Layout::InterleavedCh1 ||
        request_.rolling() || request_.trigger.mode != scope::TriggerMode::Auto ||
        configuration_.samplesPerSecond.value() != scope::SelectableInterleave::rate(timerHz) ||
        configuration_.samples < calibration::InterleaveMatchWizard::Points) return DataStatus::InvalidArgument;
    return interleaveHeadroom_ ? DataStatus::Overload : DataStatus::Ok;
}
DataStatus DataAccess::saveInterleaveMatch(uint32_t coreHz, const Rational &rate, const scope::ChannelMetadata &channel,
                                           const scope::InterleaveMatch &filter) {
    if (!matchTimerHz_ || interleaveMatchReady() != DataStatus::Ok) return DataStatus::Busy;
    return calibration::InterleaveMatchProfiles::save(coreHz, rate, channel, filter,
                                                      reinterpret_cast<const uint32_t *>(UID_BASE));
}
} // namespace openosc
#endif
