#pragma once
#if !defined(OPENOSC_LITE)
#include "openosc/measurement/dmm/current_loop.hpp"
#endif
#include "openosc/measurement/dmm/ranges.hpp"
#include "openosc/measurement/dmm/relative.hpp"
#include "openosc/measurement/dmm/resolution.hpp"
#if defined(OPENOSC_LITE)
#include "openosc/measurement/dmm/scale.hpp"
#else
#include "openosc/measurement/dmm/temperature_axis.hpp"
#endif
#include <algorithm>
#include <cmath>
#include <limits>

namespace openosc::dmm {
// The magnitude the bar and the dial show, in counts of the reading's own scale (rangeScale: the
// board's or its range's, capacitance its 9999-count one, the diode its millivolts), clamped to its
// full scale; overload pegs it with its sign.
struct BarReading {
    CountScale scale = BoardScale;
    int counts = 0;
    DataStatus status = DataStatus::NoData;
#if !defined(OPENOSC_LITE)
    // Temperature and current-loop scales can share all tick positions but use different units.
    bool temperature = false, loopPercent = false;
#endif
    // Position within the scale. Temperature counts are measured from its signed lower bound.
    float fraction() const { return float(std::abs(counts)) / float(scale.fullScale); }
    // The decimals the dial numbers this scale with (AnalogDial::scale; 255: unknown): fixed for the
    // temperature and the diode, else the reading's layout.
    unsigned decimals(const Result &result) const {
#if !defined(OPENOSC_LITE)
        if (temperature) return TemperatureAxis::Decimals;
        if (loopPercent) return CurrentLoopDecimals;
#endif
        if (scale == DiodeScale) return DiodeDecimals;
        return result.primary.valid() ? Resolution::decimals(result) : result.decimals;
    }
    // The unit of those numbers: the diode's are volts, also before a packet carries its unit.
    const char *unit(const Result &result) const {
#if !defined(OPENOSC_LITE)
        if (loopPercent) return "%";
#endif
        return scale == DiodeScale ? "V" : result.unit;
    }

    // The scale of a reading in its range (GitHub #141): scaleFor's counts, or, where the reading's range
    // ends before them (Ranges' manual full scale: 1000 V DC, 750 V AC and 10 A on both boards, the
    // ZT703S's 25 and 250 MOhm, 2500 counts), that range's own end in five labelled divisions, a minor
    // tick every fifth of one where whole. The dial's numbers and needle and the bar's numbers and fill
    // all use it, so the full deflection is the selected range's maximum. Capacitance keeps its nominal
    // 10000 counts: its ranges end at 9999 (9.999 nF), the largest reading, 0.9999 of the nominal full
    // scale (10 nF).
    static CountScale rangeScale(const Result &result) {
        const auto scale = scaleFor(result);
        const auto *range = scale == BoardScale ? Ranges::current(result) : nullptr;
        NumericValue unitValue;
        if (!range || !UnitParser::parse("1", range->unit, unitValue) || unitValue.si <= 0) return scale;
        double rawMaximum = range->maximumSi / unitValue.si;
        for (unsigned i = 0; i < range->decimals; ++i) rawMaximum *= 10;
        constexpr int Divisions = 5, Minor = 5;
        const int limit = int(std::lround(rawMaximum));
        if (limit >= scale.fullScale || limit < Divisions || limit % Divisions) return scale;
        return limit % (Divisions * Minor) ? CountScale{limit, 1, 0, limit / Divisions}
                                           : CountScale{limit, Minor, 0, limit / (Divisions * Minor)};
    }
#if defined(OPENOSC_LITE)
    static BarReading from(const Result &result, DataStatus health, const RelativeReading *relative = nullptr) {
        BarReading bar;
        bar.scale = rangeScale(result);
#else
    static BarReading from(const Result &result, DataStatus health,
                           const RelativeReading *relative = nullptr, TemperatureAxis *axis = nullptr,
                           const CurrentLoopSettings *currentLoop = nullptr) {
        BarReading bar;
        const bool loop = currentLoop && !result.peerRelative &&
                          !(relative && relative->matches(result)) &&
                          Functions::identify(result) == Function::MilliampsDc;
        bar.loopPercent = loop;
        bar.scale = loop ? CurrentLoopScale : rangeScale(result);
        bar.temperature = result.primary.quantity == Quantity::Temperature;
#endif
        bar.status = health == DataStatus::Ok ? result.primary.status : health;
        const bool delta = relative && relative->matches(result);
#if !defined(OPENOSC_LITE)
        if (bar.temperature) {
            const bool live = bar.status == DataStatus::Ok && result.primary.valid();
            const double degrees = live ? TemperatureUnits::display(delta ? relative->apply(result).si : result.primary.si,
                                                         result.unit, delta || result.peerRelative)
                                        : std::numeric_limits<double>::quiet_NaN();
            TemperatureAxis singleReading;
            bar.scale = (axis ? *axis : singleReading).select(degrees, TemperatureUnits::fahrenheit(result.unit), delta || result.peerRelative);
            if (std::isfinite(degrees))
                bar.counts = int(std::lround(std::clamp(degrees * TemperatureAxis::CountsPerDegree - bar.scale.minimum,
                                                        0., double(bar.scale.fullScale))));
            else if (bar.status == DataStatus::Overload) bar.counts = bar.scale.fullScale;
            else if (bar.status == DataStatus::Ok) bar.status = DataStatus::Unsupported;
            return bar;
        }
        if (axis && result.primary.quantity != Quantity::Unknown) axis->reset();
#endif
        const int full = bar.scale.fullScale;
        if (bar.status == DataStatus::Overload) {
            bar.counts = result.mainText[0] == '-' ? -full : full;
            return bar;
        }
        if (bar.status != DataStatus::Ok) return bar;
        if (!result.primary.valid()) { bar.status = DataStatus::Unsupported; return bar; }
#if !defined(OPENOSC_LITE)
        if (loop) {
            const double percent = currentLoop->fraction(result.primary.si * 1000.0) * 100.0;
            if (!std::isfinite(percent)) { bar.status = DataStatus::Unsupported; return bar; }
            bar.counts = int(std::lround(std::clamp(percent * 10.0, 0.0, double(full))));
            return bar;
        }
#endif
        double magnitude = result.rawMagnitude;
        bool negative = result.primary.si < 0;
        if (bar.scale == DiodeScale) { // The physical volts, whatever decimals the display uses.
            const double volts = delta ? relative->apply(result).si : result.primary.si;
            negative = volts < 0;
            static_assert(DiodeDecimals == 3, "millivolt counts");
            magnitude = std::abs(volts) * 1000;
        } else if (delta) {
            NumericValue unit;
            const unsigned decimals = Resolution::decimals(result);
            if (decimals > 4 || !UnitParser::parse("1", result.unit, unit) || unit.si <= 0) {
                bar.status = DataStatus::Unsupported; return bar;
            }
            double value = relative->apply(result).si / unit.si;
            negative = value < 0;
            for (unsigned i = 0; i < decimals; ++i) value *= 10;
            magnitude = std::abs(value);
        }
        if (!std::isfinite(magnitude)) { bar.status = DataStatus::Unsupported; return bar; }
        bar.counts = int(std::lround(std::clamp(magnitude, 0., double(full))));
        if (negative) bar.counts = -bar.counts;
        return bar;
    }
};
} // namespace openosc::dmm
