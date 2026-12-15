#include "phosphor.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#if defined(__ARM_FEATURE_DSP)
#include <arm_acle.h>
#endif

namespace openosc::plot {
namespace {
// The faintest visible vector joins samples. A square-root response preserves
// low counts while distinguishing the dwell at the crests of a sine wave.
constexpr uint8_t Intensity[] = {
    2, 3, 4, 5, 5, 6, 6, 6, 7, 7, 7, 7, 8, 8, 8, 8,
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
// Two weighted positions and two squared positions per pair on Cortex-M7.
// With d <= 181 both coefficients fit signed halfwords. Even if every row
// has 1024 hits, the second moment is <= 1024 * sum(0..181 squared) < 2^31.
struct Moments {
    float mass = 0, sum = 0, squares = 0;
};
Moments moments(const uint32_t *rows, int lo, int hi, uint32_t peak) {
    if (hi <= 181 && peak <= 1024) {
        uint32_t mass = 0, sum = 0, squares = 0;
        int d = lo;
#if defined(__ARM_FEATURE_DSP)
        for (; d < hi; d += 2) {
            const uint32_t pair = rows[d] | (rows[d + 1] << 16);
            const uint32_t next = d + 1;
            mass += rows[d] + rows[d + 1];
            sum = __smlad(pair, d | (next << 16), sum);
            squares = __smlad(pair, d * d | ((next * next) << 16), squares);
        }
#endif
        for (; d <= hi; ++d) {
            mass += rows[d];
            sum += rows[d] * d;
            squares += rows[d] * d * d;
        }
        return {float(mass), float(sum), float(squares)};
    }
    Moments result;
    for (int d = lo; d <= hi; ++d) {
        const float weight = float(rows[d]);
        result.mass += weight;
        result.sum += weight * d;
        result.squares += weight * d * d;
    }
    return result;
}

// Soft emphasises the centre of the distribution. Estimate the spread again
// without distant outliers, keeping their actual extent visible at low intensity.
bool soft(const uint32_t *rows, int top, int bottom, uint32_t peak, uint32_t *strip, unsigned shift, int bridge) {
    int lo = top, hi = bottom;
    float centre = 0, variance = 0;
    for (unsigned pass = 0; pass < 2; ++pass) {
        const auto [mass, sum, squares] = moments(rows + top, lo - top, hi - top, peak);
        if (!mass) break;
        const float scale = 1.f / mass;
        centre = sum * scale;
        variance = std::max(1.f, squares * scale - centre * centre);
        if (pass) break;
        // A bell between two pulse levels makes the rare transition samples
        // brighter than either rail. Use actual dwell for a hollow centre.
        const int quarter = (bottom - top) / 4;
        if (quarter >= 2) {
            uint32_t middle = 0;
            for (int y = top + quarter; y <= bottom - quarter; ++y) middle += rows[y];
            if (float(middle) * 8 < mass) {
                // Ignore isolated outliers even with very long records.
                const auto limit = std::max<uint32_t>(1, uint32_t(mass) >> 8);
                uint32_t upper = 0, lower = 0;
                for (int i = 0; i < quarter; ++i) {
                    upper += rows[top + i];
                    lower += rows[bottom - i];
                }
                if (upper > limit && lower > limit) return false;
            }
        }
        const float radius = 3.f * std::sqrt(variance);
        lo = std::max(top, top + int(centre - radius + .5f));
        hi = std::min(bottom, top + int(centre + radius + .5f));
        if (lo == top && hi == bottom) break;
    }
    // 1 + round(14 * exp(-i / 8)). Empty portions of a pulse stay faint.
    static constexpr uint8_t bell[] = {15,13,12,11,9,8,8,7,6,6,5,5,4,4,3,3,3,3,2,2,2,2,2,2,2,2,2};
    const float scale = 6.25f / variance;
    int next = top;
    for (int y = top; y <= bottom; ++y) {
        if (!rows[y] && y >= next) {
            if (!bridge) continue;
            // Connect adjacent ADC codes even when magnified. Longer gaps
            // stay faint. Interpolated pixels never contribute to moments.
            next = y + 1;
            while (next <= bottom && !rows[next]) ++next;
            if (y == top || next > bottom || next - y > bridge) {
                for (; y < next; ++y) strip[y] |= 1U << shift;
                --y;
                continue;
            }
        }
        const float d = float(y - top) - centre;
        const unsigned i = unsigned(d * d * scale);
        strip[y] |= uint32_t(i < sizeof bell ? bell[i] : 1) << shift;
    }
    return true;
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
        std::memset(work_.strip[c], 0, view.height * sizeof(uint32_t));
        const auto &axis = axes[c];
        // At most one pixel per code. The Q32 factor then fits in 26 signed bits.
        if (options.style == Style::Vectors && options.channels[c].grade != Grade::PhosphorSoft &&
            std::abs(axis.factor) <= (1 << 24))
            fractional_ |= 1U << c;
        for (int code = -128; code < 128; ++code) {
            work_.row[c][uint8_t(code)] = uint8_t(1 + std::clamp<int>(axis.pixel(code * 256), -1, view.height));
            if (fractional_ & (1U << c)) {
                const int64_t y = int64_t(axis.origin) * (1LL << 32) - (code * 256 - axis.zeroQ8) * axis.factor;
                work_.rowQ4[c][uint8_t(code)] = uint16_t(std::clamp<int64_t>((y + (1 << 27)) >> 28, 0, view.height * 16));
            }
        }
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
        flush(c);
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
        flush(c);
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

    // Combine eight columns in DTCM before touching each packed AXI word once.
    constexpr unsigned group = Persistence::FinitePixelsPerWord;
    auto &span = strip_[c];
    if (span.word != x / group) {
        flush(c);
        span.word = x / group;
    }
    span.top = std::min(span.top, unsigned(top));
    span.bottom = std::max(span.bottom, unsigned(bottom));
    const unsigned shift = (x % group) * 4;
    auto *strip = work_.strip[c];
    const unsigned height = unsigned(bottom - top + 1);
    if (height == 1 && a == b && a == top) {
        strip[top] |= Persistence::TopLevel << shift;
        return;
    }
    const bool beam = options_.style == Style::Vectors && n >= height && height >= 4;
    const bool centre = options_.channels[c].grade == Grade::PhosphorSoft;
    const bool points = options_.style == Style::Points;
    auto *rows = work_.rows;
    std::memset(rows + top, 0, (height + 1) * sizeof *rows);
    uint32_t peak = 0;
    if (beam && !centre && (fractional_ & (1U << c)) && a >= 0 && b >= 0 && a < view_.height && b < view_.height) {
        // Split the dwell between adjacent rows, stopping at the measured
        // extrema. The final zero share can land on the scratch guard row.
        const auto *position = work_.rowQ4[c];
        const int lo = std::min(a, b) * 16, hi = std::max(a, b) * 16;
        for (int code = low; code <= high; ++code) {
            const uint32_t count = histogram.hits[uint8_t(code)];
            const int pos = std::clamp<int>(position[uint8_t(code)], lo, hi);
            const uint32_t share = count * (pos & 15);
            rows[pos >> 4] += 16 * count - share;
            rows[(pos >> 4) + 1] += share;
        }
    } else {
        // Merge codes at the same row. Track the longest gap between
        // consecutive codes at high vertical zoom.
        int edge = top, gap = 0;
        for (int i = 0; i <= high - low; ++i) {
            const uint8_t byte = uint8_t(a <= b ? low + i : high - i);
            const int y = int(map[byte]) - 1;
            if (y < 0 || y > bottom) continue;
            const uint32_t count = histogram.hits[byte];
            if (i) gap = std::max(gap, y - edge);
            edge = y + 1;
            rows[y] += count;
            peak = std::max(peak, rows[y]);
        }
        if (centre && soft(rows, top, bottom, peak, strip, shift, points ? 0 : std::max(1, gap))) return;
        // Expand adjacent populated codes only after Soft has inspected the
        // real counts. Do not extend a rail into a gap or past an endpoint.
        if (!points && gap) {
            int previous = top;
            for (int y = top + 1; y <= bottom; ++y) {
                if (!rows[y]) continue;
                if (y > previous + 1 && y - previous - 1 <= gap && rows[previous])
                    std::fill(rows + previous + 1, rows + y, std::min(rows[previous], rows[y]));
                previous = y;
            }
        }
    }
    if (beam) peak = spread(rows, top, bottom);
    // A 512K record times 16 substeps and the beam still fits in 32 bits.
    const uint32_t scale = (64U << 24) / std::max<uint32_t>(peak, 1);
    for (int y = top; y <= bottom; ++y) {
        if (points && !rows[y]) continue;
        const uint32_t level = centre && !rows[y] ? 1 : Intensity[(rows[y] * scale + (1U << 23)) >> 24];
        strip[y] |= level << shift;
    }
}

void Phosphor::flush(unsigned c) {
    auto &span = strip_[c];
    if (span.top > span.bottom) return;
    plane_.writePhosphor(c, span.word, span.top, span.bottom, work_.strip[c]);
    span.top = MaximumHeight;
    span.bottom = 0;
}

void Persistence::writePhosphor(unsigned c, unsigned word, unsigned top, unsigned bottom, uint32_t *strip) {
    if (top > bottom || bottom >= MaximumHeight) return;
    if (!phosphor(c) || word >= FiniteStride || bottom >= height_) {
        std::fill(strip + top, strip + bottom + 1, 0U);
        return;
    }
    const uint8_t bit = uint8_t(1U << c);
    auto *plane = words_ + rowOffset(c, 0) + word;
    for (unsigned y = top; y <= bottom; ++y) {
        plane[y * FiniteStride] = strip[y];
        strip[y] = 0;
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
