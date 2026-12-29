#include "openosc/ui/scope/painter.hpp"
#include "openosc/ui/scope/plugin_choice.hpp"
#include "openosc/ui/scope/tag_digits.hpp"
#include <algorithm>

namespace openosc::plot {
namespace {
constexpr int SmallestSpan = 20; // Pixels less one: a smaller plot has no markers.
// The triangle rasterizer centers a tip between columns. This alpha mask centers it on the guide's pixel.
constexpr int PositionHalfWidth = 4;
constexpr int PositionWidth = 2 * PositionHalfWidth + 1;
constexpr int PositionHeight = PlotFrame::TriggerHeight;
constexpr uint8_t PositionAlpha[] = {
    128, 255, 255, 255, 255, 255, 255, 255, 128,
      0, 232, 255, 255, 255, 255, 255, 232,   0,
      0,  96, 255, 255, 255, 255, 255,  96,   0,
      0,   0, 208, 255, 255, 255, 208,   0,   0,
      0,   0,  72, 255, 255, 255,  72,   0,   0,
      0,   0,   0, 184, 255, 184,   0,   0,   0,
      0,   0,   0,   0, 144,   0,   0,   0,   0,
};
static_assert(sizeof PositionAlpha == PositionWidth * PositionHeight);
constexpr auto PositionImage = [] {
    lv_image_dsc_t image{};
    image.header.magic = LV_IMAGE_HEADER_MAGIC;
    image.header.cf = LV_COLOR_FORMAT_A8;
    image.header.w = image.header.stride = PositionWidth;
    image.header.h = PositionHeight;
    image.data_size = sizeof PositionAlpha;
    image.data = PositionAlpha;
    return image;
}();
} // namespace

// Channel and level markers stay in the side margins. A level outside the plot shows
// as an arrow at the margin's end.
void Painter::markers() {
    const auto &o = model_.options();
    const int w = model_.viewport().width - 1, h = model_.viewport().height - 1;
    if (w < SmallestSpan || h < SmallestSpan)
        return;
    if (o.mode == Mode::XY) {
        text("XY", w - 20, 3, palette_.readout, 20);
        return;
    }
    const auto &traces = model_.storage().traces;
    const int offsets[] = {model_.positionOffset(0), model_.positionOffset(1)};
    constexpr auto math = MathView::TraceIndex;
    for (unsigned c = 0; c < 2; ++c)
        if (traces[c].enabled) {
            const auto color = palette_.channel(c);
            const int slot = int(palette_.view.slot(c)); // Each mark's row or column: its on-screen slot's.
            if (traces[c].adcClipped) {
                const auto box = clipBox(c);
                text(slot ? "2 CLIP" : "1 CLIP", box.x, box.y, color, box.width);
            }
            bool top = traces[c].clippedTop, bottom = traces[c].clippedBottom;
            const RowMap rows = model_.rowMap(c);
            if (offsets[c] || rows.scaled()) {
                top = bottom = false;
                for (unsigned x = 0; x <= unsigned(w) && !(top && bottom); ++x) {
                    const auto &column = traces[c].columns[x];
                    if (column.first == Missing) continue;
                    const int a = rows(column.a) + offsets[c], b = rows(column.b) + offsets[c];
                    top |= std::min(a, b) < 0;
                    bottom |= std::max(a, b) > h;
                }
            }
            if (top)
                text("^", w - 12 - slot * 12, 0, color, 12);
            if (bottom)
                text("v", w - 12 - slot * 12, h - 13 - bottomInset_, color, 12);
        }
    if (o.showZero) {
        const int zero[2] = {traces[0].zero + offsets[0], traces[1].zero + offsets[1]};
        const bool shown[2] = {traces[0].enabled, traces[1].enabled};
        int centre[2];
        ZeroTags::place(zero, shown, h + 1, centre);
        for (unsigned c = 0; c < 2; ++c)
            if (shown[c]) zeroTag(c, zero[c], centre[c], h);
        if (PluginChoice::builtInMath(o) && traces[math].enabled)
            zeroTag(math, traces[math].zero, ZeroTags::mathCentre(traces[math].zero, h + 1, shown, centre), h);
    }
    if (PluginChoice::builtInMath(o) && traces[math].enabled) {
        if (traces[math].clippedTop) text("^", w - 36, 0, palette_.math, 12);
        if (traces[math].clippedBottom) text("v", w - 36, h - 13 - bottomInset_, palette_.math, 12);
    }
    triggerMarkers();
}
void Painter::triggerMarkers() {
    if (!model_.triggerMarkersVisible()) return;
    const int w = lv_area_get_width(&area_) - 1, h = lv_area_get_height(&area_) - 1;
    if (w < SmallestSpan || h < SmallestSpan) return;
    const unsigned source = unsigned(model_.triggerChannel());
    const bool guides = model_.triggerLinesEnabled();
    const auto color = palette_.triggerColor(source); // The Trigger role, else the source channel's colour.
    // Trigger level: right margin, pointing at the plot edge.
    const int right = w + 1, outer = w + PlotFrame::Right;
    const int y = model_.triggerY();
    const int offPlotHeight = trigger_.pulse ? 7 : 5;
    if (y < 0) triangle({int16_t(right), int16_t(offPlotHeight)}, {int16_t(outer), int16_t(offPlotHeight)}, {int16_t((right + outer) / 2), 0}, color);
    else if (y > h) triangle({int16_t(right), int16_t(h - offPlotHeight)}, {int16_t(outer), int16_t(h - offPlotHeight)}, {int16_t((right + outer) / 2), int16_t(h)}, color);
    else {
        if (guides) line(0, y, w, y, color, 65, true);
        const int half = trigger_.pulse ? 7 : 4; // A press against a limit: taller, still only in the margin.
        triangle({int16_t(outer), int16_t(y - half)}, {int16_t(right), int16_t(y)}, {int16_t(outer), int16_t(y + half)}, color);
    }
    if (trigger_.limit) limitBadge(std::clamp(y, 0, h), trigger_.limit, h, color);
    // The time marker overlays the trace. Give it the cursor colour unless the user
    // chose a specific trigger colour. An untriggered record marks its pretrigger point.
    if (!model_.triggerPlaced()) return;
    const uint32_t markerColor = palette_.trigger == Palette::FollowSource ? palette_.cursor : color;
    const int x = model_.triggerX();
    if (x < 0) triangle({6, 0}, {6, PositionHeight}, {0, PositionHeight / 2}, markerColor);
    else if (x > w) triangle({int16_t(w - 6), 0}, {int16_t(w - 6), PositionHeight}, {int16_t(w), PositionHeight / 2}, markerColor);
    else {
        if (guides) line(x, 0, x, h, color, 55, true);
        lv_draw_image_dsc_t marker;
        lv_draw_image_dsc_init(&marker);
        marker.src = &PositionImage;
        marker.recolor = lv_color_hex(markerColor);
        marker.recolor_opa = LV_OPA_COVER;
        const int column = area_.x1 + x;
        const lv_area_t bounds{column - PositionHalfWidth, area_.y1,
                               column + PositionHalfWidth, area_.y1 + PositionHeight - 1};
        lv_draw_image(layer_, &marker, &bounds);
    }
}
// A warning triangle with "!" in the right margin, on the side of the marker away from its limit
// (below an upper one, above a lower one), the other side where the plot has no room. Its ink is the
// TagText role on the trigger colour, as on the zero tags.
void Painter::limitBadge(int y, int limit, int h, uint32_t color) {
    constexpr int Height = 10, Gap = 8; // Gap: clear of the marker, also while it pulses (7).
    const int right = lv_area_get_width(&area_), outer = right + PlotFrame::Right - 1, middle = (right + outer) / 2;
    const int below = y + Gap, above = y - Gap - Height + 1;
    const int top = limit > 0 ? (below + Height - 1 <= h ? below : above) : (above >= 0 ? above : below);
    const int base = top + Height - 1;
    triangle({int16_t(middle), int16_t(top)}, {int16_t(outer + 1), int16_t(base + 1)}, {int16_t(right), int16_t(base + 1)}, color);
    const auto ink = palette_.tagInk(color);
    const int x = area_.x1 + middle, y0 = area_.y1 + top;
    fill({x, y0 + 3, x, y0 + 6}, ink); // The stroke and the dot of "!".
    fill({x, y0 + 8, x, y0 + 8}, ink);
}
// The channel's zero: a box with its digit in the left margin at `centre` and a tip to the plot
// edge at the zero itself (or, for a zero above or below the plot, an arrow that way).
void Painter::zeroTag(unsigned c, int zero, int centre, int h) {
    const bool math = c == MathView::TraceIndex;
    const auto color = math ? palette_.math : palette_.channel(c);
    const unsigned digit = palette_.view.slot(c); // The on-screen number, as its colour.
    const int left = -PlotFrame::Left, half = PlotFrame::TagHeight / 2, tip = left + PlotFrame::TagWidth;
    fill({area_.x1 + left, area_.y1 + centre - half, area_.x1 + tip - 1, area_.y1 + centre + half}, color);
    // The digit: TagDigits' raster, centred (two tag pixels on each side), one fill per run.
    // "M" and the operation's sign (docs/SCOPE_MATH.md): + - x / integral d L H N A.
    static constexpr uint8_t glyphs[][5] = {
        {0b1010000, 0b1110000, 0b1110111, 0b1010000, 0b1010000},  // Off (unused)
        {0b1010000, 0b1110010, 0b1110111, 0b1010010, 0b1010000},  // +
        {0b1010000, 0b1110000, 0b1110111, 0b1010000, 0b1010000},  // -
        {0b1010000, 0b1110101, 0b1110010, 0b1010101, 0b1010000},  // x
#if defined(OPENOSC_LITE)
        {0b1010010, 0b1110000, 0b1110111, 0b1010000, 0b1010010}}; // ÷
    static_assert(sizeof glyphs / sizeof *glyphs == unsigned(Math::Divide) + 1);
#else
        {0b1010010, 0b1110000, 0b1110111, 0b1010000, 0b1010010},  // ÷
        {0b1010011, 0b1110010, 0b1110010, 0b1010010, 0b1010110},  // integral
        {0b1010001, 0b1110001, 0b1110111, 0b1010101, 0b1010111},  // d
        {0b1010100, 0b1110100, 0b1110100, 0b1010100, 0b1010111},  // L (low-pass)
        {0b1010101, 0b1110101, 0b1110111, 0b1010101, 0b1010101},  // H (high-pass)
        {0b1010000, 0b1110110, 0b1110101, 0b1010101, 0b1010101},  // n (notch 50)
        {0b1010000, 0b1110110, 0b1110101, 0b1010101, 0b1010101},  // n (notch 60)
        {0b1010010, 0b1110101, 0b1110111, 0b1010101, 0b1010101}}; // A (average)
    static_assert(sizeof glyphs / sizeof *glyphs == unsigned(Math::Count));
#endif
#if defined(OPENOSC_LITE)
    const auto &glyph = glyphs[unsigned(model_.options().math)]; // Options::valid().
#else
    const auto &glyph = glyphs[unsigned(model_.options().math) < unsigned(Math::Count) ? unsigned(model_.options().math) : 2];
#endif
    const int width = math ? 7 : TagDigits::Width, height = math ? 5 : TagDigits::Height;
    const int x0 = left + (PlotFrame::TagWidth - width) / 2, y0 = centre - height / 2;
    const uint32_t ink = palette_.tagInk(color);
    const auto pixel = [&](int x, int y) { return math ? ((glyph[y] >> (6 - x)) & 1U) != 0 : TagDigits::ink(digit, x, y); };
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width;) {
            if (!pixel(x, y)) { ++x; continue; }
            const int start = x;
            while (x < width && pixel(x, y)) ++x;
            fill({area_.x1 + x0 + start, area_.y1 + y0 + y, area_.x1 + x0 + x - 1, area_.y1 + y0 + y}, ink);
        }
    const int middle = (left + tip - 1) / 2, arrow = PlotFrame::ArrowHeight;
    if (zero < 0)
        triangle({int16_t(left), int16_t(centre - half - 1)}, {int16_t(tip - 1), int16_t(centre - half - 1)},
                 {int16_t(middle), int16_t(centre - half - arrow)}, color);
    else if (zero > h)
        triangle({int16_t(left), int16_t(centre + half + 1)}, {int16_t(tip - 1), int16_t(centre + half + 1)},
                 {int16_t(middle), int16_t(centre + half + arrow)}, color);
    else
        triangle({int16_t(tip), int16_t(centre - 3)}, {int16_t(tip), int16_t(centre + 3)}, {int16_t(-1), int16_t(zero)}, color);
}
} // namespace openosc::plot
