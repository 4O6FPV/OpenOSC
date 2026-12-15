#pragma once
#include "openosc/ui/scope/model.hpp"

namespace openosc::plot {
// Per-projection state, present only for a time view with Phosphor selected.
class Phosphor {
public:
    Phosphor(Persistence &plane, scope::SpectrumStorage &scratch, const Options &options,
             const Viewport &view, const Axis *axes, unsigned mask);
    bool active(unsigned c) const { return active_ & (1U << c); }
    void beginPair();
    [[gnu::always_inline]] void countPair(int16_t a, int16_t b) {
        ++work_.counts[0].hits[uint8_t(a)];
        ++work_.counts[1].hits[uint8_t(b)];
    }
    void shade(unsigned c, unsigned x, int low, int high, int last, uint32_t count);
    bool column(scope::FrameView::Cursor &reader, unsigned c, unsigned x, uint32_t n, scope::ColumnStats &stats);
    bool finish(const scope::FrameView &frame, const ScreenSeries &screen, const Trace *traces, Statistics &statistics);

private:
    void flush(unsigned c);
    struct Strip {
        unsigned word = 0, top = MaximumHeight, bottom = 0;
    } strip_[2];
    bool dense(unsigned c, const ScreenSeries &screen) const;
    Persistence &plane_;
    scope::SpectrumStorage::Distributions &work_;
    const Options &options_;
    const Viewport &view_;
    int previous_[2] = {Missing, Missing};
    unsigned active_, lit_ = 0, fractional_ = 0;
};
} // namespace openosc::plot
