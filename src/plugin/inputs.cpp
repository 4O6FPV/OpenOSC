#if OPENOSC_PLUGINS
#include "openosc/plugin/inputs.hpp"
#include "openosc/measurement/dmm/function.hpp"
#include <cmath>

namespace openosc::plugin {
namespace {
constexpr uint64_t StaleUs = 2000000; // As SCPI's readings (InstrumentBackend::meterStatus).

bool measures(uint8_t source, dmm::Function function) {
    using F = dmm::Function;
    switch (source) {
    case OSC_SOURCE_DC_VOLTAGE: return function == F::VoltageDc || function == F::MillivoltsDc;
    case OSC_SOURCE_AC_VOLTAGE: return function == F::VoltageAc || function == F::MillivoltsAc;
    case OSC_SOURCE_DC_CURRENT: return function == F::CurrentDc || function == F::MilliampsDc;
    case OSC_SOURCE_AC_CURRENT: return function == F::CurrentAc || function == F::MilliampsAc;
    case OSC_SOURCE_RESISTANCE: return function == F::Resistance;
    case OSC_SOURCE_CAPACITANCE: return function == F::Capacitance;
    case OSC_SOURCE_FREQUENCY: // The second reading of the AC functions.
        return measures(OSC_SOURCE_AC_VOLTAGE, function) || measures(OSC_SOURCE_AC_CURRENT, function);
    case OSC_SOURCE_TEMPERATURE: return function == F::Temperature;
    case OSC_SOURCE_CONTINUITY: return function == F::Continuity;
    default: return false;
    }
}
const char *selection(uint8_t source) {
    static constexpr const char *lines[] = {
        "Select DC V on the DMM", "Select AC V on the DMM", "Select DC A on the DMM", "Select AC A on the DMM",
        "Select resistance on the DMM", "Select capacitance on the DMM", "Select AC V or AC A on the DMM",
        "Select temperature on the DMM", "Select continuity on the DMM"};
    static_assert(sizeof lines / sizeof *lines == OSC_SOURCE_CONTINUITY);
    return lines[source - 1]; // Checked with the package.
}
// The channel of a record; nullptr: it has none.
const scope::ChannelMetadata *recorded(const scope::FrameMetadata &record, uint8_t source) {
    const auto &channel = record.channels[source - OSC_SOURCE_SCOPE_CH1];
    const bool taken = source == OSC_SOURCE_SCOPE_CH2 && record.layout == scope::Layout::InterleavedCh1; // Its converter reads CH1.
    return channel.enabled && !taken ? &channel : nullptr;
}
// ChannelMetadata::volts as a line over the unsigned codes. Uncalibrated: left alone.
void line(const scope::ChannelMetadata &channel, double &perCode, double &offset) {
    double zero = 0, next = 0;
    if (!channel.volts(-128, zero) || !channel.volts(-127, next) || !(next > zero)) return;
    offset = zero;
    perCode = channel.voltsPerCode * channel.probeNumerator / channel.probeDenominator;
}
} // namespace

const char *meterInput(const dmm::Session &meter, uint64_t nowUs, uint8_t source, double &x) {
    // Contact is live even when the user has frozen the main digits.
    const auto &result = source == OSC_SOURCE_CONTINUITY ? meter.latest() : meter.displayed();
    const auto status = meter.status(nowUs, StaleUs);
    if (status == DataStatus::NoData || status == DataStatus::Stale) return "Waiting for a DMM reading";
    if (!measures(source, meter.reported(result))) return selection(source);
    if (result.peerRelative || meter.relative().matches(result)) return "Turn REL off on the DMM";
    const auto &value = source == OSC_SOURCE_FREQUENCY ? result.secondary : result.primary;
    if (value.status == DataStatus::Overload) return "The reading is over range";
    if (!value.valid() || (source == OSC_SOURCE_FREQUENCY && value.quantity != Quantity::Frequency)) return "Waiting for a DMM reading";
    x = value.si;
    return nullptr;
}
const char *scopeInput(const scope::FrameMetadata &record, uint8_t source, OscInput &input) {
    const auto *channel = recorded(record, source);
    if (!channel)
        return source == OSC_SOURCE_SCOPE_CH1 ? "CH1 is off in this record" : "CH2 is off in this record";
    if (!record.samples || !record.samplesPerSecond.valid()) return "Waiting for a Scope record";
    input.sequence = record.sequence;
    input.total = record.samples;
    input.channel = source;
    input.trigger = record.triggered ? record.triggerIndex : OSC_NO_TRIGGER;
    input.sample_rate = record.samplesPerSecond.value();
    input.seconds_per_div = double(record.timebaseNs) * 1e-9;
    if (channel->probeKind == scope::ProbeKind::Current) input.flags = OSC_INPUT_AMPERES;
    line(*channel, input.volts_per_code, input.volts_offset);
    return nullptr;
}
void otherInput(const scope::FrameMetadata &record, uint8_t source, OscContext &context) {
    const auto *channel = recorded(record, otherChannel(source));
    if (!channel) return;
    context.flags |= OSC_CONTEXT_OTHER;
    line(*channel, context.other_per_code, context.other_offset);
}
bool scopeSamples(const scope::FrameView &frame, uint8_t source, uint32_t first, uint32_t count, uint8_t *codes) {
    auto cursor = frame.cursor(scope::Channel(source - OSC_SOURCE_SCOPE_CH1), first);
    return cursor.run(count, [&](int16_t code) __attribute__((always_inline)) { *codes++ = uint8_t(code + 128); }) == count;
}
} // namespace openosc::plugin
#endif
