#pragma once
#include "openosc/measurement/dmm/function.hpp"
#include "openosc/measurement/dmm/ranges.hpp"
#include "openosc/measurement/dmm/resolution.hpp"
#include "openosc/measurement/dmm/scale.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace openosc::dmm {
// A DMM reading that moved enough to count as activity (GitHub #169, Settings > Power > Wake on
// measurement): a fresh valid reading at least Percent of its scale from the reference, the last
// reading that counted or the baseline. The reference then moves to it, so a slow drift counts once
// each time it has gone that far, and quiet packets or a reading seen again (the same sequence) never
// count again. The scale is the range's full scale (Ranges::current, the range the packet reports).
// On one scale (one range, one quantum) the comparison is in the reading's own counts
// (Resolution::quantum), so the threshold is exact: ceil(full scale counts / 10), 2500 counts of the
// 2.5 V range, 1000 of 9.999 nF.
// A new baseline, without activity: the first reading, another function, input or meter REL, and the
// first reading after anything not usable. Not usable (the baseline is dropped): a reading the caller
// marks so (stale, an unconfirmed selection, HOLD of either kind, a thermocouple), an unreadable one,
// no scale (temperature, an unknown function), above its scale, and the DC/AC millivolt functions,
// whose open inputs pick up static and mains (GitHub #169's reports).
// Voltage and current: another range is a new baseline, and OL or a blank is not usable.
// The Ohm key group (GitHub #460: resistance, continuity, the diode, capacitance): resistance,
// continuity and the diode read OL with open probes, and AUTO lands a part in another range. There:
// - OL is a state: a value after it (a probe short, a part) or OL after a value is activity; OL
//   after OL, in any range, is not. Where the OL packet and the value name the same range
//   (resistance, capacitance), OL stands for that range's full scale (with its sign), compared in SI
//   as across ranges: a reading that flickers to OL at the top of its range is no activity (GitHub
//   #522). OL and a value in different or unknown ranges stay activity (a probe hunting on OL meets
//   a part in the next range).
// - Another range or quantum is compared in SI against the larger of the two thresholds; a smaller
//   move (a reading at a range boundary, the same reading in other decimals) takes the new scale's
//   reading as the reference without activity.
// - A blank or dashes (no number yet, as while ranging) keeps the reference.
// - Continuity has no range: the board's display counts in its quantum. The diode: its 3.3 V
//   (DiodeScale).
class ActivityDetector {
public:
    static constexpr unsigned Percent = 10;
    // True when `reading` is activity. `usable`: the caller's verdict on its freshness and display
    // (a fresh OL or blank is usable: this detector decides what it means for its function).
    bool observe(const Result &reading, bool usable) {
        // An unusable reading drops the baseline at once, even when its packet was seen before (the
        // last packet going stale, HOLD): that packet then stays seen, so it never reseeds or counts.
        if (!usable) { armed_ = false; seen_ = true; sequence_ = reading.sequence; return false; }
        if (seen_ && reading.sequence == sequence_) return false; // Each packet once.
        seen_ = true;
        sequence_ = reading.sequence;
        if (reading.primary.status == DataStatus::NoReading && ohmGroup(Functions::identify(reading)))
            return false; // The reference stays.
        State state;
        if (!measure(reading, state)) { armed_ = false; return false; }
        if (!armed_ || !(state.signature == reference_.signature)) {
            armed_ = true; reference_ = state;
            return false;
        }
        const bool moved = activity(reference_, state);
        // On one scale a smaller move keeps the reference, so a drift adds up to the threshold.
        if (moved || !sameScale(reference_, state)) reference_ = state;
        return moved;
    }
    void reset() { seen_ = armed_ = false; }
    bool armed() const { return armed_; } // A baseline is held (tests).

