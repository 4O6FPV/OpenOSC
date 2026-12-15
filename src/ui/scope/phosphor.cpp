#include "phosphor.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace openosc::plot {
namespace {
// The faintest visible vector joins samples. A square-root response preserves
// low counts while distinguishing the dwell at the crests of a sine wave.
constexpr uint8_t Intensity[] = {
    2, 4, 4, 5, 5, 6, 6, 6, 7, 7, 7, 7, 8, 8, 8, 8,
    9, 9, 9, 9, 9, 9, 10, 10, 10, 10, 10, 10, 11, 11, 11, 11,
    11, 11, 11, 12, 12, 12, 12, 12, 12, 12, 13, 13, 13, 13, 13, 13,
    13, 13, 13, 14, 14, 14, 14, 14, 14, 14, 14, 14, 15, 15, 15, 15, 15
};
// A short beam profile for dense vectors. Spread dwell time by one pixel
// before applying the intensity curve. Never draw beyond the measured span.
uint32_t spread(uint32_t *rows, int top, int bottom) {
    uint32_t peak = 0, previous = 0;
    for (int y = top; y <= bottom; ++y) {
        const auto current = rows[y];
        rows[y] = previous + 2 * current + (y < bottom ? rows[y + 1] : 0);
        peak = std::max(peak, rows[y]);
        previous = current;
    }
    return peak;
}
// Soft emphasises the centre of the distribution. Estimate the spread again
// without distant outliers, keeping their actual extent visible at low intensity.
void soft(const uint32_t *rows, int top, int bottom, uint8_t *levels) {
    int lo = top, hi = bottom;
    float centre = 0, variance = 0;
    for (unsigned pass = 0; pass < 2; ++pass) {
        float mass = 0, sum = 0, squares = 0;
        for (int y = lo; y <= hi; ++y) {
            const float weight = float(rows[y]), d = float(y - top);
            mass += weight;
            sum += weight * d;
            squares += weight * d * d;
        }
        if (!mass) break;
        const float scale = 1.f / mass;
        centre = sum * scale;
        variance = std::max(1.f, squares * scale - centre * centre);
        if (pass) break;
        const float radius = 3.f * std::sqrt(variance);
        lo = std::max(top, top + int(centre - radius + .5f));
        hi = std::min(bottom, top + int(centre + radius + .5f));
        if (lo == top && hi == bottom) break;
    }
    // 1 + round(14 * exp(-i / 8)). Empty portions of a pulse stay faint.
    static constexpr uint8_t bell[] = {15,13,12,11,9,8,8,7,6,6,5,5,4,4,3,3,3,3,2,2,2,2,2,2,2,2,2};
    const float scale = 6.25f / variance;
    for (int y = top; y <= bottom; ++y) {
        // Bridge isolated empty rows while leaving real gaps dim.
        if (!rows[y] && (y == top || y == bottom || !rows[y - 1] || !rows[y + 1])) {
            levels[y] = 1;
            continue;
        }
        const float d = float(y - top) - centre;
        const unsigned i = unsigned(d * d * scale);
        levels[y] = i < sizeof bell ? bell[i] : 1;
    }
}
} // namespace

unsigned Model::phosphorMask() const {
    const auto &p = storage_.persistence;
    if (!viewport_.aggregates() || options_.averaging > 1 || options_.reduction == Reduction::Mean) return 0;
    unsigned mask = 0;
    for (unsigned c = 0; c < 2; ++c) {
        const auto &channel = options_.channels[c];
        if (p.phosphor(c) && channel.visible && metadata_.channels[c].enabled &&
            (channel.fixedPhosphor() || p.hasPixels(c) || dirty_ || held_))
            mask |= 1U << c;
    }
    return mask;
}

Phosphor::Phosphor(Persistence &plane, scope::SpectrumStorage &scratch, const Options &options,
                   const Viewport &view, const Axis *axes, unsigned mask)
    : plane_(plane), work_(*new (&scratch.distributions) scope::SpectrumStorage::Distributions),
      options_(options), view_(view), active_(mask) {
    static_assert(MaximumHeight + 1 <= UINT8_MAX);
    for (unsigned c = 0; c < 2; ++c) {
        if (!plane_.phosphor(c)) continue;
        if (plane_.hasPixels(c)) lit_ |= 1U << c;
        plane_.clearPhosphor(c);
        for (int code = -128; code < 128; ++code)
            work_.row[c][uint8_t(code)] = uint8_t(1 + std::clamp<int>(axes[c].pixel(code * 256), -1, view.height));
    }
}

// Several adjacent broad columns distinguish a dense sweep from an isolated
// edge. Hysteresis is per channel and changes only on a projection.
bool Phosphor::dense(unsigned c, const ScreenSeries &screen) const {
    const unsigned count = screen.count[c];
    if (!count) return false;
    const auto *row = work_.row[c];
    const int swing = std::abs(int(row[uint8_t(screen.maximum[c])]) - row[uint8_t(screen.minimum[c])]);
    if (swing < 8) return false;
    const unsigned threshold = std::max(1, (screen.maximum[c] - screen.minimum[c]) * 2 / 5);
    unsigned run = 0, filled = 0;
    for (unsigned x = 0; x < count; ++x) {
        run = screen.spans[c][x] >= threshold ? run + 1 : 0;
        if (run >= 4) filled += run == 4 ? 4 : 1;
    }
    return filled * ((lit_ & (1U << c)) ? 20U : 10U) >= count;
}
bool Phosphor::finish(const scope::FrameView &frame, const ScreenSeries &screen,
                      const Trace *traces, Statistics &statistics) {
    for (unsigned c = 0; c < 2; ++c) {
        if (options_.channels[c].grade != Grade::PhosphorAuto || !traces[c].enabled) continue;
        if (traces[c].mean || !dense(c, screen)) {
            plane_.clearPhosphor(c);
            continue;
        }
        if (active(c)) continue;
        // A sparse Auto channel took the ordinary path (including the column
        // cache). On the first dense record alone, grade it now, so a transient
        // or a single shot does not have to wait for another acquisition.
        Viewport::Columns columns(view_, 0, frame.metadata().samples);
        uint32_t first = columns.boundary();
        for (unsigned x = 0; x < view_.width; ++x) {
            columns.next();
            const uint32_t last = columns.boundary();
            auto reader = frame.cursor(scope::Channel(c), first);
            scope::ColumnStats stats;
            if (!column(reader, c, x, last - first, stats)) return false;
            statistics.sourceReads += last - first;
            first = last;
        }
    }
    return true;
}

