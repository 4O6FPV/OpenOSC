#pragma once
#include "lvgl.h"

namespace openosc::plot {
// Draws a line descriptor's point list inside a software draw task. This matches
// lv_draw_line_iterate() with lv_draw_sw_line(). Short steep width-1 segments on an
// RGB565 layer get LVGL's line masks and RGB565 mix without the generic mask
// buffer and blend path. Other segments use lv_draw_sw_line().
void drawLineStrip(lv_draw_task_t *task, const lv_draw_line_dsc_t &descriptor);
} // namespace openosc::plot