    static bool excluded(Function function) { return function == Function::MillivoltsDc || function == Function::MillivoltsAc; }
    // The functions whose OL is a state of the probes and whose AUTO ranges follow a part (GitHub #460).
    static bool ohmGroup(Function function) { return Functions::group(function) == CommandGroup::ResistanceGroup; }

private:
    struct Signature { // Compact: the controller keeps one detector (DTCM).
        uint8_t function = uint8_t(Function::Unknown), range = 0; // range: 0 in the Ohm group.
        bool current = false, relative = false;
        bool operator==(const Signature &o) const {
            return function == o.function && range == o.range && current == o.current && relative == o.relative;
        }
    };
    struct State {
        Signature signature;
        uint8_t range = 0;      // The Ranges index; 0 for continuity and the diode, which have none.
        bool overload = false;  // OL in the Ohm group: no counts; si = the signed full scale when ranged.
        bool ranged = false;    // A value, or an OL whose range is known (Ranges::current).
        int32_t counts = 0, threshold = 0; // In `quantum`.
        double si = 0, quantum = 0, thresholdSi = 0;
    };
    // Both values in one range and one quantum, or both OL.
    static bool sameScale(const State &a, const State &b) {
        return a.overload == b.overload && a.range == b.range && a.quantum == b.quantum;
    }
    static bool activity(const State &from, const State &to) {
        if (from.overload && to.overload) return false;
        // OL against a value compares as the range's full scale only within that one known range: an
        // open probe reports OL while it hunts, and the next range's real reading is contact.
        if ((from.overload || to.overload) && !(from.ranged && to.ranged && from.range == to.range)) return true;
        if (!from.overload && !to.overload && sameScale(from, to)) {
            const int32_t moved = to.counts > from.counts ? to.counts - from.counts : from.counts - to.counts;
            return moved >= to.threshold;
        }
        // Each threshold is a whole number of its own quantum; the margin only absorbs the SI rounding.
        const double threshold = std::max(from.thresholdSi, to.thresholdSi);
        return std::fabs(to.si - from.si) >= threshold * (1 - 1e-9);
    }
    static bool measure(const Result &reading, State &state) {
        const Function function = Functions::identify(reading);
        if (function == Function::Unknown || excluded(function)) return false;
        const bool group = ohmGroup(function);
        state.signature.function = uint8_t(function);
        state.signature.current = reading.currentInput;
        state.signature.relative = reading.peerRelative;
        if (reading.primary.status == DataStatus::Overload) {
            if (!group) return false;
            state.overload = true;
            unsigned index = 0;
            const bool rangeless = function == Function::Continuity || function == Function::Diode;
            const RangeInfo *range = rangeless ? nullptr : Ranges::current(reading, &index);
            if (range && std::isfinite(range->maximumSi) && range->maximumSi > 0) {
                state.ranged = true;
                state.range = uint8_t(index);
                state.si = reading.mainText[0] == '-' ? -range->maximumSi : range->maximumSi;
                state.thresholdSi = range->maximumSi * Percent / 100;
            }
            return true;
        }
        if (!reading.primary.valid() || !std::isfinite(reading.primary.si)) return false;
        const double quantum = Resolution::of(reading).quantum();
        if (!(quantum > 0) || !std::isfinite(quantum)) return false;
        double maximumSi = 0;
        unsigned index = 0;
        if (function == Function::Continuity) maximumSi = BoardScale.fullScale * quantum;
        else if (function == Function::Diode) maximumSi = DiodeScale.fullScale * 1e-3; // DiodeDecimals: mV counts.
        else if (const RangeInfo *range = Ranges::current(reading, &index)) maximumSi = range->maximumSi;
        if (!std::isfinite(maximumSi) || !(maximumSi > 0)) return false;
        // Above the scale in whole counts: the decoded value and the range literal may differ by an
        // ULP at full scale (9.999 mF), which rounding to counts removes.
        const double full = std::round(maximumSi / quantum);
        const double scaled = std::round(reading.primary.si / quantum);
        if (!(full >= Percent && full < 1e9) || !std::isfinite(scaled) || !(std::fabs(scaled) <= full)) return false;
        state.range = uint8_t(index);
        state.ranged = function != Function::Continuity && function != Function::Diode;
        state.signature.range = group ? 0 : uint8_t(index);
        state.counts = int32_t(scaled); // |scaled| <= full < 1e9.
        state.threshold = (int32_t(full) + int32_t(Percent) - 1) / int32_t(Percent);
        state.si = reading.primary.si;
        state.quantum = quantum;
        state.thresholdSi = state.threshold * quantum;
        return true;
    }
    State reference_;
    uint32_t sequence_ = 0;
    bool seen_ = false, armed_ = false;
};
} // namespace openosc::dmm
