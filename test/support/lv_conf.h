// LVGL for the host tests of env:native_ui: the firmware's text rendering (include/lv_conf.h: RGB565,
// the same heap, the OpenOSC fonts with RLE-compressed CJK) without its STM32 drawing back end.
#pragma once
#define LV_CONF_H
#include <stdlib.h>
#define LV_COLOR_DEPTH 16
#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_RGB565
#define LV_USE_OS LV_OS_NONE
#define LV_MEM_SIZE (60 * 1024U)
#define LV_USE_DRAW_DMA2D 0
#define LV_USE_LOG 0
#define LV_USE_ASSERT_NULL 1
#define LV_USE_ASSERT_MALLOC 1
#define LV_ASSERT_HANDLER abort();
#define LV_USE_THEME_DEFAULT 0
#define LV_USE_THEME_SIMPLE 0
#define LV_USE_THEME_MONO 0
#define LV_FONT_CUSTOM_DECLARE LV_FONT_DECLARE(openosc_ui_12)
#define LV_FONT_DEFAULT &openosc_ui_12
#define LV_USE_FONT_COMPRESSED 1
// Right-to-left runs (Persian) ordered at draw time, as in a firmware whose catalog has them
// (scripts/build.py); the host tests carry every language. The catalog stores the letters already
// shaped (scripts/arabic_script.py), so LV_USE_ARABIC_PERSIAN_CHARS stays off.
#define LV_USE_BIDI 1
#define LV_USE_FS_FATFS 0
#define LV_USE_BMP 0
#define LV_USE_SYSMON 0
#define LV_USE_PERF_MONITOR 0
#define LV_USE_MEM_MONITOR 0
#define LV_BUILD_EXAMPLES 0
#define LV_USE_DEMO_WIDGETS 0
#define LV_USE_DEMO_BENCHMARK 0
