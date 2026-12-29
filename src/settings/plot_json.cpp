#include "openosc/settings/plot_json.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/settings/color_value.hpp"
#include "openosc/acquisition/spectrum_level.hpp"
#endif

namespace openosc {
void PlotJson::encode(JsonObject root, const plot::Options &o) {
#if defined(OPENOSC_LITE)
    static constexpr const char *modes[] = {"yt", "xy"}, *styles[] = {"vectors", "points", "envelope"};
#else
    static constexpr const char *modes[] = {"yt", "xy", "fft", "yt_fft", "waterfall", "eye"}, *styles[] = {"vectors", "points", "envelope"};
    static_assert(sizeof modes / sizeof *modes == unsigned(plot::Mode::Eye) + 1, "Every view has its name");
#endif
    static constexpr const char *grids[] = {"full", "major", "axes", "none"};
    root["mode"] = modes[unsigned(o.mode)];
    root["style"] = styles[unsigned(o.style)];
    root["grid"] = grids[unsigned(o.grid)];
    root["math"] = MathNames[unsigned(o.math)];
    if (!(o.mathView == plot::MathView{})) {
        auto mathView = root.createNestedObject("math_view");
        mathView["position_permille"] = o.mathView.positionPermille;
        mathView["gain_percent"] = o.mathView.gainPercent;
        mathView["remove_dc"] = o.mathView.removeDc;
        if (o.mathView.scaleStep) mathView["scale_step"] = o.mathView.scaleStep;
    }
#if !defined(OPENOSC_LITE)
    // The one-input operations' settings (docs/SCOPE_MATH.md): written only when not their defaults.
    if (o.mathInput || o.mathFilter != plot::MathFilter::DefaultPacked) {
        auto advanced = root.createNestedObject("math_filter");
        advanced["input"] = o.mathInput;
        advanced["cutoff_hz"] = plot::MathFilter::CutoffsHz[o.mathCutoff()];
        advanced["points"] = plot::MathFilter::Points[o.mathPoints()];
    }
#endif
    static constexpr const char *reductions[]={"peak","mean","auto"};
    root["reduction"]=reductions[unsigned(o.reduction)];
    constexpr const char *interpolations[]={"linear","sinc","spline"};
    root["interpolation"]=interpolations[unsigned(o.interpolation)];
    root["zoom"] = o.zoom;
    if (o.delayLabel != plot::DelayLabel::Auto) root["delay_label"] = DelayLabels[unsigned(o.delayLabel)];
    root["zoom_out"] = o.zoomOut; // Zoom & Pan below 1x; older firmware ignores it.
    root["pan_ppb"] = o.panPpb;
    root["pan_permille"] = (o.panPpb + (o.panPpb < 0 ? -500000 : 500000)) / 1000000; // For older firmware.
    root["persistence_ms"] = o.persistenceMs;
    root["averaging"] = o.averaging;
    root["lock_trigger"] = o.lockTrigger;
    root["show_trigger"] = o.showTrigger;
    if (o.triggerLinesOnFocus) root["trigger_lines_on_focus"] = true;
    root["show_zero"] = o.showZero;
#if !defined(OPENOSC_LITE)
    root["glow"] = o.glow;
#endif
    root["peak_hold"] = o.peakHold;
    root["show_scale"] = o.showScale;
    if (!o.showGeneratorDetails) root["show_generator_details"] = false;
    root["grid_brightness"] = o.gridBrightness;
    if (o.squareGrid) root["square_grid"] = true; // GitHub #223: older themes and firmware read 10 x 8.
#if !defined(OPENOSC_LITE)
    auto spectrum=root.createNestedObject("fft");
    constexpr const char *windows[]={"rectangular","hann","hamming","blackman"};
    spectrum["channel"]=o.spectrum.channel;
    spectrum["window"]=windows[unsigned(o.spectrum.window)];
    // dBV and dBu are written as dBFS, which older firmware reads, and exactly under scale_exact,
    // which it ignores: it keeps the theme and opens in dBFS (as the DMM's function_exact).
    constexpr const char *scales[]={"linear","dbfs","dbv","dbu"};
    const bool absolute=scope::SpectrumLevel::absolute(o.spectrum.scale);
    spectrum["scale"]=scales[unsigned(absolute ? scope::SpectrumScale::Dbfs : o.spectrum.scale)];
    if (absolute) spectrum["scale_exact"]=scales[unsigned(o.spectrum.scale)];
    spectrum["remove_dc"]=o.spectrum.removeDc;
    if (o.spectrum.fullRate) spectrum["full_rate"]=true;
    if (o.spectrum.averages>1) spectrum["averages"]=o.spectrum.averages; // GitHub #335: written only when on.
    if (o.spectrum.thd) spectrum["thd"]=true;
    // THD+N and SINAD keep thd, which older firmware reads as THD, and add distortion, which it ignores.
    constexpr const char *distortions[]={"thd","thdn","sinad"};
    if (o.spectrum.thd && o.spectrum.readout()!=scope::SpectrumDistortion::Thd)
        spectrum["distortion"]=distortions[o.spectrum.distortion%scope::SpectrumDistortions];
    if (const auto e = o.eye(); !(e == plot::EyeOptions{})) { // The eye diagram: only the settings that differ from their defaults (the
        // theme document's reserve holds a few more members, not a whole object of them).
        static constexpr const char *clocks[] = {"recovered", "rising", "falling", "both", "uart"}, *masks[] = {"off", "small", "medium", "large"};
        static_assert(sizeof clocks / sizeof *clocks == unsigned(plot::EyeClock::Count) && sizeof masks / sizeof *masks == unsigned(plot::EyeMask::Count));
        const plot::EyeOptions d;
        auto eye = root.createNestedObject("eye");
        if (e.bitRate != d.bitRate) eye["bit_rate"] = e.bitRate;
        if (e.channel != d.channel) eye["channel"] = e.channel;
        if (e.clock != d.clock) eye["clock"] = clocks[unsigned(e.clock) % unsigned(plot::EyeClock::Count)];
        if (e.threshold != d.threshold) eye["threshold"] = e.threshold;
        if (e.window != d.window) eye["window"] = e.window;
        if (e.mask != d.mask) eye["mask"] = masks[unsigned(e.mask) % unsigned(plot::EyeMask::Count)];
        if (e.frameBits != d.frameBits) eye["frame_bits"] = e.frameBits;
        if (e.history != d.history) eye["history"] = e.history;
    }
#endif
    auto counter=root.createNestedObject("counter");
    counter["source"]=o.counter.source; counter["average"]=o.counter.average; counter["ppm"]=o.counter.ppm;
    if (o.counter.estimate) counter["estimate"]=o.counter.estimate; // #172, #173: written only when on.
    if (o.counter.timed) counter["timed"]=o.counter.timed;
    if (o.counter.decimals) counter["decimals"]=o.counter.decimals; // #229: written only when not Auto.
    auto channels = root.createNestedArray("channels");
    for (const auto &c : o.channels) {
        auto item = channels.createNestedObject();
        item["position_permille"] = c.positionPermille;
        item["gain_percent"] = c.gainPercent;
        item["width"] = c.width;
        item["opacity"] = c.opacity;
        item["visible"] = c.visible;
        item["invert"] = c.invert;
        item["trace_brightness"] = c.brightness;
#if !defined(OPENOSC_LITE)
        item["grade"] = Grades[unsigned(c.grade) % unsigned(plot::Grade::Count)];
        if (c.gradeColor != plot::ChannelOptions::InheritColor) item["grade_color"] = ColorCatalog::swatch(c.gradeColor).key;
        if (c.densityDuration) item["density_duration_ms"] = c.densityDurationMs();
#endif
    }
    auto cursor = root.createNestedObject("cursors");
    const auto &c = o.cursors;
    cursor["time"] = c.time;
    cursor["voltage"] = c.voltage;
    if (c.paired) cursor["paired"] = true;
    cursor["channel"] = c.channel;
    cursor["a_x"] = c.xA;
    cursor["b_x"] = c.xB;
    cursor["a_y"] = c.yA;
    cursor["b_y"] = c.yB;
}
#if !defined(OPENOSC_LITE)
void PlotJson::encodeFilters(JsonObject object, const plot::ChannelFilters &filters) {
    static constexpr const char *keys[] = {"ch1", "ch2"};
    for (unsigned c = 0; c < 2; ++c) {
        const auto &f = filters.channels[c];
        if (!f.on()) continue;
        auto item = object.createNestedObject(keys[c]);
        item["type"] = FilterNames[unsigned(f.kind())];
        if (f.passes()) item["cutoff_hz"] = f.cutoffHz();
    }
    if (!filters.details()) object["details"] = false;
}
#endif
} // namespace openosc
