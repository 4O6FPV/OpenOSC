#include "openosc/ui/lvgl_display.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/display/boot_splash.hpp"
#include "openosc/display/display.hpp"
#include "openosc/platform/power.hpp"
#include "openosc/platform/cooperative_service.hpp"
#include "openosc/platform/interrupts.hpp"
#include "openosc/ui/render_idle.hpp"
#include <cstring>
#ifdef OPENOSC_GD32H737
#include "openosc/gd32h737/frame_copy.hpp"
#include "src/draw/lv_draw_buf_private.h"
#endif

extern "C" void lv_draw_dma2d_interrupt_handler(void); // vendor/lvgl dma2d (LV_DRAW_DMA2D_ASYNC_NO_OS).

namespace openosc {
namespace {
// Byte storage can also host the GD32 plugin workspace while the panel scans the other frame.
alignas(64) uint8_t framebuffers[2][Display::Width * Display::Height * sizeof(uint16_t)] __attribute__((section(".framebuffer")));
uint16_t *frame(unsigned index) { return reinterpret_cast<uint16_t *>(framebuffers[index]); }
#ifdef OPENOSC_GD32H737
lv_draw_buf_copy_cb_t defaultCopy;
void syncFrame(lv_draw_buf_t *dest, const lv_area_t *area, const lv_draw_buf_t *src, const lv_area_t *sourceArea) {
    const auto isFrame = [](const void *data) { return data == framebuffers[0] || data == framebuffers[1]; };
    // LVGL direct mode mirrors last frame's dirty rectangles before drawing.
    // Keep the default handler for other buffers, formats and small copies.
    constexpr uint32_t stride = Display::Width * sizeof(uint16_t);
    if (area && area == sourceArea && isFrame(dest->data) && isFrame(src->data) && src->data != dest->data &&
        area->x1 >= 0 && area->y1 >= 0 && area->x2 >= area->x1 && area->y2 >= area->y1 &&
        area->x2 < int(Display::Width) && area->y2 < int(Display::Height) &&
        dest->header.stride == stride && src->header.stride == stride) {
        const uint32_t offset = area->y1 * stride + area->x1 * sizeof(uint16_t);
        const uint32_t bytes = lv_area_get_width(area) * sizeof(uint16_t);
        const uint32_t rows = lv_area_get_height(area);
        if (bytes >= 64 && bytes * rows >= 1024 &&
            gd32::FrameCopy::transfer(dest->data + offset, src->data + offset, bytes, rows, stride - bytes)) return;
    }
    defaultCopy(dest, area, src, sourceArea);
}
#endif
// The DMA2D, or the GD32H737's IPA at its address: its clock comes from here before lv_init, which
// leaves it alone on the GD32 (LV_DRAW_DMA2D_EXTERNAL_CLOCK). The reset also restores the IPA scaler.
void resetRenderer() {
    __HAL_RCC_DMA2D_CLK_ENABLE();
    __HAL_RCC_DMA2D_FORCE_RESET(); __HAL_RCC_DMA2D_RELEASE_RESET();
    HAL_NVIC_ClearPendingIRQ(DMA2D_IRQn);
}
void shareBus() {
    // LVGL and peripheral resets clear the pacing register. Leave gaps for
    // acquisition and scanout and limit peak current during full redraws.
#ifdef OPENOSC_GD32H737
    // IPA_ITCTL has the same layout. 64 AHB clocks improved capture rate
    // on ZT706S; 32 and 16 clocks showed no further gain in the same test.
    constexpr uint32_t gapClocks = 64;
#else
    // At 8 clocks the STM32's rail fell below USB33RDY in 6 of 100 menu cycles.
    constexpr uint32_t gapClocks = 200;
#endif
    DMA2D->AMTCR = (gapClocks << DMA2D_AMTCR_DT_Pos) | DMA2D_AMTCR_EN;
}
// FrameFlip's view of the LTDC.
class Ltdc final : public FrameFlip::Port {
public:
    void show(const void *frame, bool immediate) override {
        LTDC_Layer1->CFBAR = uint32_t(reinterpret_cast<uintptr_t>(frame));
        LTDC->SRCR = immediate ? LTDC_SRCR_IMR : LTDC_SRCR_VBR;
    }
    bool reloading() const override { return LTDC->SRCR & (LTDC_SRCR_VBR | LTDC_SRCR_IMR); }
    bool scanning() const override { return LTDC->GCR & LTDC_GCR_LTDCEN; }
    bool restart(const void *frame) override { return Display::restart(frame); }
};
Ltdc ltdc;

bool presentBootFrame(const uint16_t *frame) {
    __DSB();
    ltdc.show(frame, false);
    const auto since = Board::milliseconds();
    while (ltdc.reloading()) {
        if (Board::milliseconds() - since >= FrameFlip::TimeoutMs) return ltdc.restart(frame);
        Board::service();
    }
    return true;
}
} // namespace
// A transfer that ABORT did not stop (LVGL's DMA2D unit, LV_DRAW_DMA2D_RESET_HOOK): the reset
// stops the writer before its buffer and task are released; the bus sharing comes back.
extern "C" void openosc_dma2d_reset(void) {
    resetRenderer();
    shareBus();
}
bool LvglDisplay::showBootSplash(bool inherited) {
    if (!inherited) {
        if (!Display{}.initialize(true)) return false;
    } else {
        // The second stage still owns buffer 0. Draw the complete screen in buffer 1 first.
        boot_splash::draw(frame(1));
        if (!presentBootFrame(frame(1))) return false;
    }
    bootShownAt_ = Board::milliseconds();
    bootShowing_ = true;
    return true;
}
void LvglDisplay::showCustomBootSplash(Filesystem &filesystem) {
    if (!bootShowing_) return;
    const bool secondIsFront = Display::scanningBootBuffer(uint32_t(reinterpret_cast<uintptr_t>(framebuffers[1])));
    if (!secondIsFront && !Display::scanningBootBuffer()) return;
    auto *back = frame(secondIsFront ? 0 : 1);
    // Only a complete, verified image reaches the panel. Keep the original display deadline.
    if (boot_splash::loadCustom(filesystem, back)) presentBootFrame(back);
}
bool LvglDisplay::initialize() {
    resetRenderer();
    Display panel;
    const bool secondIsFront = Display::scanningBootBuffer(uint32_t(reinterpret_cast<uintptr_t>(framebuffers[1])));
    if (!secondIsFront && !Display::scanningBootBuffer() && !panel.initialize(true)) return false;
    auto *front = frame(secondIsFront ? 1 : 0);
    auto *back = frame(secondIsFront ? 0 : 1);
    std::memset(back, 0, sizeof framebuffers[0]);
    flip_.attach(ltdc, front);
    lv_init();
#ifdef OPENOSC_GD32H737
    auto &copy = lv_draw_buf_get_handlers()->buf_copy_cb;
    if (copy != syncFrame) { defaultCopy = copy; copy = syncFrame; }
#endif
    // Completion is the START bit, read in the main context; the IRQ clears flags, notes errors
    // and requests a dispatch. Below acquisition (5) and USB (4).
    Interrupts::attach(DMA2D_IRQn, lv_draw_dma2d_interrupt_handler, 8);
    shareBus(); // After lv_init: LVGL zeroes AMTCR.
    lv_tick_set_cb(Board::milliseconds);
    display_ = lv_display_create(Display::Width, Display::Height);
    if (!display_) return false;
    lv_display_set_user_data(display_, this);
    lv_display_set_color_format(display_, LV_COLOR_FORMAT_RGB565);
    // Keep the splash on the panel until LVGL presents its first complete screen.
    lv_display_set_buffers(display_, back, front, sizeof framebuffers[0], LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display_, flush);
    lv_display_set_flush_wait_cb(display_, wait);
    front_ = front;
    return true;
}
// The flip is done: the frame is on screen and LVGL may draw into the other buffer.
bool LvglDisplay::complete(uint32_t now) {
    if (!flip_.pending()) return true;
    const void *shown = flip_.done(now);
    if (!shown) return false;
    adopt(shown);
    return true;
}
// The flip is done: `shown` is the front; LVGL gets the other buffer.
void LvglDisplay::adopt(const void *shown) {
    front_ = static_cast<uint16_t *>(const_cast<void *>(shown));
    ++flushes_;
    lv_display_flush_ready(display_);
}
void LvglDisplay::render() {
    // Keep the startup image visible while the application starts its normal services.
    if (bootShowing_) {
        if (Board::milliseconds() - bootShownAt_ < 950) return;
        bootShowing_ = false;
    }
    if (waking_) resume();
    if (!frozen_ && complete(Board::milliseconds())) lv_timer_handler(); // Not while the panel still shows the back buffer.
}
// The LTDC restarted on the latest presented frame, then the backlight; a failed restart leaves
// it off and dark (render() retries).
void LvglDisplay::resume() {
    const void *shown = nullptr;
    waking_ = !flip_.started(shown);
    if (waking_) { LTDC->GCR &= ~LTDC_GCR_LTDCEN; flip_.stopped(Board::milliseconds()); return; }
    if (shown) adopt(shown);
    PowerControl::backlight(true);
}
void LvglDisplay::settle() {
    while (!complete(Board::milliseconds())) {
        Board::service();
        CooperativeService::poll(Board::milliseconds());
        RenderIdle::run(Board::milliseconds());
    }
}
void LvglDisplay::enabled(bool enabled) {
    if (enabled && display_) {
        if (flip_.stopped()) resume();
        else PowerControl::backlight(true);
    } else {
        waking_ = false;
        PowerControl::backlight(false); LTDC->GCR &= ~LTDC_GCR_LTDCEN; flip_.stopped(Board::milliseconds());
    }
}

void LvglDisplay::flush(lv_display_t* display, const lv_area_t*, uint8_t* pixels) {
    auto& self = *static_cast<LvglDisplay*>(lv_display_get_user_data(display));
    if (!lv_display_flush_is_last(display)) { lv_display_flush_ready(display); return; } // Direct mode: drawn in place.
    __DSB();
    ++self.presented_;
    if (self.borrowed_) {
        // The panel is already scanning the only draw buffer. Leave the
        // borrowed pixels untouched, even through a display sleep/wake cycle.
        ++self.flushes_;
        lv_display_flush_ready(display);
        return;
    }
    self.flip_.present(pixels, Board::milliseconds()); // flush_ready when the flip is done (complete).
}
// LVGL must have the flip done before it draws into the other buffer (lv_refr_now).
void LvglDisplay::wait(lv_display_t* display) {
    static_cast<LvglDisplay*>(lv_display_get_user_data(display))->settle();
}
}
