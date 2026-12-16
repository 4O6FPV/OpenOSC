#pragma once
#include "openosc/measurement/dmm/result.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace openosc::dmm {
// Engineering unit shown after the mapped value (GitHub #276): a curated list, so no text keyboard is
// needed. Auto shows "%" for the default 0..100 span and nothing otherwise. Appended only: the index is
// what settings.json and SCPI keep.
enum class LoopUnit : uint8_t {
    Auto, Percent, Fahrenheit, Celsius, Psi, Bar, Pascal, Kilopascal, InchesWater, Cfm, Gpm, Ppm,
    RelativeHumidity, Hertz, Amperes, Kilowatts, Count
};

// 4-20 mA current-loop mode (GitHub #276): mapping of the loop current onto user-configurable low and
// high endpoints. Defaults to 4-20 mA, linear, 0.0..100.0 (%), NAMUR off and mA in the large digits;
// setting low > high supports inverse (20-4 / 20-0 mA) loops. Endpoints are kept in tenths, so the
// editor, settings.json and SCPI share one exact representation.
struct CurrentLoopSettings {
    static constexpr double LowMa = 4.0, HighMa = 20.0;
    // OPEN is a near-zero indication. The optional NE43 bands apply to positive loop current.
    static constexpr double OpenMa = 1.0, FaultLowMa = 3.6, FaultHighMa = 21.0;
    static constexpr int32_t MinimumTenths = -1000000, MaximumTenths = 1000000; // -100000.0 .. +100000.0
    static constexpr int32_t DefaultLowTenths = 0, DefaultHighTenths = 1000;     // 0.0 .. 100.0 (%)
    // flags: one bit each, all off by default.
    static constexpr uint8_t ZeroBased = 1 << 0;     // 0-20 mA input span instead of 4-20 mA.
    static constexpr uint8_t SquareRoot = 1 << 1;    // Square-root extraction (DP flow transmitters).
    static constexpr uint8_t Namur = 1 << 2;         // NAMUR NE43 FAULT LO / FAULT HI states.
    static constexpr uint8_t ScaledPrimary = 1 << 3; // The mapped value in the large digits, mA under them.
    static constexpr uint8_t WholeNumbers = 1 << 4;  // Endpoints and readout in whole units (no decimal).
    static constexpr uint8_t KnownFlags = ZeroBased | SquareRoot | Namur | ScaledPrimary | WholeNumbers;

    int32_t lowTenths = DefaultLowTenths;
    int32_t highTenths = DefaultHighTenths;
    LoopUnit unit = LoopUnit::Auto;
    uint8_t flags = 0;

    constexpr double low() const { return lowTenths / 10.0; }
    constexpr double high() const { return highTenths / 10.0; }
    constexpr bool flag(uint8_t bit) const { return flags & bit; }
    constexpr void flag(uint8_t bit, bool on) { flags = uint8_t(on ? flags | bit : flags & ~bit); }
    constexpr bool zeroBased() const { return flag(ZeroBased); }
    constexpr bool squareRoot() const { return flag(SquareRoot); }
    constexpr bool namur() const { return flag(Namur); }
    constexpr bool scaledPrimary() const { return flag(ScaledPrimary); }
    constexpr bool wholeNumbers() const { return flag(WholeNumbers); }
    constexpr unsigned decimals() const { return wholeNumbers() ? 0 : 1; }
    // Nearest whole unit in tenths (half away from zero), clamped to [MinimumTenths, MaximumTenths].
    static constexpr int32_t roundWhole(int32_t tenths) {
        const int32_t clamped = tenths < MinimumTenths ? MinimumTenths : tenths > MaximumTenths ? MaximumTenths : tenths;
        const int32_t rounded = (clamped >= 0 ? clamped + 5 : clamped - 5) / 10 * 10;
        return rounded < MinimumTenths ? MinimumTenths : rounded > MaximumTenths ? MaximumTenths : rounded;
    }
    // The input span's zero: 4 mA, or 0 mA for a 0-20 mA loop.
    constexpr double zeroMa() const { return zeroBased() ? 0.0 : LowMa; }
    // One transfer for the digital readout, bar, dial and log. Only the square root saturates.
    double fraction(double ma) const {
        const double linear = (ma - zeroMa()) / (HighMa - zeroMa());
        return squareRoot() ? std::sqrt(std::clamp(linear, 0.0, 1.0)) : linear;
    }
    // The 0..100 span: Auto shows it as "%".
    constexpr bool isDefaultSpan() const { return lowTenths == DefaultLowTenths && highTenths == DefaultHighTenths; }
    // The span and unit together read as a percentage (Auto on 0..100, or % itself).
    constexpr bool isDefaultPercent() const {
        return (unit == LoopUnit::Auto && isDefaultSpan()) || unit == LoopUnit::Percent;
    }
    constexpr bool valid() const {
        return lowTenths >= MinimumTenths && lowTenths <= MaximumTenths &&
               highTenths >= MinimumTenths && highTenths <= MaximumTenths &&
               unit < LoopUnit::Count && !(flags & ~KnownFlags);
    }
    constexpr bool operator==(const CurrentLoopSettings &other) const {
        return lowTenths == other.lowTenths && highTenths == other.highTenths && unit == other.unit && flags == other.flags;
    }
    constexpr bool operator!=(const CurrentLoopSettings &other) const { return !(*this == other); }
};

