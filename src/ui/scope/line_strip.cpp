#include "line_strip.hpp"
#include "src/draw/lv_draw_private.h"
#include "src/draw/sw/blend/lv_draw_sw_blend_private.h"
#include "src/draw/sw/lv_draw_sw.h"
#include <cstring>
#include <type_traits>

namespace openosc::plot {
namespace {
static_assert(std::is_integral_v<lv_value_precise_t>, "Steep segments assume integer line points");

// A segment is short enough for one row of the mask window: |dx| + 3 pixels.
constexpr int32_t MaxSpan = 13;
constexpr int32_t MaxWindow = MaxSpan + 3;
// Rows bound the mask arithmetic within 32 bits: (1 << 20) / |dx| * dy < 2^31.
constexpr int32_t MaxRise = 1023;

// LVGL's line mask parameters (lv_draw_sw_mask_line_points_init()) for a steep
// line from p1 to p2 with p1.y < p2.y and 0 < |dx| <= dy <= MaxRise. Both masks
// of a width-1 segment share them and differ only in origin and side.
struct Steepness {
    int32_t xy, yx; // xy is never 0 within MaxRise.
    Steepness(int32_t dx, int32_t dy) : xy(((1 << 20) / dy * dx) >> 10), yx(((1 << 20) / dx * dy) >> 10) {}
};

inline __attribute__((always_inline)) lv_opa_t mix(lv_opa_t mask, lv_opa_t value) {
    if (value >= LV_OPA_MAX) return mask;
    if (value <= LV_OPA_MIN) return 0;
    return LV_UDIV255(mask * value);
}

// lv_draw_mask_line() for a steep line with nonzero steepness (line_mask_steep()
// in lv_draw_sw_mask.c), including its byte truncations. Inverted keeps the right
// side. The row is relative to the line origin. Returns false for a transparent row.
template <bool Inverted>
inline __attribute__((always_inline)) bool steepMask(lv_opa_t *mask, int32_t x, int32_t y, int32_t len,
                                                     const Steepness &s) {
    const auto put = [&](int32_t k, lv_opa_t m) {
        if (k >= 0 && k < len) mask[k] = mix(mask[k], Inverted ? lv_opa_t(255 - m) : m);
    };
    const int32_t at = (s.xy * y) >> 10;
    if (at + (s.xy > 0) < x) return Inverted;
    if (at > x + len) return !Inverted;

    const int32_t xs = ((y * 256) * s.xy) >> 10, xe = (((y + 1) * 256) * s.xy) >> 10;
    int32_t xsi = xs >> 8, xsf = xs & 0xFF;
    const int32_t xei = xe >> 8, xef = xe & 0xFF;
    int32_t k = xsi - x;
    if (xsi != xei && s.xy < 0 && xsf == 0) {
        xsf = 0xFF;
        xsi = xei;
        --k;
    }
    if (xsi != xei && s.xy < 0) {
        const int32_t yInters = (xsf * -s.yx) >> 10;
        put(k, lv_opa_t((yInters * xsf) >> 9));
        const int32_t xInters = ((255 - yInters) * -s.xy) >> 10;
        put(k - 1, lv_opa_t(255 - (((255 - yInters) * xInters) >> 9)));
        if (Inverted) {
            k = xsi - x - 1;
            if (k > 0 && k <= len) std::memset(mask, 0, k);
        } else {
            ++k;
            if (k > len) return true;
            if (k >= 0) std::memset(mask + k, 0, len - k);
        }
        return true;
    }
    if (xsi == xei) {
        put(k, lv_opa_t((xsf + xef) >> 1));
        ++k;
    } else {
        const int32_t yInters = ((255 - xsf) * s.yx) >> 10;
        put(k, lv_opa_t(255 - ((yInters * (255 - xsf)) >> 9)));
        const int32_t xInters = ((255 - yInters) * s.xy) >> 10;
        put(k + 1, lv_opa_t(((255 - yInters) * xInters) >> 9));
        k += 2;
    }
    if (Inverted) {
        k = xsi - x;
        if (k >= len) return false; // At len LVGL either reports transparent or clears the row.
        if (k > 0) std::memset(mask, 0, k);
    } else {
        if (k > len) k = len;
        if (k == 0) return false;
        if (k > 0) std::memset(mask + k, 0, len - k);
    }
    return true;
}

class Strip {
public:
    Strip(lv_draw_task_t *task, const lv_draw_line_dsc_t &descriptor)
        : task_(task), layer_(task->target_layer), color_(lv_color_to_u16(descriptor.color)),
          prepared_(LV_COLOR_MIX_16_PREPARE(color_)), direct_(direct(*layer_, descriptor)) {}

