#pragma once
#include "openosc/board/current.hpp"
#include "openosc/data/units.hpp"
#include "openosc/measurement/dmm/result.hpp"
#include <algorithm>

namespace openosc::dmm {
// The counts scale the bar and the dial draw: full deflection at the controller's display maximum, so
// no valid reading pegs them (the decoder's 66000 is overload, never a reading). A minor tick every
// 1000 counts, a labelled one every `major` thousand. ZT703S 25000 (0..25 by 5), as before.
// ZT706S 66000 (0..60 by 10, GitHub #806): the manual's 66000 counts, numbered at whole values, so
// the scale ends past its last number. The factory 706S dial (08042778) clamps at 62000, which
// would peg valid readings of 62000..65999 before overload; not copied.
// Capacitance is a 4-digit function on both models (every range 9.999/99.99/999.9, both manuals):
// its nominal scale is 10000 counts (0..10 by 2, whole labelled ticks at the range's nominal end) and
// 9999 is the largest valid reading, 0.9999 of the scale; overload pegs at 10000. Before, it used
// the board's scale, where 9999 reached only 0.40 (703) or 0.15 (706) of the dial.
struct CountScale {
    int fullScale, major;
    int minimum = 0, tickStep = 1000;
    static constexpr int DecimalMajor = 10; // Ten ticks between numbers: the fifth is a half mark.
    constexpr int ticks() const { return fullScale / tickStep; }
    constexpr int labels() const { return ticks() / major + 1; }
    constexpr int tickValue(int tick) const { return minimum + tick * tickStep; }
    constexpr int labelTick(int index) const { return index * major; } // The tick of number `index`, 0..labels() - 1.
    constexpr bool labelledEnd() const { return labelTick(labels() - 1) == ticks(); } // A number at full scale.
    // Midway between two numbers of a decimal scale; none in the partial division after the last one.
    constexpr bool halfTick(int tick) const {
        return major == DecimalMajor && tick % major == major / 2 && tick < labelTick(labels() - 1);
    }
    constexpr bool operator==(const CountScale &other) const {
        return fullScale == other.fullScale && major == other.major && minimum == other.minimum && tickStep == other.tickStep;
    }
    constexpr bool operator!=(const CountScale &other) const { return !(*this == other); }
    static constexpr CountScale of(board::DmmCounts counts) {
        return counts == board::DmmCounts::Counts66000 ? CountScale{66000, CountScale::DecimalMajor} : CountScale{25000, 5};
    }
};
inline constexpr CountScale BoardScale = CountScale::of(board::Current::Features.dmmCounts);
inline constexpr CountScale CapacitanceScale{10000, 2};
// Diode test (GitHub #116): a nominal 0..3.3 V on both models, whatever decimals the controller's
// display uses. Its counts are millivolts of the physical reading (DiodeDecimals), a minor tick every
// 0.1 V, a half mark at 0.5 V and a number every 1 V (0, 1, 2, 3); overload pegs at 3.3 V.
inline constexpr CountScale DiodeScale{3300, CountScale::DecimalMajor, 0, 100};
inline constexpr unsigned DiodeDecimals = 3;
// 4-20 mA current loop (GitHub #276): 0..100% in tenths (0, 20, 40, 60, 80, 100 %; 25 minor ticks).
inline constexpr CountScale CurrentLoopScale{1000, 5, 0, 40};
inline constexpr unsigned CurrentLoopDecimals = 1;
// The scale of a reading of `quantity` on this board: its function's own counts.
constexpr CountScale scaleFor(Quantity quantity) { return quantity == Quantity::Capacitance ? CapacitanceScale : BoardScale; }
// The same for a packet: the diode by its kind (with or without the beeper flag), also before it
// has a number (OL, no reading), so the first diode packet already selects its scale.
constexpr CountScale scaleFor(const Result &result) {
    return functionKind(result.kind) == Kind::Diode ? DiodeScale : scaleFor(result.primary.quantity);
}
// The most labels any of this board's scales has (fixed label storage in the bar and the dial).
inline constexpr int MaxScaleLabels = std::max({BoardScale.labels(), CapacitanceScale.labels(), DiodeScale.labels(), CurrentLoopScale.labels()});
// Only a decimal scale may end between numbers.
static_assert(BoardScale.fullScale % BoardScale.tickStep == 0 &&
              (BoardScale.labelledEnd() || BoardScale.major == CountScale::DecimalMajor), "whole ticks");
static_assert(CapacitanceScale.fullScale % CapacitanceScale.tickStep == 0 && CapacitanceScale.labelledEnd(), "labelled ends");
static_assert(DiodeScale.fullScale % DiodeScale.tickStep == 0 && DiodeScale.halfTick(25) && !DiodeScale.labelledEnd(), "0..3 V by 1 V, to 3.3 V");
static_assert(CurrentLoopScale.fullScale % CurrentLoopScale.tickStep == 0 && CurrentLoopScale.labelledEnd(), "labelled ends");
} // namespace openosc::dmm
