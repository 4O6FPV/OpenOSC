#include "openosc/measurement/dmm/current_loop.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/measurement/dmm/function.hpp"
#include <cmath>
#include <cstdio>

namespace openosc::dmm {
namespace {
// "-0.0" reads as a fault where there is none: what rounds to zero at `decimals` shows as zero.
double cleanZero(double value, unsigned decimals) { return std::fabs(value) < (decimals ? 0.05 : 0.5) ? 0.0 : value; }

constexpr const char *UnitNames[] = {"", "%", "°F", "°C", "psi", "bar", "Pa", "kPa", "\"WC", "CFM", "GPM", "ppm",
                                     "%RH", "Hz", "A", "kW"};
static_assert(sizeof UnitNames / sizeof *UnitNames == unsigned(LoopUnit::Count), "a name per unit");

LoopSpanState classify(double ma, const CurrentLoopSettings &settings) {
    constexpr double e = CurrentLoop::SpanEpsilonMa;
    using S = CurrentLoopSettings;
    if (!settings.zeroBased()) {
        if (std::fabs(ma) < S::OpenMa - e) return LoopSpanState::Open;
        if (ma < 0) return LoopSpanState::Below; // Reverse current is measurable, even with NE43 enabled.
        if (settings.namur()) { // NE43 fault bands are defined on the 4-20 mA span only.
            if (ma <= S::FaultLowMa + e) return LoopSpanState::FaultLow;
            if (ma >= S::FaultHighMa - e) return LoopSpanState::FaultHigh;
        }
    }
    if (ma < settings.zeroMa() - e) return LoopSpanState::Below;
    if (ma > S::HighMa + e) return LoopSpanState::Above;
    return LoopSpanState::InSpan;
}

bool finish(int written, char *output, size_t capacity) {
    if (!output || !capacity) return false;
    if (written < 0 || size_t(written) >= capacity) { output[0] = 0; return false; }
    return true;
}
} // namespace

CurrentLoopReading CurrentLoop::evaluate(const Result &result, const CurrentLoopSettings &settings) {
    CurrentLoopReading out;
    if (!settings.valid() || result.peerRelative) return out;
    const auto fn = Functions::identify(result);
    if (fn != Function::MilliampsDc) return out;
    if (result.primary.status == DataStatus::Overload) {
        out.state = LoopSpanState::Overload;
        return out;
    }
    if (!result.primary.valid()) return out;
    const double ma = result.primary.si * 1000.0;
    const double shaped = settings.fraction(ma);
    // The percentage follows the transfer too: with square root it is the percentage of flow, as the value
    // (GitHub #276 feedback). Linear keeps the span's percentage, below 0 and above 100 included.
    out.percent = shaped * 100.0;
    out.mapped = settings.low() + shaped * (settings.high() - settings.low());
    out.state = classify(ma, settings);
    return out;
}

const char *CurrentLoop::unitName(LoopUnit unit) {
    return unit < LoopUnit::Count ? UnitNames[unsigned(unit)] : "";
}

const char *CurrentLoop::unitText(const CurrentLoopSettings &settings) {
    if (settings.unit == LoopUnit::Auto) return settings.isDefaultSpan() ? "%" : "";
    return unitName(settings.unit);
}

bool CurrentLoop::formatNumber(const CurrentLoopReading &reading, const CurrentLoopSettings &settings, char *output, size_t capacity) {
    if (!output || !capacity) return false;
    output[0] = 0;
    if (!reading.valid() || reading.open()) return false;
    const unsigned decimals = settings.decimals();
    return Decimal::fixed(cleanZero(reading.mapped, decimals), decimals, output, capacity);
}

bool CurrentLoop::formatMapped(const CurrentLoopReading &reading, const CurrentLoopSettings &settings,
                               const char *tag, char *output, size_t capacity) {
    if (!output || !capacity) return false;
    char number[24];
    if (!formatNumber(reading, settings, number, sizeof number)) {
        output[0] = 0;
        return false;
    }
    const char *unit = unitText(settings);
    const char *gap = *unit && *unit != '%' ? " " : ""; // "50.0%", "50.0%RH", "72.5 °F".
    const bool tagged = tag && *tag;
    return finish(std::snprintf(output, capacity, "%s%s%s%s%s", number, gap, unit, tagged ? " " : "", tagged ? tag : ""),
                  output, capacity);
}

bool CurrentLoop::formatPercentNumber(const CurrentLoopReading &reading, char *output, size_t capacity) {
    if (!output || !capacity) return false;
    output[0] = 0;
    if (!reading.valid() || reading.open()) return false;
    return Decimal::fixed(cleanZero(reading.percent, 1), 1, output, capacity);
}

bool CurrentLoop::formatPercent(const CurrentLoopReading &reading, char *output, size_t capacity) {
    if (!output || !capacity) return false;
    char number[24];
    if (!formatPercentNumber(reading, number, sizeof number)) {
        output[0] = 0;
        return false;
    }
    return finish(std::snprintf(output, capacity, "%s%%", number), output, capacity);
}
} // namespace openosc::dmm
