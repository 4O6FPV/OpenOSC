#include "openosc/ui/lvgl_display.hpp"
#include "openosc/display/display.hpp"
#ifdef OPENOSC_GD32H737
#include "openosc/gd32h737/frame_copy.hpp"
#endif
#include <cstring>

namespace openosc {
namespace {
constexpr unsigned FrameBytes = Display::Width * Display::Height * sizeof(uint16_t);

void copyFrame(uint16_t *to, const uint16_t *from) {
#ifdef OPENOSC_GD32H737
    // Two equal blocks fit the 17-bit MDMA byte count.
    static_assert(FrameBytes / 2 <= 0x1ffff);
    if (gd32::FrameCopy::transfer(to, from, FrameBytes / 2, 2, 0)) return;
#endif
    std::memcpy(to, from, FrameBytes);
}
}

uint16_t *LvglDisplay::borrowBackBuffer() {
    if (!borrowed_) {
        // After the last flip LVGL's next draw target is no longer scanned.
        settle();
        borrowed_ = reinterpret_cast<uint16_t *>(lv_display_get_buf_active(display_)->data);
        lv_display_set_buffers(display_, front_, nullptr, FrameBytes, LV_DISPLAY_RENDER_MODE_DIRECT);
    }
    return borrowed_;
}

#if defined(OPENOSC_GD32H737) && OPENOSC_PLUGINS
uint16_t *LvglDisplay::borrowForPlugin() {
    auto *frame = borrowBackBuffer();
    pluginBuffer_ = true;
    return frame;
}
#endif

const uint16_t *LvglDisplay::snapshot() {
    lv_refr_now(display_);
#if defined(OPENOSC_GD32H737) && OPENOSC_PLUGINS
    if (pluginBuffer_) {
        // The single draw buffer is also the complete screen. Pin it until the reader finishes.
        frozen_ = true;
        return front_;
    }
#endif
    auto *pixels = borrowBackBuffer();
    copyFrame(pixels, front_);
    return pixels;
}

void LvglDisplay::returnBackBuffer() {
    if (!borrowed_) return;
#if defined(OPENOSC_GD32H737) && OPENOSC_PLUGINS
    frozen_ = false;
    if (pluginBuffer_) return;
#endif
    // LVGL tracks dirty rectangles only during double buffering. Restore the
    // entire current screen before the first partial refresh after a loan.
    copyFrame(borrowed_, front_);
    lv_display_set_buffers(display_, borrowed_, front_, FrameBytes, LV_DISPLAY_RENDER_MODE_DIRECT);
    borrowed_ = nullptr;
}
}
