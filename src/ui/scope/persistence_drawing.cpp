#include "openosc/ui/scope/painter.hpp"
#include "openosc/ui/scope/plugin_choice.hpp"
#include <algorithm>
#include <array>

namespace openosc::plot {
namespace {
// One set of four bits per pixel in each band. The guarded nibble additions
// compare eight intensities at once, with no carry between pixels.
std::array<uint32_t,3> intensityMasks(uint32_t packed) {
    constexpr uint32_t HighBits=0x88888888U;
    const uint32_t low=packed&~HighBits;
    const uint32_t visible=((low+0x77777777U)|packed)&HighBits; // At least 1.
    const uint32_t medium=((low+0x22222222U)|packed)&HighBits;  // At least 6.
    const uint32_t bright=(low+0x55555555U)&packed&HighBits;    // At least 11.
    return {((visible&~medium)>>3)*15, ((medium&~bright)>>3)*15, (bright>>3)*15};
}
struct RowSpan {
    unsigned first=0,last=0;
    void flush(Path &path,unsigned y) {
        if (first==last) return;
        path.vertex(first,y); path.vertex(last,y); path.gap();
        first=last;
    }
    void add(Path &path,unsigned y,unsigned start,unsigned stop) {
        if (start!=last) { flush(path,y); first=start; }
        last=stop;
    }
    void addMask(Path &path,unsigned y,uint32_t mask,unsigned base,unsigned bitsShift,unsigned left,unsigned right) {
        while (mask) {
            const unsigned firstBit=__builtin_ctz(mask);
            const uint32_t shifted=mask>>firstBit;
            const unsigned length=shifted==UINT32_MAX ? 32 : __builtin_ctz(~shifted);
            const unsigned start=std::max(left,base+(firstBit>>bitsShift));
            const unsigned stop=std::min(right,base+((firstBit+length)>>bitsShift));
            if (start<stop) add(path,y,start,stop);
            mask &= mask + (uint32_t{1}<<firstBit); // Remove the first contiguous run of ones.
        }
    }
};
// The part of the bitmap a redraw covers, in plot coordinates.
struct BandWindow {
    unsigned left, right, top, bottom, firstWord, endWord;
    bool infinite;
};
// One intensity band of a channel's trails (GitHub #419). Its Path is the only one on the stack
// while lv_draw_line may wait for DMA2D and run the render idle service (RenderIdle) on top of this
// frame: three paths at once took 2 KiB there. The bands cover disjoint pixels, so drawing them one
// after the other gives the same pixels.
__attribute__((noinline)) void drawBand(lv_layer_t *layer, const lv_area_t &area, const Persistence &bitmap,
                                        unsigned channel, int offset, unsigned band, uint32_t color,
                                        uint8_t opacity, Statistics &statistics, const BandWindow &w) {
    Path trail(layer, area, color, opacity, 1, statistics);
    const unsigned wordPixels = w.infinite ? Persistence::InfinitePixelsPerWord : Persistence::FinitePixelsPerWord;
    for (unsigned y = w.top; y < w.bottom; ++y) {
        const auto *row = bitmap.packedRow(channel, unsigned(int(y) - offset));
        if (!row) continue;
        RowSpan span;
        for (unsigned i = w.firstWord; i < w.endWord; ++i) {
            const uint32_t packed = row[i];
            if (!packed) continue;
            const unsigned base = i * wordPixels;
            if (w.infinite || packed == UINT32_MAX) {
                if (band == 2) span.addMask(trail, y, packed, base, w.infinite ? 0 : 2, w.left, w.right);
            } else {
                span.addMask(trail, y, intensityMasks(packed)[band], base, 2, w.left, w.right);
            }
        }
        span.flush(trail, y);
    }
}
} // namespace
void Painter::persistence() {
    const auto &o=model_.options();
    const auto &bitmap=model_.storage().persistence;
    if (!bitmap.hasPixels()) return;
    // A redraw can be limited to a band or small dirty area. Scan only its part of the bitmap.
    const auto &clip=layer_->_clip_area;
    const bool infinite=bitmap.bits(); // One bit a pixel; a graded channel keeps four (GitHub #85).
    const unsigned wordPixels=infinite ? Persistence::InfinitePixelsPerWord : Persistence::FinitePixelsPerWord;
    BandWindow window{unsigned(clip.x1-area_.x1), unsigned(clip.x2-area_.x1+1), unsigned(clip.y1-area_.y1),
                      unsigned(clip.y2-area_.y1+1), 0, 0, infinite};
    window.firstWord=window.left/wordPixels;
    window.endWord=(window.right+wordPixels-1)/wordPixels;
    static constexpr uint8_t BandOpacity[] = {40, 80, 128};
    for (unsigned c : model_.traceOrder()) {
        if (o.mode==Mode::XY && c!=0) continue;
        if (c<2 && (!o.channels[c].visible || bitmap.graded(c))) continue; // A density plane: Painter::density.
        if (c==2 && (o.math==Math::Off || PluginChoice::takesMath(o) || !infinite)) continue;
        const auto color=c<2 ? traceColor(c) : palette_.math;
        const unsigned opacity=c<2 ? o.channels[c].opacity : 255;
        if (!opacity) continue;
        const int offset = c < 2 ? model_.positionOffset(c) : 0;
        // A one-bit plane has only the brightest band.
        for (unsigned band = infinite ? 2 : 0; band < 3; ++band)
            drawBand(layer_, area_, bitmap, c, offset, band, color, uint8_t(opacity*BandOpacity[band]/255),
                     model_.statistics(), window);
    }
}
} // namespace openosc::plot
