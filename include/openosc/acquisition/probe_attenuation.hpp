#pragma once
#include <cstdint>

namespace openosc::scope {
// What a probe measures (GitHub #324). A current probe (a clamp) gives a voltage per ampere: its ratio
// is in amperes per volt, so the same scaling reads amperes.
enum class ProbeKind : uint8_t { Voltage, Current, Count };
// Probe presets shared by the channel editor and SCPI, in ascending order. Stored ratios remain
// numeric. A preset scales the readings only. The 10000:1 preset supports high-voltage probes
// such as the Hantek HT25 (issue #97).
class ProbeAttenuation {
public:
    static constexpr uint32_t Values[] = {1, 10, 20, 50, 100, 200, 500, 1000, 10000};
    static constexpr uint32_t MaximumNumerator = 10000, MaximumDenominator = 1000;
    static constexpr unsigned Count = sizeof Values / sizeof Values[0];
    // Current probe presets in amperes per volt, ascending: 100, 10 and 1 mV/A.
    static constexpr uint32_t CurrentValues[] = {10, 100, 1000};
    static constexpr unsigned CurrentCount = sizeof CurrentValues / sizeof CurrentValues[0];
    static constexpr const uint32_t *values(ProbeKind kind) { return kind == ProbeKind::Current ? CurrentValues : Values; }
    static constexpr unsigned count(ProbeKind kind) { return kind == ProbeKind::Current ? CurrentCount : Count; }
    // The unit a channel's readings are in.
    static constexpr const char *unit(ProbeKind kind) { return kind == ProbeKind::Current ? "A" : "V"; }
    static constexpr bool contains(ProbeKind kind, double factor) {
        for (unsigned i = 0; i < count(kind); ++i) if (values(kind)[i] == factor) return true;
        return false;
    }
    // The adjacent preset to a saved ratio, wrapping at either end. Comparing fractions keeps
    // non-preset ratios from settings meaningful until the user adjusts them.
    static constexpr uint32_t step(uint32_t numerator, uint32_t denominator, int direction) {
        if (!direction) return numerator;
        if (direction > 0) {
            for (auto value : Values) if (uint64_t(value) * denominator > numerator) return value;
            return Values[0];
        }
        for (unsigned i = Count; i-- > 0;)
            if (uint64_t(Values[i]) * denominator < numerator) return Values[i];
        return Values[Count - 1];
    }
    // MENU's quick cycle on the Probe row (GitHub #595): 1:1, 10:1, 100:1, then 1:1 again. Any other
    // ratio goes up to the next of those three, or wraps to 1:1 above 100:1. A current probe's cycle is
    // its three presets.
    static constexpr uint32_t Cycle[] = {1, 10, 100};
    static constexpr uint32_t cycle(ProbeKind kind, uint32_t numerator, uint32_t denominator) {
        const auto &steps = kind == ProbeKind::Current ? CurrentValues : Cycle;
        for (auto value : steps) if (uint64_t(value) * denominator > numerator) return value;
        return steps[0];
    }
    // A saved ratio's preset among the type's presets; count(kind) when it is none of them.
    static constexpr unsigned index(ProbeKind kind, uint32_t numerator, uint32_t denominator = 1) {
        for (unsigned i = 0; i < count(kind); ++i)
            if (denominator == 1 && numerator == values(kind)[i]) return i;
        return count(kind);
    }
};
// A channel remembers the exact ratio of its other probe type, including non-preset fractions.
// Both fields are zero until that type has been used.
struct ProbeRatio {
    uint16_t numerator = 0, denominator = 0;
    bool valid() const {
        return numerator && numerator <= ProbeAttenuation::MaximumNumerator &&
               denominator && denominator <= ProbeAttenuation::MaximumDenominator;
    }
    bool operator!=(ProbeRatio other) const { return numerator != other.numerator || denominator != other.denominator; }
};
static_assert([] {
    for (const uint32_t value : ProbeAttenuation::Cycle)
        if (ProbeAttenuation::index(ProbeKind::Voltage, value) == ProbeAttenuation::Count) return false;
    return true;
}(), "MENU's probe cycle takes presets only");
// step() and the editor's option order rely on ascending presets that a saved ratio may hold.
template<unsigned N> constexpr bool ascendingPresets(const uint32_t (&values)[N]) {
    uint32_t previous = 0;
    for (const uint32_t value : values) {
        if (value <= previous || value > ProbeAttenuation::MaximumNumerator) return false;
        previous = value;
    }
    return true;
}
static_assert(ascendingPresets(ProbeAttenuation::Values) && ascendingPresets(ProbeAttenuation::CurrentValues),
              "Probe presets must ascend within the saved ratio limit");
} // namespace openosc::scope