void Phosphor::beginPair() {
    std::memset(work_.counts, 0, sizeof work_.counts);
}
// Reduce every corrected sample once. The packed reducer also supplies all
// ordinary column statistics used by screen readouts, references and peaks.
[[gnu::noinline]] bool Phosphor::column(scope::FrameView::Cursor &reader, unsigned c, unsigned x,
                                       uint32_t n, scope::ColumnStats &stats) {
    if (!n) { previous_[c] = Missing; return true; }
    auto &histogram = work_.counts[c];
    if (reader.column(n, stats, histogram) != n) return false;
    shade(c, x, stats.low, stats.high, stats.last, stats.count);
    return true;
}

[[gnu::noinline]] void Phosphor::shade(unsigned c, unsigned x, int low, int high, int last, uint32_t n) {
    if (!n) { previous_[c] = Missing; return; }
    const auto &histogram = work_.counts[c];
    const auto *map = work_.row[c];
    const int a = int(map[uint8_t(low)]) - 1, b = int(map[uint8_t(high)]) - 1;
    int top = std::min(a, b), bottom = std::max(a, b);
    if (options_.style == Style::Vectors && previous_[c] != Missing) {
        top = std::min(top, previous_[c]);
        bottom = std::max(bottom, previous_[c]);
    }
    previous_[c] = int(map[uint8_t(last)]) - 1;
    top = std::max(top, 0);
    bottom = std::min(bottom, int(view_.height) - 1);
    if (top > bottom) return;

    const unsigned height = unsigned(bottom - top + 1);
    uint8_t levels[MaximumHeight];
    uint32_t rows[MaximumHeight];
    if (height == 1 && a == b && a == top) {
        levels[top] = Persistence::TopLevel;
        plane_.writePhosphor(c, x, unsigned(top), unsigned(top), levels);
        return;
    }
    std::memset(rows + top, 0, height * sizeof *rows);
    // Merge codes that share a row before normalising. At high vertical zoom
    // one code covers several rows, with no artificial stripes between codes.
    const bool points = options_.style == Style::Points;
    int edge = top;
    uint32_t peak = 0;
    for (int i = 0; i <= high - low; ++i) {
        const uint8_t byte = uint8_t(a <= b ? low + i : high - i);
        const int y = int(map[byte]) - 1;
        if (y < 0 || y > bottom) continue;
        const uint32_t count = histogram.hits[byte];
        if (!points && i && edge < y)
            std::fill(rows + edge, rows + y, count);
        edge = y + 1;
        rows[y] += count;
        peak = std::max(peak, rows[y]);
    }
    if (options_.channels[c].grade == Grade::PhosphorSoft) soft(rows, top, bottom, levels);
    else {
        if (options_.style == Style::Vectors && n >= height && height >= 4)
            peak = spread(rows, top, bottom);
        // One division per column. The product fits 32 bits even for a
        // one-column 512K record.
        const uint32_t scale = (64U << 24) / std::max<uint32_t>(peak, 1);
        for (int y = top; y <= bottom; ++y)
            levels[y] = Intensity[(rows[y] * scale + (1U << 23)) >> 24];
    }
    if (points)
        for (int y = top; y <= bottom; ++y) if (!rows[y]) levels[y] = 0;
    plane_.writePhosphor(c, x, unsigned(top), unsigned(bottom), levels);
}

void Persistence::writePhosphor(unsigned c, unsigned x, unsigned top, unsigned bottom, const uint8_t *levels) {
    if (!phosphor(c) || x >= width_ || top > bottom || bottom >= height_) return;
    const uint8_t bit = uint8_t(1U << c);
    const unsigned shift = (x % FinitePixelsPerWord) * 4;
    auto *plane = words_ + rowOffset(c, 0) + x / FinitePixelsPerWord;
    for (unsigned y = top; y <= bottom; ++y) {
        plane[y * FiniteStride] |= uint32_t(levels[y]) << shift;
        activeRows_[y] |= bit;
    }
    activeChannels_ |= bit;
    peak_[c] = TopLevel;
}

bool Model::projectPhosphor(const scope::FrameView &frame, bool fresh, uint32_t now, const ColumnCache *cache) {
    auto &plane = storage_.persistence;
    // Resolved points, explicit HD mean and frame averaging keep their normal
    // trace, including the two-channel reducer and any cached columns.
    if (!viewport_.aggregates() || options_.averaging > 1 || options_.reduction == Reduction::Mean) {
        for (unsigned c = 0; c < 2; ++c) plane.clearPhosphor(c);
        return projectTime(frame, fresh, now, cache);
    }
    const unsigned mask = phosphorMask();
    Phosphor light(plane, spectrum_, options_, viewport_, axes_, mask);
    if (!projectTime(frame, fresh, now, cache, mask ? &light : nullptr)) return false;
    return light.finish(frame, storage_.screen, storage_.traces, statistics_);
}
} // namespace openosc::plot
