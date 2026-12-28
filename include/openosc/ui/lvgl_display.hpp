#pragma once
#include "lvgl.h"
#include "openosc/ui/frame_flip.hpp"
#include <cstdint>

namespace openosc {
class Filesystem;
// LVGL on the panel: two framebuffers in direct mode, DMA2D transfers asynchronous (lv_conf.h).
// A finished frame is handed to the LTDC and render() returns at once; while that flip waits
// for the vertical blanking, render() does nothing, so the main loop goes on (acquisition, input,
// the next projection) instead of spinning. settle() waits for it where a caller needs the frame
// on screen (lv_refr_now: screenshots).
class LvglDisplay {
public:
    bool showBootSplash(bool inherited);
    void showCustomBootSplash(Filesystem &filesystem);
    bool initialize();
    void render();
    void enabled(bool enabled);
    void settle();
    // The foreground can lend the back buffer to the image viewer or a screen
    // reader. LVGL draws directly into the visible frame until it is returned.
    uint16_t *borrowBackBuffer();
    const uint16_t *snapshot();
    const uint16_t *borrowedBuffer() const { return frozen_ ? front_ : borrowed_; }
    void returnBackBuffer();
#if defined(OPENOSC_GD32H737) && OPENOSC_PLUGINS
    uint16_t *borrowForPlugin();
    bool pluginBuffer() const { return pluginBuffer_; }
    void releasePlugin() { pluginBuffer_ = false; }
#endif
    uint32_t flushes() const { return flushes_; }
    // Frames LVGL finished drawing and handed to the panel; the newest one's flip may still wait
    // for the vertical blanking (flushes() counts the flips done).
    uint32_t presented() const { return presented_; }
    // An invalidation LVGL has not drawn yet: its refresh timer runs from the first invalidation
    // until the refresh that draws it starts.
    static bool refreshOwed(lv_display_t *display) {
        auto *timer = display ? lv_display_get_refr_timer(display) : nullptr;
        return timer && !lv_timer_get_paused(timer);
    }
    bool refreshOwed() const { return refreshOwed(display_); }
    // The next render() draws what is invalidated as soon as the back buffer is free: LVGL's refresh
    // period (LV_DEF_REFR_PERIOD since the last refresh started) counts as elapsed.
    static void refreshSoon(lv_display_t *display) {
        if (auto *timer = display ? lv_display_get_refr_timer(display) : nullptr) lv_timer_ready(timer);
    }
    void refreshSoon() { refreshSoon(display_); }
private:
    static void flush(lv_display_t*, const lv_area_t*, uint8_t* pixels);
    static void wait(lv_display_t*);
    bool complete(uint32_t now);
    void adopt(const void *shown);
    void resume();
    lv_display_t* display_ = nullptr;
    uint16_t *front_ = nullptr, *borrowed_ = nullptr;
    uint32_t flushes_ = 0, presented_ = 0;
    uint32_t bootShownAt_ = 0;
    bool bootShowing_ = false;
    bool frozen_ = false; // A screenshot is reading the visible frame while the back buffer belongs to a plugin.
#if defined(OPENOSC_GD32H737) && OPENOSC_PLUGINS
    bool pluginBuffer_ = false;
#endif
    bool waking_ = false; // Switched on, the LTDC restart has not succeeded yet.
    FrameFlip flip_; // On the LTDC (lvgl_display.cpp).
};
}
