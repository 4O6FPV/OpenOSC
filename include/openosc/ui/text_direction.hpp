#pragma once
#include "lvgl.h"

namespace openosc::ui {
// Each text takes its base direction from its own letters (LVGL's AUTO): a text with Arabic-script
// letters (Persian) reads right to left, every other text left to right as before. The layout of
// the widgets does not change: LVGL mirrors rows and scrolling only for an explicit RTL base.
class TextDirection {
public:
    // Labels and draw descriptors below `root` inherit AUTO (the style default is LTR).
    static void follow(lv_obj_t *root) { lv_obj_set_style_base_dir(root, LV_BASE_DIR_AUTO, LV_PART_MAIN); }
    // A raw lv_draw_label() descriptor: lv_draw_label_dsc_init() sets LTR, which would keep a
    // Persian sentence's words, readings and units in left-to-right order.
    static void init(lv_draw_label_dsc_t &descriptor) {
        lv_draw_label_dsc_init(&descriptor);
        descriptor.bidi_dir = LV_BASE_DIR_AUTO;
    }
};
} // namespace openosc::ui
