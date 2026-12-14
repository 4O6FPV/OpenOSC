#include "openosc/ui/scope/column_cache.hpp"

namespace openosc::plot {
void PairColumn::pack(const scope::ColumnStats (&stats)[2]) {
    for (unsigned c = 0; c < 2; ++c) {
        const auto &s = stats[c];
        first[c] = int8_t(s.first); last[c] = int8_t(s.last); low[c] = int8_t(s.low); high[c] = int8_t(s.high);
        sum[c] = s.sum; lowAt[c] = s.lowAt; highAt[c] = s.highAt;
    }
    count = stats[0].count; // The two channels of a pair record have the same points.
}
void PairColumn::unpack(scope::ColumnStats (&stats)[2]) const {
    for (unsigned c = 0; c < 2; ++c)
        stats[c] = {first[c], last[c], low[c], high[c], sum[c], lowAt[c], highAt[c], count};
}
bool ColumnCache::applies(const scope::FrameView &frame, const Options &options, const Viewport &viewport) {
    const auto *c = frame.metadata().channels;
    return (options.mode == Mode::Time || options.mode == Mode::SpectrumOverlay) && options.math == Math::Off &&
           viewport.aggregates() && frame.pairs() && c[0].enabled && c[1].enabled &&
           options.channels[0].visible && options.channels[1].visible;
}
bool ColumnCache::reduce(const scope::FrameView &frame, uint32_t first, uint32_t last, scope::ColumnStats (&out)[2]) {
    auto reader = frame.pairCursor(first);
    return reader.column(last - first, out) == last - first;
}
bool ColumnCache::prepare(const scope::FrameView &frame, const Options &options, unsigned width, unsigned height,
                          uint32_t points) {
    Viewport viewport;
    if (!frame.valid() || !viewport.calculate(frame.metadata(), options, width, height) ||
        !applies(frame, options, viewport)) { clear(); return true; }
    const auto &m = frame.metadata();
    if (!same(m, viewport)) {
        sequence_ = m.sequence; timestamp_ = m.timestampUs; trigger_ = m.triggerIndex;
        viewport_ = viewport; done_ = 0;
    }
    if (done_ == viewport.width || !points) return done_ == viewport.width;
    uint32_t read = 0;
    Viewport::Columns columns(viewport, done_, m.samples);
    uint32_t first = columns.boundary();
    while (done_ < viewport.width && read < points) {
        columns.next();
        const uint32_t last = columns.boundary();
        scope::ColumnStats stats[2];
        if (!reduce(frame, first, last, stats)) { clear(); return true; }
        columns_[done_].pack(stats);
        read += last - first;
        ++done_;
        first = last;
    }
    return done_ == viewport.width;
}
} // namespace openosc::plot
