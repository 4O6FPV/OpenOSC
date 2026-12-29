#pragma once
#include "lvgl.h"
#include "openosc/ui/scope/model.hpp"
#include "openosc/ui/scope/channel_view.hpp"
#include "openosc/ui/scope/plot_frame.hpp"
#include "openosc/ui/scope/record_gaps.hpp"
#include "openosc/ui/scope/spectrum_labels.hpp"
#include "openosc/settings/color_value.hpp"

namespace openosc::plot {
class PluginLayer;
// The plot's colours. FollowSource uses the channel colour for the level and cursor ink for the time marker.
// tagText: Contrast writes on a coloured tag (zero tags, the active cursor's) in the ink that
// contrasts with that tag (ColorContrast); readout: neutral texts on the plot (scales, record-edge
// and spectrum labels). The Scope appearance's Trigger, TagText and Readout roles (ScopeLook).
// channels: the on-screen CH1 and CH2 slots' colours; view: the slot each input shows in (channel()).
struct Palette {
    static constexpr uint32_t FollowSource = 0xffffffffu, Contrast = 0xfffffffeu;
    uint32_t background = 0, grid = 0, channels[2]{}, math = 0, reference = 0xa78bfa, cursor = 0xe2e8f0;
    uint32_t trigger = FollowSource, tagText = Contrast, readout = 0xe2e8f0;
    ChannelView view;
    uint32_t channel(unsigned input) const { return channels[view.slot(input)]; } // An input's colour on screen.
    uint32_t triggerColor(unsigned source) const { return trigger == FollowSource ? channel(source) : trigger; }
    uint32_t tagInk(uint32_t fill) const { return tagText == Contrast ? ColorContrast::ink(fill) : tagText; }
};
// The trigger level marker's limit feedback (issue #61), drawn in the right margin only. limit: the
// level at the upper (+1) or lower (-1) end of its range, a small "!" badge beside the marker while
// it stays there; pulse: a press against that end, the marker drawn taller (TriggerPulse's beats).
struct TriggerMark {
    int8_t limit = 0;
    bool pulse = false;
    bool operator==(const TriggerMark &o) const { return limit == o.limit && pulse == o.pulse; }
    bool operator!=(const TriggerMark &o) const { return !(*this == o); }
};
class Painter {
public:
    // frame: the whole waveform object; the plot is frame less the PlotFrame margins.
    Painter(lv_layer_t *layer, const lv_area_t &frame, Model &model, const Palette &palette,
            bool inlineScales = true, TriggerMark trigger = {}, int counterHeight = 0, int noteHeight = 0,
            uint8_t bottomInset = 0)
        : layer_(layer), frame_(frame), area_(plotArea(frame, model.options())), model_(model), palette_(palette), inlineScales_(inlineScales),
          trigger_(trigger), bottomInset_(bottomInset), counterHeight_(counterHeight), noteHeight_(noteHeight) {}
    void draw();
    static lv_area_t plotArea(const lv_area_t &frame, const Options &options) {
        const auto fitted = PlotFrame::fit(PlotFrame::plotWidth(lv_area_get_width(&frame)),
                                           PlotFrame::plotHeight(lv_area_get_height(&frame)), options.usesSquareGrid());
        const int x = frame.x1 + PlotFrame::Left + fitted.x, y = frame.y1 + PlotFrame::Top + fitted.y;
        return {x, y, x + fitted.width - 1, y + fitted.height - 1};
    }

private:
    void grid();
    // A channel's trace colour at its brightness (GitHub #86), once a layer: the marks, tags and
    // labels keep the channel's own colour (Palette::channels).
    uint32_t traceColor(unsigned channel) const;
    void recordGaps(const RecordGaps &gaps);      // The window's parts outside the record (record_edges.cpp).
    void recordEdges(const RecordGaps &gaps);     // Their dashed edges, over the grid.
    void recordGapLabels(const RecordGaps &gaps);
    void traces();
#if !defined(OPENOSC_LITE)
    void filterTags(); // Channel > Filter over the bottom left (traces.cpp).
    void glow(unsigned channel);
    void density(unsigned channel); // A graded channel's density plane, from its own palette (GitHub #85).
    bool densityShown(unsigned channel) const; // Graded with levels to draw: no trace, no glow over it.
    void spectrum();
    // The harmonics in the distortion readout, marked over the FFT trace. Last: clear of every text drawn.
    [[gnu::noinline]] void harmonicMarkers();
    [[gnu::noinline]] void waterfall(); // The FFT waterfall's rows, sweep marker and frequency strip (GitHub #571).
    [[gnu::noinline]] void eye();       // The eye diagram's planes, mask, status and strip (eye_drawing.cpp).
#endif
#if OPENOSC_PLUGINS
    // What a plugin adds to a time view (PluginLayer, plugin_drawing.cpp): its curve and its marks.
    [[gnu::noinline]] void pluginLayer();
    [[gnu::noinline]] void pluginCurve(const PluginLayer &layer, double perDivision); // Its path buffer stays off the texts' frames.
    [[gnu::noinline]] void pluginLabel(const PluginLayer &layer, double perDivision);
    [[gnu::noinline]] void pluginMarks(const PluginLayer &layer, bool belowLabel);
#endif
#if !defined(OPENOSC_LITE)
    void unavailable(); // The FFT has no result: its note in the plot.
    // The FFT caption ("FFT CH1 AC Hann N2048", or a shorter one) within `room` pixels where it can be
    // made to fit: its box width, 0 when even the short caption does not fit; `size` its text size.
    int spectrumCaption(const char *prefix, char *label, size_t capacity, int room, unsigned &size) const;
#endif
    void persistence();
    void markers();
    void triggerMarkers(); // The level and position markers with their guides, before the first record too.
    void cursors();
    void scales();
    // `at`, `rows`: the columns' places on show (Model::columnMap, Model::rowMap); the FFT's trace has axes of its own.
    void trace(const Trace &trace, uint32_t color, uint8_t opacity, unsigned width, Style style,
               int offset = 0, bool center = false, const ColumnMap &at = {}, const RowMap &rows = {});
    void queueTrace(const Trace &trace, uint32_t color, uint8_t opacity, unsigned width, Style style, int offset, bool center,
                    const ColumnMap &at, const RowMap &rows);
    void xy(const Point *points, unsigned count, uint32_t color, uint8_t opacity, unsigned width,
            Style style);
    void text(const char *text, int x, int y, uint32_t color, int width = 90, bool solid = false, unsigned size = 12);
    void tag(const char *text, int x, int y, uint32_t foreground, uint32_t background);
    void fill(const lv_area_t &box, uint32_t color);
    void line(int x1, int y1, int x2, int y2, uint32_t color, uint8_t opacity = 255, bool dashed = false, unsigned width = 1);
    void cursorLine(CursorLine name, const char *label, int x1, int y1, int x2, int y2, int tagX, int tagY);
    void triangle(Point a, Point b, Point c, uint32_t color);
    void zeroTag(unsigned channel, int zero, int centre, int bottom);
    LabelBox clipBox(unsigned channel) const { // Its CLIP mark.
        return {int(model_.viewport().width) - 45, 14 + int(palette_.view.slot(channel)) * 14, 44};
    }
    void limitBadge(int y, int limit, int h, uint32_t color); // TriggerMark::limit beside the marker at y.
    lv_layer_t *layer_;
    lv_area_t frame_, area_; // area_: the plot; drawing coordinates are relative to its corner.
    Model &model_;
    const Palette &palette_;
    bool inlineScales_;
    TriggerMark trigger_;
    uint8_t bottomInset_;
    int counterHeight_, noteHeight_;
#if !defined(OPENOSC_LITE)
    SpectrumLabels spectrumLabels_{}; // The FFT view's labels, set by spectrum() before its cursors().
#endif
    // The texts stacked at the bottom left, from `top` down: the channel filters' tags (traces()), then the
    // cursors' readouts. None: below any plot.
    struct Foot {
        int16_t top = INT16_MAX, right = 0;
        void add(int y, int end) { top = int16_t(y); right = std::max(right, int16_t(end)); }
    } foot_;
    Point cursorTags_[4]; // The cursors' letters, set by cursorLine().
};
class Path {
public:
    Path(lv_layer_t *layer, const lv_area_t &area, uint32_t color, uint8_t opacity, unsigned width,
         Statistics &statistics);
    Path(lv_draw_task_t *task, const lv_area_t &area, uint32_t color, Statistics &statistics);
    ~Path() { flush(false); }
    void vertex(int x, int y);
    void gap();

private:
    void flush(bool keepLast);
    lv_layer_t *layer_;
    const lv_area_t &area_;
    lv_draw_line_dsc_t descriptor_;
    lv_point_precise_t points_[64];
    unsigned count_ = 0;
    Statistics &statistics_;
    lv_draw_task_t *task_ = nullptr;
};
} // namespace openosc::plot
