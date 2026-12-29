#include "openosc/ui/scope/painter.hpp"
#include "openosc/ui/scope/plugin_choice.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/render_idle.hpp"
#include "openosc/ui/components/elements.hpp"
#include "trace_geometry.hpp"
#include "src/draw/lv_draw_private.h"
#include <algorithm>
#include <cstdio>

namespace openosc::plot {
namespace {
static_assert(LV_USE_OS == LV_OS_NONE);

struct TraceTask {
    lv_draw_sw_callback_dsc_t descriptor{};
    const Trace *trace;
    Statistics *statistics;
    uint32_t color;
    unsigned columns;
    Style style;
    bool center;
    int16_t offset;
    ColumnMap at;
    RowMap rows;

    // Release the two path buffers before entering the render idle service.
    __attribute__((noinline)) void draw(lv_draw_task_t *task) const {
        auto origin = task->area;
        origin.y1 += offset;
        Path path(task, origin, color, *statistics);
        Path extrema(task, origin, color, *statistics);
        traceGeometry(*trace, columns, style, center, at, rows, path, extrema);
    }

    static void render(lv_draw_task_t *task, const lv_draw_sw_callback_dsc_t *descriptor) {
        reinterpret_cast<const TraceTask *>(descriptor)->draw(task);
#if defined(OPENOSC_APPLICATION)
        RenderIdle::run(lv_tick_get());
#endif
    }
};
} // namespace

void Painter::trace(const Trace &trace, uint32_t color, uint8_t opacity, unsigned width, Style style,
                    int offset, bool center, const ColumnMap &at, const RowMap &rows) {
    if (!trace.enabled || !opacity)
        return;
    if (width == 1 && opacity == LV_OPA_COVER && layer_->color_format == LV_COLOR_FORMAT_RGB565) {
        // The projected trace stays alive and stable throughout this refresh.
        TraceTask task{{}, &trace, &model_.statistics(), color, model_.viewport().width, style, center, int16_t(offset), at, rows};
        task.descriptor.base.dsc_size = sizeof(task);
        task.descriptor.render = TraceTask::render;
        lv_draw_sw_callback(layer_, &area_, &task.descriptor);
        return;
    }
    queueTrace(trace, color, opacity, width, style, offset, center, at, rows);
}

// Submission can dispatch the callback immediately. Keep the queued path
// buffers off that call stack when the callback path is selected.
__attribute__((noinline)) void Painter::queueTrace(const Trace &trace, uint32_t color, uint8_t opacity,
                                                   unsigned width, Style style, int offset, bool center,
                                                   const ColumnMap &at, const RowMap &rows) {
    auto origin = area_;
    origin.y1 += offset;
    Path path(layer_, origin, color, opacity, width, model_.statistics());
    Path extrema(layer_, origin, color, opacity, width, model_.statistics());
    traceGeometry(trace, model_.viewport().width, style, center, at, rows, path, extrema);
}
// Out of line: its path buffer stays off WaveformWidget::draw's frame, which the spectrum's queued
// trace and a draw wait run under.
__attribute__((noinline)) void Painter::xy(const Point *points, unsigned count, uint32_t color, uint8_t opacity,
                                           unsigned width, Style style) {
    if (!opacity)
        return;
    Path path(layer_, area_, color, opacity, width, model_.statistics());
    xyGeometry(points, count, style, path);
}
void Painter::traces() {
    const auto &o = model_.options();
    const auto &s = model_.storage();
    if (o.persistenceMs) persistence();
    if (o.mode == Mode::XY) {
        if (!model_.xyCount()) {
            text(tr(TextId::PlotXyNeedsBoth), 8, 18, palette_.readout, 180);
            return;
        }
#if !defined(OPENOSC_LITE)
        if (o.glow) glow(0);
#endif
        xy(s.xy, model_.xyCount(), traceColor(0), o.channels[0].opacity, o.channels[0].width, o.style); // CH1's trace.
        return;
    }
#if !defined(OPENOSC_LITE)
    if (model_.hasReference())
        trace(s.reference, palette_.reference, 160, 1, s.reference.sparsePoints ? Style::Points : Style::Vectors,
              model_.referenceOffset(), true);
#endif
    // Each layer back to front: the selected channel last, over the other.
    const auto order = model_.traceOrder();
    const ColumnMap at = model_.columnMap(); // A new window clears the reference and the peaks.
#if !defined(OPENOSC_LITE)
    if (o.glow)
        for (const unsigned c : order)
            if (c < 2 && !densityShown(c)) glow(c);
#endif
    for (const unsigned c : order) {
        if (c == MathView::TraceIndex) {
            if (PluginChoice::builtInMath(o)) trace(s.traces[c], palette_.math, 220, 1, o.style, 0, false, at);
            continue;
        }
        const auto &channel = o.channels[c];
        const uint32_t color = traceColor(c);
        const int offset = model_.positionOffset(c);
        if (o.peakHold)
            trace(s.peaks[c], color, 65U * channel.opacity / 255, 1, Style::Envelope, offset);
#if defined(OPENOSC_LITE)
        trace(s.traces[c], color, channel.opacity, channel.width, o.style, offset, false, at, model_.rowMap(c));
#else
        // A graded channel is its density, the newest record included; with none yet (cleared by a
        // change of the view, or held before a record), its trace.
        if (densityShown(c)) density(c);
        else trace(s.traces[c], color, channel.opacity, channel.width, o.style, offset, false, at, model_.rowMap(c));
#endif
    }
    if (PluginChoice::builtInMath(o) && !s.traces[MathView::TraceIndex].enabled) { // Why, for the advanced operations.
#if defined(OPENOSC_LITE)
        const TextId id = TextId::PlotMathUnavailable;
        const int top = std::max(counterHeight_, noteHeight_);
        const int width = model_.viewport().width - 16;
#else
        const auto issue = model_.mathIssue();
        const TextId id = issue == MathIssue::Cutoff ? TextId::PlotMathCutoff :
                          issue == MathIssue::Period ? TextId::PlotMathPeriod : TextId::PlotMathUnavailable;
        const int top = std::max(counterHeight_, noteHeight_);
        const int width = model_.viewport().width - 16 - (model_.hasReference() && !top ? 28 : 0);
#endif
        const char *hint = tr(id);
        if (ui::Elements::textWidth(hint, 12) > width) hint = tr(id, i18n::Variant::Short);
        text(hint, 8, 3 + top, palette_.math, width);
    }
#if !defined(OPENOSC_LITE)
    if (model_.hasReference())
        text("REF", model_.viewport().width - 28, 3, palette_.reference, 28);
#endif
    if (o.averaging > 1)
        text("AVG", 8, model_.viewport().height - 14 - bottomInset_, palette_.readout, 30);
#if !defined(OPENOSC_LITE)
    filterTags();
#endif
}
#if !defined(OPENOSC_LITE)
// Channel > Filter: over the bottom left, a tag for each channel the projection filtered, the on-screen
// CH1 above CH2. Applied: its filter in the channel's colour ("CH1 Low-pass 5kHz", or "CH1 LPF" without
// Show filter details or the room for it). Refused: always the reason, on a fill of that colour, as the trace is unfiltered.
void Painter::filterTags() {
    constexpr int Left = 8, Row = LabelBox::Height, RightMarks = 40; // The clip arrows (markers()).
    const auto &o = model_.options();
    const auto &filters = model_.filters();
    // The bottom row is AVG's, Legacy's scales' or, with cursors over the FFT, the THD's.
    const bool taken = o.averaging > 1 || inlineScales_ ||
                       (o.mode == Mode::SpectrumOverlay && o.spectrum.thd && (o.cursors.time || o.cursors.voltage));
    int y = model_.viewport().height - Row - bottomInset_ - (taken ? Row : 0);
    for (unsigned slot = 2; slot-- > 0;) { // From the bottom row up.
        const unsigned c = palette_.view.input(slot), number = palette_.view.number(c);
        const auto state = model_.filterState(c);
        if (state == FilterState::Off) continue;
        const auto &filter = filters.channels[c];
        const bool refused = state == FilterState::Refused;
        char label[128]; // Persian takes up to three bytes a letter.
        const auto fits = [&] { return ui::Elements::textWidth(label) + 4 <= int(model_.viewport().width) - Left - RightMarks; };
        if (refused) {
            const auto issue = model_.filterIssue(c);
            const auto reason = [&](i18n::Variant variant) {
                const i18n::Integer channel{long(number)};
                if (issue == MathIssue::Cutoff) i18n::format<TextId::PlotFilterCutoff>(label, sizeof label, variant, channel);
                else if (issue == MathIssue::Period) i18n::format<TextId::PlotFilterPeriod>(label, sizeof label, variant, channel);
                else return false;
                return fits();
            };
            if (!reason(i18n::Variant::Full) && !reason(i18n::Variant::Short)) std::snprintf(label, sizeof label, "CH%u RAW", number);
        } else {
            char name[64];
            describeFilter(filter, name, sizeof name);
            std::snprintf(label, sizeof label, "CH%u %s", number, name);
            if (!filters.details() || !fits()) std::snprintf(label, sizeof label, "CH%u %s", number, filterMark(filter.kind()));
        }
        const uint32_t color = palette_.channel(c); // At its full brightness, however dim the trace.
        tag(label, Left, y, refused ? palette_.tagInk(color) : color, refused ? color : palette_.background);
        foot_.add(y, Left + ui::Elements::textWidth(label) + 4);
        y -= Row;
    }
}
#endif
} // namespace openosc::plot
