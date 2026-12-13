#pragma once
#include "lvgl.h"

namespace openosc::ui {
// Each text takes its base direction from its own letters (LVGL's AUTO): a text with Arabic-script
// letters (Persian) reads right to left, every other text left to right as before. The layout of
// the widgets does not change: LVGL mirrors rows and scrolling only for an explicit RTL base.
// Without LV_USE_BIDI (scripts/build.py: no Arabic-script language in the catalog) LVGL ignores
// directions, and these helpers leave everything as LVGL sets it.
class TextDirection {
public:
    // Labels and draw descriptors below `root` inherit AUTO (the style default is LTR).
    static void follow([[maybe_unused]] lv_obj_t *root) {
#if LV_USE_BIDI
        lv_obj_set_style_base_dir(root, LV_BASE_DIR_AUTO, LV_PART_MAIN);
#endif
    }
    // A raw lv_draw_label() descriptor: lv_draw_label_dsc_init() sets LTR, which would keep a
    // Persian sentence's words, readings and units in left-to-right order.
    static void init(lv_draw_label_dsc_t &descriptor) {
        lv_draw_label_dsc_init(&descriptor);
#if LV_USE_BIDI
        descriptor.bidi_dir = LV_BASE_DIR_AUTO;
#endif
    }
};
} // namespace openosc::ui
