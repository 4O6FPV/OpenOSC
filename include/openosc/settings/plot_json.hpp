#pragma once
#include "openosc/ui/scope/options.hpp"
#include "openosc/ui/scope/channel_filter.hpp"
#include <ArduinoJson.h>

namespace openosc {
class PlotJson {
public:
    static bool parse(JsonObjectConst object,plot::Options& output);
    static void encode(JsonObject object,const plot::Options& options);
#if !defined(OPENOSC_LITE)
    // Channel > Filter: {"ch1": {"type": "lowpass", "cutoff_hz": 1000}, "ch2": ..., "details": false}, a
    // channel without a filter left out, "details" (Show filter details) only when off, and the whole
    // object when none of them is written.
    static bool parseFilters(JsonVariantConst value, plot::ChannelFilters &output);
    static void encodeFilters(JsonObject object, const plot::ChannelFilters &filters);
    static constexpr const char *FilterNames[] = {"off", "lowpass", "highpass", "notch50", "notch60"};
    static_assert(sizeof FilterNames / sizeof *FilterNames == unsigned(plot::FilterKind::Count));
#endif
private:
#if defined(OPENOSC_LITE)
    static constexpr const char *MathNames[] = {"off", "add", "subtract", "multiply", "divide"};
#else
    static constexpr const char *MathNames[] = {
        "off", "add", "subtract", "multiply", "divide", "integral", "derivative", "lowpass", "highpass",
        "notch50", "notch60", "average"};
    static_assert(sizeof MathNames / sizeof *MathNames == unsigned(plot::Math::Count));
#endif
    static constexpr const char *DelayLabels[] = {"off", "auto", "always"};
    static_assert(sizeof DelayLabels / sizeof *DelayLabels == unsigned(plot::DelayLabel::Count));
#if !defined(OPENOSC_LITE)
    static constexpr const char *Grades[] = {"off", "colors", "mono", "phosphor", "phosphor_auto", "phosphor_soft"};
    static_assert(sizeof Grades / sizeof *Grades == unsigned(plot::Grade::Count));
#endif
};
}
