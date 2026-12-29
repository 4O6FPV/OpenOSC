#include "openosc/ui/scope/painter.hpp"
#include "openosc/ui/text_direction.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/i18n/text.hpp"
#include <algorithm>
#include "openosc/ui/components/elements.hpp"

namespace openosc::plot {
void Painter::draw() {
    const lv_area_t saved = layer_->_clip_area;
    const auto within = [&](const lv_area_t &a) {
        return lv_area_t{std::max(saved.x1, a.x1), std::max(saved.y1, a.y1), std::min(saved.x2, a.x2), std::min(saved.y2, a.y2)};
    };
    const auto empty = [](const lv_area_t &a) { return a.x1 > a.x2 || a.y1 > a.y2; };
    // Out of line: the grid's and the record edges' path buffers stay off this frame, under which the
    // spectrum's queued trace and a draw wait run.
    const auto background = [this](const RecordGaps &gaps) __attribute__((noinline)) {
        recordGaps(gaps);
        grid();
        recordEdges(gaps);
    };
    // One clear of the whole waveform frame: the plot and the marker margins, including a dirty
    // area confined to a margin (the parent may have another background, and old marker pixels
    // must disappear). The plot needs no second fill of its own.
    const lv_area_t clipped = within(area_), margins = within(frame_);
    if (empty(margins)) return;
    layer_->_clip_area = margins;
    fill(frame_, palette_.background);
    const auto &view = model_.viewport();
    const bool ready = model_.hasFrame() && view.width == lv_area_get_width(&area_) && view.height == lv_area_get_height(&area_);
    const auto mode = model_.options().mode;
#if defined(OPENOSC_LITE)
    const bool plot = !empty(clipped);
#else
    const bool plot = !empty(clipped), spectrumOnly = model_.options().spectrumOnly();
#endif
    if (plot) {
        layer_->_clip_area = clipped;
        model_.statistics().drawBatches = 0;
        // Time traces only: X-Y and the spectrum have no time axis to run off the record.
        const RecordGaps gaps = ready && (mode == Mode::Time || mode == Mode::SpectrumOverlay)
            ? RecordGaps::of(model_.viewport(), model_.metadata().samples) : RecordGaps{};
        background(gaps);
        if (!ready)
            text(tr(TextId::NoData), std::max<int>(2, (lv_area_get_width(&area_) - 60) / 2),
                 lv_area_get_height(&area_) / 2 - 6, palette_.readout);
#if defined(OPENOSC_LITE)
        else traces();
#else
        else if (mode == Mode::Waterfall) waterfall();
        else if (mode == Mode::Eye) eye();
        else if (spectrumOnly) spectrum();
        else traces();
#endif
        // The overlay's spectrum spans the whole width over its own frequency axis: the words
        // would read as if it ended there, so it keeps only the tint and the edge.
        if (mode == Mode::Time) recordGapLabels(gaps);
#if OPENOSC_PLUGINS
        if (ready && model_.options().timeView()) pluginLayer();
#endif
    }
#if defined(OPENOSC_LITE)
    if (ready) {
#else
    if (ready && !spectrumOnly && mode != Mode::Eye) { // The eye has its own marks (eye_drawing.cpp).
#endif
        // Include the side margins when painting the markers and their guides.
        if (!empty(margins)) { layer_->_clip_area = margins; markers(); }
        if (plot) {
            layer_->_clip_area = clipped;
#if defined(OPENOSC_LITE)
            cursors();
            if (inlineScales_) scales();
#else
            const bool thdOverlay = mode == Mode::SpectrumOverlay && model_.options().spectrum.thd;
            if (!thdOverlay) cursors();
            if (inlineScales_) scales();
            if (mode == Mode::SpectrumOverlay) spectrum();
            if (thdOverlay) cursors();
#endif
        }
    } else if (!model_.hasFrame()) { // Normal and Single wait for the first trigger with its markers shown (GitHub #777).
        layer_->_clip_area = margins;
        triggerMarkers();
    }
#if !defined(OPENOSC_LITE)
    if (plot) harmonicMarkers();
#endif
    layer_->_clip_area = saved;
}
uint32_t Painter::traceColor(unsigned channel) const {
    return ColorShade::toward(palette_.channel(channel), palette_.background, model_.options().channels[channel & 1].brightness);
}
void Painter::fill(const lv_area_t &box, uint32_t color) {
    lv_draw_rect_dsc_t rectangle;
    lv_draw_rect_dsc_init(&rectangle);
    rectangle.bg_color = lv_color_hex(color);
    rectangle.bg_opa = LV_OPA_COVER;
    lv_draw_rect(layer_, &rectangle, &box);
}
void Painter::tag(const char *value, int x, int y, uint32_t foreground, uint32_t background) {
    const int width = ui::Elements::textWidth(value) + 4;
    const lv_area_t box = {area_.x1 + x, area_.y1 + y, area_.x1 + x + width - 1, area_.y1 + y + 13};
    fill(box, background);
    text(value, x + 2, y, foreground, width - 2);
}
void Painter::line(int x1, int y1, int x2, int y2, uint32_t color, uint8_t opacity, bool dashed, unsigned width) {
    lv_draw_line_dsc_t descriptor;
    lv_draw_line_dsc_init(&descriptor);
    descriptor.color = lv_color_hex(color);
    descriptor.opa = opacity;
    descriptor.raw_end = true;
    descriptor.width = lv_value_precise_t(width);
    descriptor.p1 = {lv_value_precise_t(area_.x1 + x1), lv_value_precise_t(area_.y1 + y1)};
    descriptor.p2 = {lv_value_precise_t(area_.x1 + x2), lv_value_precise_t(area_.y1 + y2)};
    if (dashed) {
        descriptor.dash_width = 3;
        descriptor.dash_gap = 3;
    }
    lv_draw_line(layer_, &descriptor);
    ++model_.statistics().drawBatches;
}
void Painter::text(const char *value, int x, int y, uint32_t color, int width, bool solid, unsigned size) {
    lv_area_t box = {area_.x1 + x, area_.y1 + y, area_.x1 + x + width - 1, area_.y1 + y + 13};
    if (solid) fill(box, palette_.background);
    lv_draw_label_dsc_t descriptor;
    ui::TextDirection::init(descriptor);
    descriptor.font = ui::Elements::font(size);
    descriptor.color = lv_color_hex(color);
    descriptor.text = value;
    descriptor.text_local = 1;
    ui::TextDiagnostics::drawn("Plot", value, descriptor.font, width);
    lv_draw_label(layer_, &descriptor, &box);
}
void Painter::triangle(Point a, Point b, Point c, uint32_t color) {
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(color);
    const Point points[] = {a, b, c};
    for (unsigned i = 0; i < 3; ++i)
        d.p[i] = {lv_value_precise_t(area_.x1 + points[i].x), lv_value_precise_t(area_.y1 + points[i].y)};
    lv_draw_triangle(layer_, &d);
}
} // namespace openosc::plot
