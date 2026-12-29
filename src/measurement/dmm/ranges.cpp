#include "openosc/measurement/dmm/ranges.hpp"
#include <cmath>
#include <cstring>

namespace openosc::dmm {
namespace {
// Nominal full scales from the manufacturer manuals' multimeter specifications: ZT-703S pp. 32-34
// (25000 counts), ZT-706S pp. 32-34 (66000 counts; its 6.6000 V row belongs to AC V, the row that
// AC V's accuracy is centred on, as DC V's). They describe the reported range; they are not
// calibration gains. Neither manual lists a uA range, nor ranges for diode and continuity.
// The decimals are those of the controller's packets, which tell the ranges apart. They are the manual's
// but in the ZT703S's 25 MOhm range: the manual prints 25.000, the packets have two decimals, in a value
// ("1.00" on 1 MOhm, GitHub #773) as in OL (ff001061eb00000000000000feffff0e50ba, captured).
struct Table { const RangeInfo *values; unsigned count; };
template<size_t N> constexpr Table table(const RangeInfo (&values)[N]) { return {values, N}; }
constexpr RangeInfo capacitance[] = {{"nF",3,9.999e-9},{"nF",2,99.99e-9},{"nF",1,999.9e-9}, // Both manuals.
    {"uF",3,9.999e-6},{"uF",2,99.99e-6},{"uF",1,999.9e-6},{"mF",3,9.999e-3},{"mF",2,99.99e-3}};
namespace zt703s {
constexpr RangeInfo voltsDc[] = {{"V",4,2.5},{"V",3,25},{"V",2,250},{"V",1,1000}};
constexpr RangeInfo voltsAc[] = {{"V",4,2.5},{"V",3,25},{"V",2,250},{"V",1,750}};
constexpr RangeInfo millivolts[] = {{"mV",3,.025},{"mV",2,.25}};
constexpr RangeInfo amps[] = {{"A",4,2.5},{"A",3,10}};
constexpr RangeInfo milliamps[] = {{"mA",3,.025},{"mA",2,.25}};
constexpr RangeInfo resistance[] = {{"Ohm",2,250},{"kOhm",4,2500},{"kOhm",3,25000},{"kOhm",2,250000},
    {"MOhm",4,2500000},{"MOhm",2,25000000},{"MOhm",1,250000000}};
}
namespace zt706s {
constexpr RangeInfo voltsDc[] = {{"V",4,6.6},{"V",3,66},{"V",2,660},{"V",1,1000}};
constexpr RangeInfo voltsAc[] = {{"V",4,6.6},{"V",3,66},{"V",2,660},{"V",1,750}};
constexpr RangeInfo millivolts[] = {{"mV",3,.066},{"mV",2,.66}};
constexpr RangeInfo amps[] = {{"A",4,6.6},{"A",3,10}};
constexpr RangeInfo milliamps[] = {{"mA",3,.066},{"mA",2,.66}};
constexpr RangeInfo resistance[] = {{"Ohm",2,660},{"kOhm",4,6600},{"kOhm",3,66000},{"kOhm",2,660000},
    {"MOhm",4,6600000},{"MOhm",3,66000000}};
}
struct Model { Table voltsDc, voltsAc, millivolts, amps, milliamps, resistance; };
constexpr Model Zt703s{table(zt703s::voltsDc), table(zt703s::voltsAc), table(zt703s::millivolts),
                       table(zt703s::amps), table(zt703s::milliamps), table(zt703s::resistance)};
constexpr Model Zt706s{table(zt706s::voltsDc), table(zt706s::voltsAc), table(zt706s::millivolts),
                       table(zt706s::amps), table(zt706s::milliamps), table(zt706s::resistance)};
const Model &model(board::DmmCounts counts) { return counts == board::DmmCounts::Counts66000 ? Zt706s : Zt703s; }
Table of(const Model &m, Function f) {
    switch (f) {
    case Function::VoltageDc: return m.voltsDc;
    case Function::VoltageAc: return m.voltsAc;
    case Function::MillivoltsDc: case Function::MillivoltsAc: return m.millivolts;
    case Function::CurrentDc: case Function::CurrentAc: return m.amps;
    case Function::MilliampsDc: case Function::MilliampsAc: case Function::CurrentLoop: return m.milliamps;
    case Function::Resistance: return m.resistance;
    case Function::Capacitance: return table(capacitance);
    default: return {nullptr, 0};
    }
}
}
const RangeInfo *Ranges::list(Function f, board::DmmCounts counts, unsigned &count) {
    const auto t = of(model(counts), f);
    count = t.count; return t.values;
}
const RangeInfo *Ranges::list(Function f, unsigned &count) { return list(f, board::Current::Features.dmmCounts, count); }
const RangeInfo *Ranges::current(const Result &result, unsigned *index) {
    unsigned count; const auto *ranges = list(Functions::identify(result), count);
#if !defined(OPENOSC_LITE)
    if (result.clamp.active()) { // Its unit and decimals are the clamp's.
        if (result.clamp.range >= count) return nullptr;
        if (index) *index = result.clamp.range;
        return ranges + result.clamp.range;
    }
#endif
    unsigned decimals = result.decimals;
    if (decimals == 255 && result.primary.valid()) {
        const char *dot = std::strchr(result.mainText, '.');
        if (dot) decimals = std::strlen(dot + 1);
    }
    for (unsigned i = 0; i < count; ++i)
        if (ranges[i].decimals == decimals && !std::strcmp(result.unit, ranges[i].unit)) {
            if (index) *index = i;
            return ranges + i;
        }
    return nullptr;
}
double Ranges::fullScale(const Result &result, unsigned *index) {
    const auto *range = current(result, index);
#if defined(OPENOSC_LITE)
    return range ? range->maximumSi : 0;
#else
    return range ? range->maximumSi * CurrentClamp::amperesPerVolt(result.clamp.scale) : 0;
#endif
}
bool Ranges::choose(Function function, double maximumSi, unsigned &index) {
    if (!std::isfinite(maximumSi) || maximumSi <= 0) return false;
    unsigned count; const auto *ranges = list(function, count);
    for (unsigned i = 0; i < count; ++i) if (ranges[i].maximumSi >= maximumSi) { index = i; return true; }
    return false;
}
bool RangeSelector::request(unsigned index, const Result &latest, uint32_t now) {
    if (busy()) return index == target_;
    function_ = Functions::identify(latest);
    Ranges::list(function_, maximum_);
    if (index >= maximum_ || latest.peerRelative || latest.range == RangeMode::Unknown) return false;
    unsigned actual = 0;
    manual_ = latest.range == RangeMode::Manual && Ranges::current(latest, &actual);
    target_ = index; attempts_ = 0; waiting_ = false; index_ = actual;
    deadline_ = now + DeadlineMs;
    status_ = manual_ && actual == index ? DataStatus::Ok : DataStatus::Busy;
    return true;
}
bool RangeSelector::poll(const Result &latest, uint32_t now, CommandGroup &command) {
    if (!busy()) return false;
    // Another known function or REL ends it; a transitional unknown one (expected while the range
    // changes) is waited out within the deadline, never pressed on.
    const auto function = Functions::identify(latest);
    if ((function != Function::Unknown && function != function_) || latest.peerRelative) { status_ = DataStatus::InvalidArgument; return false; }
    if (int32_t(now - deadline_) >= 0) { status_ = DataStatus::Timeout; return false; }
    if (latest.sequence != seen_) { seen_ = latest.sequence; seenAt_ = now; }
    if (function == Function::Unknown) return false;
    const bool fresh = !waiting_ || (latest.sequence != sequence_ && int32_t(now - (sentAt_ + SettleMs)) >= 0);
    unsigned actual = 0;
    const bool manual = latest.range == RangeMode::Manual && Ranges::current(latest, &actual);
    if (fresh && manual && actual == target_) { status_ = DataStatus::Ok; return false; }
    if (waiting_) {
        const uint32_t since = now - sentAt_;
        if (!manual_) { // The first press from Auto: MANU may come late; never a second press before it.
            if (fresh && manual) { manual_ = true; index_ = actual; }
            else {
                // Still AUTO in a live packet, one first seen ManualMs after the press: the controller
                // has no manual range here. An early packet then silence, or packets without a range
                // state (no number), say nothing: the deadline decides (Timeout).
                if (since >= ManualMs && fresh && latest.range == RangeMode::Auto && seenAt_ - sentAt_ >= ManualMs)
                    status_ = DataStatus::Unsupported;
                return false;
            }
        } else if (!fresh || !manual || actual == index_) { // A step not yet shown (or Manual left).
            if (since >= StepMs) status_ = DataStatus::Timeout;
            return false;
        }
        index_ = actual;
    }
    if (attempts_ >= maximum_) { status_ = DataStatus::Timeout; return false; } // N ranges: N presses at most.
    waiting_ = false; command = CommandGroup::NextRange; return true;
}
} // namespace openosc::dmm
