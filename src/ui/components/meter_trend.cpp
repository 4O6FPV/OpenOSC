#include "openosc/ui/components/meter_trend.hpp"
#include "openosc/ui/text_direction.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/format/meter.hpp"
#include "openosc/data/decimal.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <initializer_list>

namespace openosc::ui {
namespace {
constexpr int LabelHeight = MeterTrend::LabelHeight, LabelMargin = 2;
constexpr uint8_t LabelOpacity = LV_OPA_70; // The max and min texts' patch: the curve still shows through it.
constexpr int DashWidth = 3, DashGap = 3, ExtremumGap = 3; // The extrema's dashed lines, after their labels.
constexpr int MarkDash = 2, MarkGap = 2; // A HOLD's two dashed lines: their dashes, the pixels between them.
constexpr unsigned ValueDivisions = 4; // About this many round value steps over the window's range.
constexpr uint8_t BreakFlag = 0x80; // An overload with valid readings in the same column.
constexpr uint8_t BreakRow = 254; // An overload with no valid readings.
static_assert(MeterTrend::PlotHeight < BreakRow - BreakFlag);
void duration(unsigned seconds, char *output, size_t capacity) { // "2 s", "5 min", "1 h".
    if (seconds >= 3600 && seconds % 3600 == 0) std::snprintf(output, capacity, "%u h", seconds / 3600);
    else if (seconds >= 60 && seconds % 60 == 0) std::snprintf(output, capacity, "%u min", seconds / 60);
    else std::snprintf(output, capacity, "%u s", seconds);
}
}
unsigned MeterTrend::timeDivisions(unsigned seconds) {
    static constexpr unsigned steps[] = {1, 2, 5, 10, 15, 20, 30, 60, 120, 300, 600, 900, 1200, 1800, 3600, 7200, 14400};
    for (unsigned step : steps)
        if (seconds % step == 0 && seconds / step <= 6) return seconds / step;
    return 1;
}

double MeterTrend::valueStep(double range, unsigned divisions) {
    const double raw = range / (divisions ? divisions : 1);
    const double power = std::pow(10.0, std::floor(std::log10(raw)));
    const double fraction = raw / power;
    return (fraction <= 1 ? 1 : fraction <= 2 ? 2 : fraction <= 5 ? 5 : 10) * power;
}
// The whole trend, one object (its labels and an lv_chart took a fifth more of LVGL's heap): the
// plot's background, the grid, the HOLD marks, the curve, the side borders, the max and min over the
// plot's left corners and the time axis under it. The extrema's lines dashed, Inset rows inside the
// plot's top and bottom (through the middle of the max and min texts, from just after them), the round
// values between them solid.
void MeterTrend::drawPlot(lv_event_t *event) {
    auto &self = *static_cast<MeterTrend *>(lv_event_get_user_data(event));
    auto *layer = lv_event_get_layer(event);
    lv_area_t whole;
    lv_obj_get_coords(self.plot_, &whole);
    const lv_area_t area = {whole.x1, whole.y1, whole.x2, whole.y1 + PlotHeight - 1};
    const Texts &texts = *self.texts_;
    lv_draw_rect_dsc_t background;
    lv_draw_rect_dsc_init(&background);
    background.bg_color = lv_color_hex(self.backgroundColor_);
    lv_draw_rect(layer, &background, &area);
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_hex(self.gridColor_); line.width = 1;
    const int top = area.y1 + Inset, height = PlotHeight - 2 * Inset;
    const auto draw = [&](int y, int32_t from) {
        line.p1 = {lv_value_precise_t(from), lv_value_precise_t(y)};
        line.p2 = {lv_value_precise_t(area.x2), lv_value_precise_t(y)};
        lv_draw_line(layer, &line);
    };
    const lv_font_t *font = Elements::font(12);
    // Leave room for the minus sign inside the plot border while keeping the digits aligned.
    const int sign = lv_font_get_glyph_width(font, '-', 0);
    const auto left = [&](const char *text, int x) { return x + LabelMargin + (*text == '-' ? 0 : sign); };
    const auto after = [&](const char *text) { // Past the max or min text: it stays legible on the line.
        if (!*text) return area.x1;
        lv_point_t size;
        lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        return int32_t(left(text, area.x1) + size.x + ExtremumGap);
    };
    // The time lines: the divisions inside the side borders, full height.
    {
        const int inside = lv_area_get_width(&area) - 2;
        for (unsigned i = 1; i < self.timeDivisions_; ++i) {
            const int x = area.x1 + 1 + int(i) * inside / int(self.timeDivisions_);
            line.p1 = {lv_value_precise_t(x), lv_value_precise_t(area.y1)};
            line.p2 = {lv_value_precise_t(x), lv_value_precise_t(area.y2)};
            lv_draw_line(layer, &line);
        }
    }
    const double range = self.gridTop_ - self.gridBottom_, step = self.gridStep_;
    if (range > 0 && step > 0 && std::isfinite(range / step) && range / step <= 20) {
        for (double value = std::ceil(self.gridBottom_ / step) * step; value < self.gridTop_; value += step) {
            const double fraction = (value - self.gridBottom_) / range;
            if (fraction < .03 || fraction > .97) continue; // On an extremum's line.
            draw(top + int(std::lround(height * (1 - fraction))), area.x1);
        }
    }
    // The extrema's dashed lines over the time and value lines (none crosses them out).
    line.dash_width = DashWidth; line.dash_gap = DashGap;
    draw(top, after(texts.maximum)); draw(top + height, after(texts.minimum)); // The highest and the lowest reading.
    line.dash_width = line.dash_gap = 0;
    if (range > 0 && step > 0 && std::isfinite(range / step) && range / step <= 20) {
        // Zero, when the window reaches it, over the others in the time axis labels' colour (from after a
        // label's text when it is an extremum).
        if (self.gridBottom_ <= 0 && self.gridTop_ >= 0) {
            line.color = lv_color_hex(self.zeroColor_);
            const double fraction = -self.gridBottom_ / range;
            const int32_t from = fraction <= 0 ? after(texts.minimum) : fraction >= 1 ? after(texts.maximum) : area.x1;
            draw(top + int(std::lround(height * (1 - fraction))), from);
        }
    }
    // Over every grid line (the curve still over them):
    // Each HOLD: two dashed lines, MarkGap pixels apart, at its column, in the zero line's colour.
    {
        lv_draw_line_dsc_t mark = line;
        mark.color = lv_color_hex(self.zeroColor_); mark.dash_width = MarkDash; mark.dash_gap = MarkDash;
        for (unsigned i = 0; i < self.markCount_; ++i) {
            const int x = columnX(area, unsigned(self.marks_[i]));
            for (const int at : {x - 1, x + MarkGap}) {
                // Within the max and min labels' rows: nothing past their patches as the mark passes under them.
                mark.p1 = {lv_value_precise_t(at), lv_value_precise_t(area.y1 + 1)};
                mark.p2 = {lv_value_precise_t(at), lv_value_precise_t(area.y2 - 1)};
                lv_draw_line(layer, &mark);
            }
        }
    }
    self.drawCurve(layer, area);
    // The side borders over the zero line, the HOLD marks and the curve.
    line.color = lv_color_hex(self.gridColor_); line.dash_width = line.dash_gap = 0;
    for (const int x : {int(area.x1), int(area.x2)}) { // The side borders.
        line.p1 = {lv_value_precise_t(x), lv_value_precise_t(area.y1)};
        line.p2 = {lv_value_precise_t(x), lv_value_precise_t(area.y2 + 1)};
        lv_draw_line(layer, &line);
    }
    // The texts, over the plot (transparent: the curve shows through around them).
    lv_draw_label_dsc_t label;
    ui::TextDirection::init(label);
    label.font = font; label.text_local = 1; // Copied: the buffers change before a deferred draw.
    const auto text = [&](const char *value, int x1, int x2, int y, lv_text_align_t align, uint32_t color) {
        if (!*value) return;
        label.text = value; label.align = align; label.color = lv_color_hex(color);
        const lv_area_t box = {x1, y, x2, y + LabelHeight - 1};
        lv_draw_label(layer, &label, &box);
    };
    const auto extremum = [&](const char *value, int y) { // On a translucent patch of the plot's background.
        if (!*value) return;
        lv_point_t size;
        lv_text_get_size(&size, value, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        lv_draw_rect_dsc_t patch;
        lv_draw_rect_dsc_init(&patch);
        patch.bg_color = lv_color_hex(self.backgroundColor_); patch.bg_opa = LabelOpacity; patch.radius = 2;
        const int x = left(value, area.x1);
        const lv_area_t box = {area.x1 + 1, y, x + size.x + 1, y + LabelHeight - 1};
        lv_draw_rect(layer, &patch, &box);
        text(value, x, area.x2, y, LV_TEXT_ALIGN_LEFT, self.inkColor_);
    };
    extremum(texts.maximum, area.y1 + 1);
    extremum(texts.minimum, area.y2 - LabelHeight);
    if (texts.empty)
        text(tr(TextId::TrendNoSamples), area.x1, area.x2, area.y1 + (PlotHeight - LabelHeight) / 2, LV_TEXT_ALIGN_CENTER, self.zeroColor_);
    const int axis = whole.y1 + AxisY; // The time axis: the span, the grid's steps (centred), Now.
    text(texts.span, left(texts.span, whole.x1), whole.x2, axis, LV_TEXT_ALIGN_LEFT, self.zeroColor_);
    text(texts.scale, whole.x1, whole.x2, axis, LV_TEXT_ALIGN_CENTER, self.zeroColor_);
    text(tr(TextId::TrendNow), whole.x1, whole.x2, axis, LV_TEXT_ALIGN_RIGHT, self.zeroColor_);
}
// Column c of the window across the inside of the side borders, a column clear each side.
int MeterTrend::columnX(const lv_area_t &area, unsigned c) {
    return area.x1 + 1 + int(c + 1) * (lv_area_get_width(&area) - 2) / int(dmm::History::Columns + 1);
}
// The curve over the grid, drawn here (no lv_chart: its point arrays took a twelfth of LVGL's heap):
// each column's minimum and maximum (rows_: from the plot's top), the one nearer the previous point
// first, so a spike stays a stroke at any span. Empty columns connect across; HOLD and overload
// break the curve. A single reading without a connecting stroke is a MarkerSize square.
void MeterTrend::drawCurve(lv_layer_t *layer, const lv_area_t &area) const {
    if (!rows_) return;
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_hex(curveColor_); line.width = 2;
    const lv_area_t &clip = layer->_clip_area;
    const auto segment = [&](int x1, int y1, int x2, int y2) {
        if (std::max(x1, x2) + line.width < clip.x1 || std::min(x1, x2) - line.width > clip.x2 ||
            std::max(y1, y2) + line.width < clip.y1 || std::min(y1, y2) - line.width > clip.y2) return;
        line.p1 = {lv_value_precise_t(x1), lv_value_precise_t(y1)};
        line.p2 = {lv_value_precise_t(x2), lv_value_precise_t(y2)};
        lv_draw_line(layer, &line);
    };
    unsigned mark = 0;
    bool joined = false, singlePoint = false;
    int lastX = 0, lastY = 0;
    const auto finish = [&] {
        if (singlePoint) {
            lv_draw_rect_dsc_t dot;
            lv_draw_rect_dsc_init(&dot);
            dot.bg_color = line.color;
            const lv_area_t box = {lastX - MarkerSize / 2, lastY - MarkerSize / 2, lastX + MarkerSize / 2, lastY + MarkerSize / 2};
            lv_draw_rect(layer, &dot, &box);
        }
        singlePoint = joined = false;
    };
    for (unsigned c = 0; c < dmm::History::Columns; ++c) {
        while (mark < markCount_ && unsigned(marks_[mark]) <= c) { finish(); ++mark; }
        const auto firstRow = rows_[2 * c];
        if (firstRow == NoRow) continue;
        const bool overload = (firstRow & BreakFlag) != 0;
        if (overload) finish();
        if (firstRow == BreakRow) continue;
        const int x = columnX(area, c);
        int a = area.y1 + (firstRow & ~BreakFlag), b = area.y1 + rows_[2 * c + 1];
        if (joined && std::abs(lastY - b) < std::abs(lastY - a)) std::swap(a, b);
        if (joined) segment(lastX, lastY, x, a);
        if (a != b) segment(x, a, x, b);
        singlePoint = !joined && a == b;
        lastX = x; lastY = b; joined = true;
        if (overload) finish(); // The envelope is known, but its order relative to OL is not.
    }
    finish();
}
void MeterTrend::holdMarks(const int16_t *columns, unsigned count) {
    if (count == markCount_ && std::equal(columns, columns + count, marks_)) return;
    std::copy(columns, columns + count, marks_);
    markCount_ = count;
    lv_obj_invalidate(plot_);
}
void MeterTrend::text(char *into, size_t capacity, const char *value) {
    if (!std::strncmp(into, value, capacity - 1)) return;
    std::snprintf(into, capacity, "%s", value);
    lv_obj_invalidate(plot_);
}
void MeterTrend::grid(double bottom, double top, double step) {
    if (bottom == gridBottom_ && top == gridTop_ && step == gridStep_ && timeDivisions_ == drawnDivisions_) return;
    gridBottom_ = bottom; gridTop_ = top; gridStep_ = step; drawnDivisions_ = timeDivisions_;
    lv_obj_invalidate(plot_);
}
void MeterTrend::spanText(unsigned seconds, char *output, size_t capacity) {
    if (seconds >= 3600 && seconds % 3600 == 0) std::snprintf(output, capacity, "-%u h", seconds / 3600);
    else if (seconds >= 60 && seconds % 60 == 0) std::snprintf(output, capacity, "-%u min", seconds / 60);
    else std::snprintf(output, capacity, "-%u s", seconds);
}
void MeterTrend::create(lv_obj_t *parent, const Theme &theme) {
    plot_ = lv_obj_create(parent); lv_obj_remove_style_all(plot_);
    lv_obj_set_pos(plot_, 0, Top);
    lv_obj_set_size(plot_, lv_pct(100), AxisY + LabelHeight);
    lv_obj_set_scrollable(plot_, false);
    backgroundColor_ = theme.background; gridColor_ = theme.grid; zeroColor_ = theme.muted;
    curveColor_ = theme.accent; inkColor_ = theme.foreground;
    // Once, from the LVGL heap (AXI, not DTCM): the screen host lives as long as the UI.
    rows_ = static_cast<uint8_t *>(lv_malloc(2 * dmm::History::Columns));
    texts_ = static_cast<Texts *>(lv_malloc_zeroed(sizeof(Texts)));
    LV_ASSERT_MALLOC(rows_); LV_ASSERT_MALLOC(texts_);
    std::fill(rows_, rows_ + 2 * dmm::History::Columns, NoRow);
    lv_obj_add_event_cb(plot_, drawPlot, LV_EVENT_DRAW_MAIN, this);
    // A rebuilt view (a theme or language change) deletes the object: its buffers with it.
    lv_obj_add_event_cb(plot_, [](lv_event_t *event) {
        auto &self = *static_cast<MeterTrend *>(lv_event_get_user_data(event));
        if (lv_event_get_target(event) != self.plot_) return; // A newer one was created already.
        lv_free(self.rows_); lv_free(self.texts_);
        self.rows_ = nullptr; self.texts_ = nullptr; self.plot_ = nullptr;
    }, LV_EVENT_DELETE, this);
}
void MeterTrend::palette(const MeterLook &look) {
    const auto &palette = look.palette;
    const uint32_t background = look.color(MeterRole::Background), curve = look.color(MeterRole::Bar);
    if (backgroundColor_ == background && gridColor_ == palette.line && zeroColor_ == palette.muted && curveColor_ == curve &&
        inkColor_ == palette.ink) return;
    backgroundColor_ = background; gridColor_ = palette.line; zeroColor_ = palette.muted; curveColor_ = curve; inkColor_ = palette.ink;
    lv_obj_invalidate(plot_);
}
// The scale is in the value as shown (REL's offset, degF), from the window's lowest to its highest
// reading; the curve's rows are kept (rows_) and redrawn only on a change.
void MeterTrend::update(const dmm::History *history, uint64_t nowUs, Quantity quantity, double reference, bool relative,
                        bool peerRelative, const char *temperatureUnit) {
    const unsigned seconds = dmm::History::SpanSeconds[history ? history->span() : dmm::History::DefaultSpan];
    const unsigned timeLines = timeDivisions(seconds) + 1;
    char text[64], step[24]; // text: the scale's two steps at their longest.
    spanText(seconds, text, sizeof text);
    this->text(texts_->span, sizeof texts_->span, text);
    duration(seconds / (timeLines - 1), step, sizeof step);
    // The window's envelope.
    bool any = false;
    double low = 0, high = 0;
    dmm::History::Column column;
    for (unsigned c = 0; history && c < dmm::History::Columns; ++c) {
        if (!history->column(c, nowUs, column) || column.empty()) continue;
        if (!any || column.minimum < low) low = column.minimum;
        if (!any || column.maximum > high) high = column.maximum;
        any = true;
    }
    const bool temperature = quantity == Quantity::Temperature, delta = relative || peerRelative;
    const double offset = relative ? reference : 0;
    const auto shown = [&](double si) { return temperature ? dmm::TemperatureUnits::display(si - offset, temperatureUnit, delta) : si - offset; };
    // The scale: exactly the window's lowest and highest readings (a flat window: its value mid-plot).
    const double bottom = any ? shown(low) : 0, top = any ? shown(high) : 1;
    const double scale = top - bottom;
    timeDivisions_ = timeLines - 1; // drawPlot's time lines (redrawn with the scale below).
    // The value lines in round steps between the extrema (the scale keeps them exact).
    const double valueStep = any && scale > 0 && std::isfinite(scale) ? MeterTrend::valueStep(scale, ValueDivisions) : 0;
    grid(bottom, top, valueStep);
    // Rows from the plot's top: the highest reading on the top dashed line, the lowest on the bottom one.
    const auto row = [&](double si) {
        const double normalized = scale > 0 && std::isfinite(scale) ? (shown(si) - bottom) / scale : .5;
        return uint8_t(Inset + std::lround((1 - std::clamp(normalized, 0.0, 1.0)) * (PlotHeight - 2 * Inset)));
    };
    // The HOLD marks in the window: drawPlot draws them and breaks the curve at each.
    int16_t marks[dmm::History::MaxMarks];
    unsigned markCount = 0;
    for (unsigned i = 0; history && i < dmm::History::MaxMarks; ++i) {
        unsigned c;
        if (history->markColumn(i, nowUs, c)) marks[markCount++] = int16_t(c);
    }
    std::sort(marks, marks + markCount);
    holdMarks(marks, markCount);
    bool changed = false;
    for (unsigned c = 0; c < dmm::History::Columns; ++c) {
        uint8_t low = NoRow, high = NoRow;
        if (any && history->column(c, nowUs, column)) {
            if (column.empty()) low = BreakRow;
            else {
                low = row(column.minimum) | (column.overload ? BreakFlag : 0);
                high = row(column.maximum);
            }
        }
        if (rows_[2 * c] != low || rows_[2 * c + 1] != high) { rows_[2 * c] = low; rows_[2 * c + 1] = high; changed = true; }
    }
    if (changed) lv_obj_invalidate(plot_);
    if (texts_->empty == any) { texts_->empty = !any; lv_obj_invalidate(plot_); }
    static constexpr const char *units[] = {"", "V", "A", "Ohm", "F", "Hz"};
    const char *unit = unsigned(quantity) < std::size(units) ? MeterText::unit(units[unsigned(quantity)]) : "";
    // A value as shown, its unit (with its prefix) a space after the number: "10.4 mV", "20.5 °C".
    const auto format = [&](double value, unsigned precision, char *output, size_t capacity) {
        if (!temperature) {
            char text[32];
            if (!plot::Format::quantity(value, unit, text, sizeof text, precision)) { output[0] = 0; return; }
            size_t cut = std::strlen(text) - std::min(std::strlen(text), std::strlen(unit));
            if (cut && std::strchr("pnumkMG", text[cut - 1])) --cut; // The SI prefix goes with the unit.
            if (cut && text[cut]) std::snprintf(output, capacity, "%.*s %s", int(cut), text, text + cut);
            else std::snprintf(output, capacity, "%s", text);
            return;
        }
        // Fixed decimals, as the reading (Decimal::number turns 275.12 into 2.7512e+2 at 5 digits): the
        // extrema at the reading's 0.1 degree, a step at what it needs (50, 0.5, 0.05).
        char digits[24]{};
        const double magnitude = std::fabs(value);
        const unsigned decimals = precision >= 5 ? 1 : magnitude >= 1 ? 0 : magnitude >= .1 ? 1 : 2;
        if (!Decimal::fixed(value, decimals, digits, sizeof digits)) Decimal::number(value, digits, sizeof digits, precision);
        std::snprintf(output, capacity, "%s %s", digits, MeterText::unit(temperatureUnit));
    };
    if (!(valueStep > 0) || !std::isfinite(valueStep)) {
        std::snprintf(text, sizeof text, "%s/div", step);
    } else {
        char value[24];
        format(valueStep, 3, value, sizeof value);
        std::snprintf(text, sizeof text, "%s/div   %s/div", step, value);
    }
    this->text(texts_->scale, sizeof texts_->scale, text);
    if (!any) { this->text(texts_->maximum, sizeof texts_->maximum, ""); this->text(texts_->minimum, sizeof texts_->minimum, ""); return; }
    format(top, 5, text, sizeof text); this->text(texts_->maximum, sizeof texts_->maximum, text);
    format(bottom, 5, text, sizeof text); this->text(texts_->minimum, sizeof texts_->minimum, text);
}
} // namespace openosc::ui
