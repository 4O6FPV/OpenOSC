#pragma once
#include "lvgl.h"
#include <algorithm>
#include <cmath>

namespace openosc::ui {
// A pen on a symbol box: Tabler Icons coordinates (0..24, docs/ui/icons/tabler) scaled to the height,
// round caps like the SVGs. The DMM function signs (FunctionSymbols) and the keys' card signs draw with it.
struct TablerPen {
    lv_layer_t *layer;
    float x, y, scale;
    lv_color_t color;
    int stroke() const { return std::max(1, int(std::ceil(2 * scale))); }
    lv_point_precise_t at(float u, float v) const { return {lv_value_precise_t(x + u * scale), lv_value_precise_t(y + v * scale)}; }
    void line(float u1, float v1, float u2, float v2) const {
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        d.color = color; d.width = stroke(); d.round_start = d.round_end = 1;
        d.p1 = at(u1, v1); d.p2 = at(u2, v2);
        lv_draw_line(layer, &d);
    }
    void polyline(const float (*points)[2], unsigned count) const {
        for (unsigned i = 1; i < count; ++i) line(points[i - 1][0], points[i - 1][1], points[i][0], points[i][1]);
    }
    void arc(float cu, float cv, float radius, int start, int end) const { // Degrees clockwise from +x.
        lv_draw_arc_dsc_t d;
        lv_draw_arc_dsc_init(&d);
        d.color = color; d.width = stroke(); d.rounded = 1;
        const auto centre = at(cu, cv);
        d.center = {int32_t(std::lround(centre.x)), int32_t(std::lround(centre.y))};
        d.radius = uint16_t(std::lround(radius * scale + stroke() / 2.f));
        d.start_angle = start; d.end_angle = end;
        lv_draw_arc(layer, &d);
    }
    // The language sign (Settings' F3 card, GitHub #201), the outline world: the circle, the parallels
    // M3.6 9h16.8 and M3.6 15h16.8, and the meridians, arcs of radius 17 through (11.5, 3)-(11.5, 21)
    // and (12.5, 3)-(12.5, 21), their centres 14.42 beside them.
    void globe() const {
        arc(12, 12, 9, 0, 360);
        line(3.6f, 9, 20.4f, 9); line(3.6f, 15, 20.4f, 15);
        arc(25.92f, 12, 17, 148, 212); arc(-1.92f, 12, 17, 328, 32);
    }
};
} // namespace openosc::ui
