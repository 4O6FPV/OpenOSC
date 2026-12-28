#pragma once
#include "openosc/ui/scope/options.hpp"
#include "openosc/ui/scope/plugin_layer.hpp"

namespace openosc::plot {
// The running plugin among the Scope's own results: the last operation of MATH's list and the last row of
// Measurements. The choice is of that plugin until the power goes. The saved options keep the built-in MATH, which is
// back on the plot with another choice or once the plugin stops.
class PluginChoice {
public:
#if OPENOSC_PLUGINS
    // The plugin's name while it offers the result, else nullptr.
    static const char *curve() {
        const auto *layer = PluginLayer::running();
        return layer && layer->offersCurve() ? layer->name() : nullptr;
    }
    static const char *numbers() { const auto *layer = PluginLayer::running(); return layer ? layer->name() : nullptr; }
    // Its curve has MATH's place, with or without points for the record on show.
    static bool takesMath(const Options &options) {
        const auto *layer = PluginLayer::running();
        return layer && layer->offersCurve() && layer->curveShown(options.math == Math::Off);
    }
    static void showCurve(bool shown) { if (curve()) PluginLayer::provided()->showCurve(shown); }
    // Its page of the footer and its marks on the trace.
    static bool numbersShown() { const auto *layer = PluginLayer::running(); return layer && layer->numbersShown(); }
    static void showNumbers(bool shown) { if (numbers()) PluginLayer::provided()->showNumbers(shown); }
#else
    static constexpr const char *curve() { return nullptr; }
    static constexpr const char *numbers() { return nullptr; }
    static constexpr bool takesMath(const Options &) { return false; }
    static constexpr void showCurve(bool) {}
    static constexpr bool numbersShown() { return false; }
    static constexpr void showNumbers(bool) {}
#endif
    // The built-in MATH is on the plot: its trace, zero tag, clip arrows, trail and hint.
    static bool builtInMath(const Options &options) { return options.showsMath() && !takesMath(options); }
};
} // namespace openosc::plot
