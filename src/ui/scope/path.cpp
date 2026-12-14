#include "openosc/ui/scope/painter.hpp"
#include "line_strip.hpp"
#include "src/draw/lv_draw_private.h"

namespace openosc::plot {
namespace {
// An LVGL horizontal segment covers [min(x1, x2), max(x1, x2)) on its row.
// Join consecutive segments in the same direction within a batch, preserving
// gaps, reversals and the draw order of batches from different paths.
unsigned joinHorizontal(lv_point_precise_t *points, unsigned count) {
    unsigned size = 2;
    for (unsigned i = 2; i < count; ++i) {
        const auto &first = points[size - 2];
        auto &middle = points[size - 1];
        const auto last = points[i];
        if (first.y == middle.y && middle.y == last.y && last.y != LV_DRAW_LINE_POINT_NONE &&
            first.x != LV_DRAW_LINE_POINT_NONE && last.x != LV_DRAW_LINE_POINT_NONE &&
            ((first.x < middle.x && middle.x < last.x) || (first.x > middle.x && middle.x > last.x))) {
            middle = last;
        } else {
            points[size++] = last;
        }
    }
    return size;
}
} // namespace

Path::Path(lv_layer_t *layer, const lv_area_t &area, uint32_t color, uint8_t opacity, unsigned width,
           Statistics &statistics)
    : layer_(layer), area_(area), statistics_(statistics) {
    lv_draw_line_dsc_init(&descriptor_);
    descriptor_.color = lv_color_hex(color);
    descriptor_.opa = opacity;
    descriptor_.width = width;
    descriptor_.raw_end = true;
}
Path::Path(lv_draw_task_t *task, const lv_area_t &area, uint32_t color, Statistics &statistics)
    : Path(task->target_layer, area, color, LV_OPA_COVER, 1, statistics) {
    task_ = task;
    descriptor_.base.layer = layer_;
}
void Path::flush(bool keep) {
    if (count_ >= 2) {
        descriptor_.points = points_;
        descriptor_.point_cnt = descriptor_.width == 1 && descriptor_.opa == LV_OPA_COVER
            ? joinHorizontal(points_, count_) : count_;
        if (task_)
            drawLineStrip(task_, descriptor_);
        else
            lv_draw_line(layer_, &descriptor_);
        ++statistics_.drawBatches;
    }
    if (keep && count_) {
        // Compaction only moves vertices left, leaving the original last slot intact.
        points_[0] = points_[count_ - 1];
        count_ = 1;
    } else
        count_ = 0;
}
void Path::vertex(int x, int y) {
    const lv_point_precise_t point = {lv_value_precise_t(area_.x1 + x), lv_value_precise_t(area_.y1 + y)};
    if (count_ && points_[count_ - 1].x == point.x && points_[count_ - 1].y == point.y)
        return;
    if (count_ == 64)
        flush(true);
    points_[count_++] = point;
}
void Path::gap() {
    if (!count_ || points_[count_ - 1].x == LV_DRAW_LINE_POINT_NONE)
        return;
    if (count_ == 64)
        flush(false);
    points_[count_++] = {LV_DRAW_LINE_POINT_NONE, LV_DRAW_LINE_POINT_NONE};
}
} // namespace openosc::plot
