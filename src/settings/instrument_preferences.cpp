#include "openosc/settings/instrument_preferences.hpp"
#include "openosc/settings/run_mode.hpp"
#include "openosc/acquisition/measurements.hpp"
#include "openosc/acquisition/probe_attenuation.hpp"

namespace openosc {
bool ScopePreferences::valid() const {
    if (!scope::RecordBudget::valid(recordPoints) || (!enabled[0] && !enabled[1]) ||
        triggerSource > 1 || triggerEdge > 1 || triggerMode > 2 || triggerPosition>1000 || triggerReject>1 ||
#if defined(OPENOSC_LITE)
        triggerType > unsigned(scope::TriggerType::Transition) || triggerCondition > 4 || // No Video trigger.
#else
        triggerType > 4 || triggerCondition > 4 || triggerVideo > 15 || triggerVideoEvent() > 4 || triggerVideoLine < 1 ||
        triggerVideoLine > scope::TriggerSettings::videoLines(scope::VideoStandard(triggerVideoStandard())) ||
#endif
        triggerMinimumNs < scope::TriggerSettings::MinimumNs || triggerMinimumNs > scope::TriggerSettings::MaximumNs ||
        triggerMaximumNs < scope::TriggerSettings::MinimumNs || triggerMaximumNs > scope::TriggerSettings::MaximumNs ||
        (triggerHoldoffUs && (triggerHoldoffUs < scope::TriggerSettings::MinimumHoldoffUs || triggerHoldoffUs > scope::TriggerSettings::MaximumHoldoffUs)) ||
        !measurements.valid() ||
        runMode>=RunModeCount || rollAuto>1 || longerRecord > 1 || interleave>(board::Current::Features.interleaveControl() ? 2U : 1U) ||
#if defined(OPENOSC_LITE)
        factoryRecordFormat>3 || !arrangement.valid() || !appearance.valid() || !keys.valid() || probeKindBits) return false;
#else
        factoryRecordFormat>3 || !arrangement.valid() || !appearance.valid() || !decoder.valid() || !keys.valid() ||
        probeKindBits > 3) return false;
#endif
    for (unsigned c = 0; c < 2; ++c) {
        if (enabled[c] > 1 || coupling[c] > 1 || position[c] > 160 ||
            !scope::ProbeRatio{probeNumerator[c], probeDenominator[c]}.valid()) return false;
#if !defined(OPENOSC_LITE)
        if (otherProbe[c] != scope::ProbeRatio{} && !otherProbe[c].valid()) return false;
#endif
    }
    return true;
}
} // namespace openosc
