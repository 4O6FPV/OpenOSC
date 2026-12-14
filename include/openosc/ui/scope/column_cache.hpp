#pragma once
#include "openosc/acquisition/frame.hpp"
#include "openosc/ui/scope/options.hpp"
#include "openosc/ui/scope/viewport.hpp"
#include <optional>

namespace openosc::plot {
// Both channels' statistics of one plot column, packed: a record's codes are signed 8-bit.
struct PairColumn {
    int8_t first[2], last[2], low[2], high[2];
    int32_t sum[2];
    uint32_t lowAt[2], highAt[2], count;
    void pack(const scope::ColumnStats (&stats)[2]);
    void unpack(scope::ColumnStats (&stats)[2]) const;
};
// The next frame's column reductions, done ahead while the display waits on DMA2D (RenderIdle,
// no LVGL): the plain two-channel Y-T case only (both channels shown, one record of pairs, no
// math, an aggregating window), on the plot's own grid (the square grid's too). It reduces by the
// same function projectTime() uses, so a column taken from here is the one it would compute, and
// the Screen readouts take theirs from it; the rest (other modes, FFT, XY, math, history) is
// projected as before. Keyed by the frame (sequence, timestamp, its trigger annotation) and the
// window, never by anything the draw tasks read.
class ColumnCache {
public:
    static constexpr uint32_t PointsPerStep = 2048; // Record points per idle call (at least one column): fits short DMA2D waits.
    // Reduce further columns of `frame` (until `points` were read): true when all are ready.
    bool prepare(const scope::FrameView &frame, const Options &options, unsigned width, unsigned height,
                 uint32_t points = PointsPerStep);
    // Leading columns ready for this frame and window (0 for any other).
    unsigned ready(const scope::FrameMetadata &frame, const Viewport &viewport) const {
        return same(frame, viewport) ? done_ : 0;
    }
    void columns(unsigned x, scope::ColumnStats (&out)[2]) const { columns_[x].unpack(out); }
    void clear() { viewport_.reset(); done_ = 0; }
    static bool applies(const scope::FrameView &frame, const Options &options, const Viewport &viewport);
    static bool reduce(const scope::FrameView &frame, uint32_t first, uint32_t last, scope::ColumnStats (&out)[2]);

private:
    bool same(const scope::FrameMetadata &m, const Viewport &v) const {
        return viewport_ && m.sequence == sequence_ && m.timestampUs == timestamp_ && m.triggerIndex == trigger_ && v == *viewport_;
    }
    uint32_t sequence_ = 0, trigger_ = 0, done_ = 0;
    uint64_t timestamp_ = 0;
    // An empty cache has no viewport. This also keeps its zero-initialized
    // column array in .bss instead of copying it from flash at startup.
    std::optional<Viewport> viewport_;
    PairColumn columns_[MaximumWidth];
};
} // namespace openosc::plot
