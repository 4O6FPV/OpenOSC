#pragma once
#include "lvgl.h"

extern "C" {
LV_FONT_DECLARE(openosc_ui_11c); // IBM Plex Sans 11, condensed (wdth 85): the Scope footer's narrow fallback.
LV_FONT_DECLARE(openosc_ui_12);
LV_FONT_DECLARE(openosc_ui_14);
LV_FONT_DECLARE(openosc_ui_24);
LV_FONT_DECLARE(openosc_icons_12);
LV_FONT_DECLARE(openosc_icons_24);
LV_FONT_DECLARE(openosc_mono_12);
LV_FONT_DECLARE(openosc_mono_14);
LV_FONT_DECLARE(openosc_mono_24);
LV_FONT_DECLARE(openosc_numeric_32);
LV_FONT_DECLARE(openosc_numeric_40);
LV_FONT_DECLARE(openosc_numeric_56);
LV_FONT_DECLARE(openosc_ibm_52);
LV_FONT_DECLARE(openosc_ibm_64);
LV_FONT_DECLARE(openosc_ibm_72);
LV_FONT_DECLARE(openosc_ibm_80);
LV_FONT_DECLARE(openosc_mono_64);
LV_FONT_DECLARE(openosc_mono_72);
LV_FONT_DECLARE(openosc_mono_80);
LV_FONT_DECLARE(openosc_segment_52);
LV_FONT_DECLARE(openosc_segment_64);
LV_FONT_DECLARE(openosc_segment_72);
LV_FONT_DECLARE(openosc_segment_80);
// The localized faces' fallbacks (scripts/build_fonts.py): the ideographs of locales/*.json at each
// text size, the menus' down arrow before them at 12 px, and the Hangul syllables and the Arabic
// presentation forms (scripts/arabic_script.py) after them.
LV_FONT_DECLARE(openosc_arrows_12);
LV_FONT_DECLARE(openosc_cjk_12);
LV_FONT_DECLARE(openosc_cjk_14);
LV_FONT_DECLARE(openosc_cjk_24);
LV_FONT_DECLARE(openosc_hangul_12);
LV_FONT_DECLARE(openosc_hangul_14);
LV_FONT_DECLARE(openosc_hangul_24);
LV_FONT_DECLARE(openosc_arabic_12);
LV_FONT_DECLARE(openosc_arabic_14);
LV_FONT_DECLARE(openosc_arabic_24);
}