// Quick BMS / BAS / EPMS presets (GitHub #276): endpoints, unit and resolution in one choice. The rest
// of the settings (input span, transfer, NAMUR, large digits) are kept.
struct LoopPreset {
    int32_t lowTenths, highTenths;
    LoopUnit unit;
    bool whole;
    constexpr bool matches(const CurrentLoopSettings &s) const {
        return s.lowTenths == lowTenths && s.highTenths == highTenths && s.unit == unit && s.wholeNumbers() == whole;
    }
    constexpr void apply(CurrentLoopSettings &s) const {
        s.lowTenths = lowTenths; s.highTenths = highTenths; s.unit = unit; s.flag(CurrentLoopSettings::WholeNumbers, whole);
    }
};
inline constexpr LoopPreset LoopPresets[] = {
    {0, 1000, LoopUnit::Auto, false},                // 0..100 %: valve, damper (the default)
    {0, 600, LoopUnit::Hertz, false},                // 0..60 Hz: VFD speed
    {0, 20000, LoopUnit::Ppm, true},                 // 0..2000 ppm: CO2
    {0, 1000, LoopUnit::RelativeHumidity, false},    // 0..100 %RH
    {320, 2120, LoopUnit::Fahrenheit, false},        // 32..212 °F: water / air temperature
    {-400, 1000, LoopUnit::Celsius, false},          // -40..100 °C
    {0, 50, LoopUnit::InchesWater, false},           // 0..5 "WC: duct static pressure
    {0, 1000, LoopUnit::Psi, false},                 // 0..100 psi: hydronic pressure
    {0, 160, LoopUnit::Bar, false},                  // 0..16 bar
    {0, 10000, LoopUnit::Amperes, true},             // 0..1000 A: EPMS current
    {0, 5000, LoopUnit::Kilowatts, true},            // 0..500 kW: EPMS power
};
inline constexpr unsigned LoopPresetCount = sizeof LoopPresets / sizeof *LoopPresets;

// Range classification relative to the input span, distinct from meter hardware overload. Open (< 1.0 mA)
// applies on any 4-20 mA span; FaultLow and FaultHigh only with NAMUR NE43 on (and a 4-20 mA span).
enum class LoopSpanState : uint8_t { Unknown, Open, FaultLow, Below, InSpan, Above, FaultHigh, Overload };

struct CurrentLoopReading {
    LoopSpanState state = LoopSpanState::Unknown;
    double percent = 0; // The percentage of the span after the transfer: linear can be < 0 or > 100
                        // outside the span; square root is the flow's, held at 0..100.
    double mapped = 0;  // Mapped onto [settings.low(), settings.high()], linear or square root.
    bool valid() const { return state != LoopSpanState::Unknown && state != LoopSpanState::Overload; }
    // Suppress the mapping near zero on a live-zero input.
    // The screen shows the tag alone and the CSV log leaves the values empty (GitHub #276 feedback).
    bool open() const { return state == LoopSpanState::Open; }
};

class CurrentLoop {
public:
    // Tolerance in mA so exact 4.000 mA and 20.000 mA classify as InSpan despite binary floating-point rounding.
    static constexpr double SpanEpsilonMa = 1e-6;
    static CurrentLoopReading evaluate(const Result &result, const CurrentLoopSettings &settings);
    // The unit's text ("%", "°F", "\"WC" ...), "" for none; names(index) for the editor's list.
    static const char *unitText(const CurrentLoopSettings &settings);
    static const char *unitName(LoopUnit unit);
    // The mapped value alone at the settings' resolution ("50.0", "1250"), for the large digits.
    static bool formatNumber(const CurrentLoopReading &reading, const CurrentLoopSettings &settings, char *output, size_t capacity);
    // The mapped value with its unit ("%" attached, others after a space) and an optional state tag
    // (passed by the caller so core measurement code stays independent of i18n): "50.0%", "72.5 °F LOW".
    static bool formatMapped(const CurrentLoopReading &reading, const CurrentLoopSettings &settings,
                             const char *tag, char *output, size_t capacity);
    // The percentage at the screen's resolution, without the % sign ("50.0").
    static bool formatPercentNumber(const CurrentLoopReading &reading, char *output, size_t capacity);
    // The percentage (e.g. "50.0%"), after the transfer, alongside a custom engineering mapping.
    static bool formatPercent(const CurrentLoopReading &reading, char *output, size_t capacity);
};
} // namespace openosc::dmm