    // Draws p1..p2 as lv_draw_sw_line() does, or returns false to leave the segment to it.
    // Not inlined: its mask row stays off the stack of the lv_draw_sw_line() fallback.
    __attribute__((noinline)) bool segment(const lv_point_precise_t &a, const lv_point_precise_t &b) const {
        if (!direct_ || a.x == b.x || a.y == b.y) return false;
        // draw_line_skew() orders the end points by y.
        const auto &p1 = a.y < b.y ? a : b, &p2 = a.y < b.y ? b : a;
        const int32_t dx = p2.x - p1.x, dy = p2.y - p1.y;
        if (LV_ABS(dx) > dy || LV_ABS(dx) > MaxSpan || dy > MaxRise) return false;

        const lv_area_t &clip = task_->clip_area;
        const int32_t left = LV_MIN(p1.x, p2.x), right = LV_MAX(p1.x, p2.x);
        // lv_draw_sw_line() skips a line whose own box misses the clip area.
        if (left > clip.x2 || right < clip.x1 || p1.y > clip.y2 || p2.y < clip.y1) return true;
        // Width-1 skew window, one pixel around the box.
        const int32_t x1 = LV_MAX(left - 1, clip.x1), x2 = LV_MIN(right + 1, clip.x2);
        const int32_t y1 = LV_MAX(p1.y - 1, clip.y1), y2 = LV_MIN(p2.y + 1, clip.y2);
        // The window lies in the clip area, which LVGL keeps inside the layer buffer. A window
        // outside the buffer is left to LVGL: go_to_xy() checks its first pixel, this its last.
        const lv_draw_buf_t &buffer = *layer_->draw_buf;
        auto *base = static_cast<uint8_t *>(
            lv_draw_layer_go_to_xy(layer_, x1 - layer_->buf_area.x1, y1 - layer_->buf_area.y1));
        if (!base || uint32_t(x2 - layer_->buf_area.x1) >= buffer.header.w ||
            uint32_t(y2 - layer_->buf_area.y1) >= buffer.header.h)
            return false;

        const Steepness steepness(dx, dy);
        const int32_t len = x2 - x1 + 1;
        for (int32_t y = y1; y <= y2; ++y) {
            lv_opa_t mask[MaxWindow];
            std::memset(mask, LV_OPA_COVER, len);
            if (steepMask<false>(mask, x1 - (p1.x + 1), y - p1.y, len, steepness) &&
                steepMask<true>(mask, x1 - p1.x, y - p1.y, len, steepness))
                blend(reinterpret_cast<uint16_t *>(base + uint32_t(y - y1) * buffer.header.stride), mask, len);
        }
        return true;
    }

private:
    // The masked RGB565 fill of lv_draw_sw_blend_color_to_rgb565() at full opacity.
    void blend(uint16_t *pixel, const lv_opa_t *mask, int32_t len) const {
        for (int32_t i = 0; i < len; ++i) {
            const uint32_t alpha = mask[i];
            if (alpha >= LV_OPA_MAX) pixel[i] = color_;
            else if (alpha) LV_COLOR_MIX_16_TO_16_PREPARED(pixel[i], prepared_, pixel[i], alpha);
        }
    }
    static bool direct(const lv_layer_t &layer, const lv_draw_line_dsc_t &d) {
        return d.width == 1 && d.opa >= LV_OPA_MAX && d.raw_end && !d.round_start && !d.round_end &&
               layer.color_format == LV_COLOR_FORMAT_RGB565 && layer.draw_buf && layer.draw_buf->data &&
               layer.draw_buf->header.cf == LV_COLOR_FORMAT_RGB565 &&
               !lv_draw_sw_get_blend_handler(LV_COLOR_FORMAT_RGB565);
    }

    lv_draw_task_t *task_;
    lv_layer_t *layer_;
    uint16_t color_;
    uint32_t prepared_;
    bool direct_;
};
} // namespace

// Not inlined: its descriptor copy stays off the frame of Path::flush() on the LVGL queue path.
__attribute__((noinline)) void drawLineStrip(lv_draw_task_t *task, const lv_draw_line_dsc_t &descriptor) {
    const lv_point_precise_t *points = descriptor.points;
    if (!points) {
        lv_draw_sw_line(task, &descriptor);
        return;
    }
    const Strip strip(task, descriptor);
    lv_draw_line_dsc_t single = descriptor;
    single.points = nullptr;
    single.point_cnt = 0;
    for (int32_t i = 1; i < descriptor.point_cnt; ++i) {
        const auto &a = points[i - 1], &b = points[i];
        if (a.x == LV_DRAW_LINE_POINT_NONE || a.y == LV_DRAW_LINE_POINT_NONE ||
            b.x == LV_DRAW_LINE_POINT_NONE || b.y == LV_DRAW_LINE_POINT_NONE)
            continue;
        if (strip.segment(a, b)) continue;
        single.p1 = a;
        single.p2 = b;
        lv_draw_sw_line(task, &single);
    }
}
} // namespace openosc::plot
