#include "openosc/acquisition/auto_setup.hpp"
#include <algorithm>
#include <cmath>

namespace openosc::scope {
// A few excursions can span many codes on the most sensitive range. Use the
// whole record's AC power, retaining a DC level relative to the calibrated zero.
bool AutoSetup::atNoiseFloor(const SignalSummary &s, const ChannelMetadata &channel) {
    constexpr double FloorCodes = 4;
    return channel.millivoltsPerDivision == VoltageRanges::millivolts(0) &&
           (channel.coupling == Coupling::Ac || std::abs(s.mean - channel.zeroCode) < FloorCodes) &&
           s.rms * s.rms - s.mean * s.mean < FloorCodes * FloorCodes;
}

void AutoSetup::begin(const ScopeRequest &request,unsigned channel,uint32_t now,uint8_t verticalDivisions,bool keepOffset) {
    original_=trial_=request;
    verticalDivisions_ = std::max<uint8_t>(2, verticalDivisions);
    keepOffset_ = keepOffset;
    minimumRange_[0] = minimumRange_[1] = 0;
    // The source: the trigger's own channel while it is enabled (the one the user triggers on, whatever
    // channel the keys select now), else the selected one, else the enabled one.
    const unsigned source=unsigned(request.trigger.channel);
    channel_=source<2 && request.frontend.enabled[source] ? source
           : channel<2 && request.frontend.enabled[channel] ? channel : request.frontend.enabled[0] ? 0 : 1;
    trial_.trigger.mode=TriggerMode::Auto;
    if (trial_.trigger.qualified()) trial_.trigger.edge=Edge::Rising; // Use the default slope when switching to edge triggering.
    trial_.trigger.type=TriggerType::Edge;
    trial_.trigger.holdoffUs=0; // Made for the signal before.
    trial_.trigger.channel=Channel(channel_); trial_.trigger.level=0;
    // Start independently of a previous20s/div or10ns/div window.
    // Trials keep the record budget: DataAccess captures them into its own trial area at a fixed
    // depth, so the record on show (and a HOLD to return to) stays untouched.
    trial_.timebaseNs=SurveyTimebaseNs;
    trial_.rollAuto=false;
    for (unsigned c=0;c<2;++c) if (trial_.frontend.enabled[c]) {
        trial_.frontend.range[c]=VoltageRanges::Count-1;
        if (!keepOffset_) trial_.frontend.position[c]=80;
    }
    state_=State::Searching; attempts_=0; hasSequence_=timing_=verified_=provisional_=counterRejected_=false;
    counterWait_=CounterWait::None;
    totalDeadline_=now+600000;
    changed(now);
}
bool AutoSetup::changed(uint32_t now) {
    // Each finite trial gets its actual capture duration plus2s for settling,
    // snapshot copy and foreground work. The longest supported window is200s.
    deadline_=now+recordMs()+2000;
    appliedAt_=now; if (counterWait_==CounterWait::Waiting) counterWait_=CounterWait::None;
    if (++attempts_>64) { state_=State::Timeout; return false; }
    return true;
}
void AutoSetup::tick(uint32_t now) {
    if (active() && (int32_t(now-deadline_)>=0 || int32_t(now-totalDeadline_)>=0)) state_=State::Timeout;
}
void AutoSetup::complete() {
    trial_.rollAuto=original_.rollAuto;
    state_=State::Complete;
}
bool AutoSetup::observe(const FrameView &frame,uint32_t now,const CounterSnapshot *counters) {
    tick(now);
    if (!active() || !frame.valid() || (hasSequence_ && sequence_==frame.metadata().sequence)) return false;
    const auto &metadata=frame.metadata();
    if (metadata.timebaseNs && metadata.timebaseNs!=trial_.timebaseNs) return false;
    for (unsigned c=0;c<2;++c) if (trial_.frontend.enabled[c]) {
        if (!metadata.channels[c].calibrated) { state_=State::Uncalibrated; return false; }
        if (metadata.channels[c].millivoltsPerDivision!=VoltageRanges::millivolts(trial_.frontend.range[c]) ||
            metadata.channels[c].coupling!=trial_.frontend.coupling[c] ||
            metadata.channels[c].analogPosition!=trial_.frontend.position[c]) return false;
    }
    sequence_=metadata.sequence; hasSequence_=true;
    SignalSummary summaries[2]; uint8_t usable=0;
    if (vertical(frame,summaries,usable)) {
        // Successive short surveys can see different parts of a slow wave. In that case the
        // range or offset may change on every trial, starving timing() of a settled record.
        // After the initial gain adjustment, give a partial cycle a longer survey as well.
        const auto &s=summaries[channel_];
        if (attempts_>=3 && !provisional_ && trial_.timebaseNs==SurveyTimebaseNs &&
            (usable&(1U<<channel_)) && s.maximum-s.minimum>=4 &&
            periodicity(frame,Channel(channel_),{s.minimum,s.maximum,true}).edges<2)
            trial_.timebaseNs*=10;
        timing_=false;
        return changed(now);
    }
    if (!active()) return false;
    if (!usable) { state_=State::NoSignal; return false; }
    // The level and the edge bands come from the bulk of the codes: one spike must not lift the
    // middle above a square wave, while a train of narrow pulses stays the signal (SignalBands).
    SignalBand bands[2];
    SignalBands::measure(frame,bands);
    Periodicity periodic[2];
    for (unsigned c=0;c<2;++c) if ((usable&(1U<<c)) && bands[c].valid) {
        periodic[c]=periodicity(frame,Channel(c),bands[c]);
        periodic[c].noiseFloor = !periodic[c].coherent && atNoiseFloor(summaries[c], metadata.channels[c]);
    }
    // Prefer the trigger channel. Switch away from a flat trace or ADC noise floor
    // when the other channel has a signal, and prefer a periodic trace over noise.
    // Fewer than two edges can indicate a slow signal. Let timing() widen its window.
    const unsigned previousChannel=channel_;
    if (!(usable&(1U<<channel_))) channel_=usable&1 ? 0 : 1;
    const unsigned other=channel_^1;
    const auto noise=[&](unsigned c) { return !periodic[c].coherent && periodic[c].edges>=SlowEdges; };
    const auto floor=[&](unsigned c) { return periodic[c].noiseFloor && periodic[c].edges>=2; };
    if ((usable&(1U<<other)) &&
        !floor(other) &&
        ((periodic[other].coherent && noise(channel_)) ||
         floor(channel_) ||
         (summaries[channel_].maximum-summaries[channel_].minimum<4 && summaries[other].maximum-summaries[other].minimum>=4)))
        channel_=other;
    trial_.trigger.channel=Channel(channel_);
    const auto &band=bands[channel_];
    if (!band.valid) return false;
    const int16_t level=levelOf(band);
    const bool sourceChanged=channel_!=previousChannel;
    if (sourceChanged) { provisional_=counterRejected_=false; counterWait_=CounterWait::None; }
    if (!timing_ || sourceChanged) {
        timing_=true; verified_=false;
        if (trial_.trigger.level!=level || sourceChanged) { trial_.trigger.level=level; return changed(now); }
    }
    return timing(band,periodic[channel_],metadata.samplesPerSecond.value(),now,counters);
}
AutoSetup::Periodicity AutoSetup::periodicity(const FrameView &frame,Channel channel,const SignalBand &band) {
    // Edges between 30 % and 70 % of the band; the period is the one most of them agree on.
    EdgeScanner edges;
    edges.begin(band.low,band.high,EdgeScanner::laneBurst(frame.metadata()));
    edges.scan(frame,channel);
    Periodicity result;
    result.edges=edges.edges();
    result.coherent=edges.votedFrequency(frame.metadata().samplesPerSecond.value(),result.hertz);
    if (!result.coherent) result.hertz=0;
    return result;
}
int16_t AutoSetup::levelOf(const SignalBand &band) { return int16_t(std::clamp((int(band.low)+band.high)/2,-127,126)); }
} // namespace openosc::scope
