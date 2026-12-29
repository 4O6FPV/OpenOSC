#include "openosc/gd32h737/hot_code.h"
#include "openosc/ui/scope/source.hpp"
#include "openosc/ui/scope/column_cache.hpp"
#include "openosc/ui/scope/math_scale.hpp"
#if !defined(OPENOSC_LITE)
#include "phosphor.hpp"
#endif
#include <algorithm>
#include <optional>
#include <cmath>

namespace openosc::plot {
namespace {
struct Bucket {
    int32_t first = 0, last = 0, low = 0, high = 0;
    int64_t sum = 0;
    uint32_t lowAt = 0, highAt = 0, count = 0;
    __attribute__((always_inline)) void push(int32_t value) {
        if (!count)
            first = low = high = value;
        if (value < low) {
            low = value;
            lowAt = count;
        }
        if (value > high) {
            high = value;
            highAt = count;
        }
        sum += value;
        last = value;
        ++count;
    }
#if !defined(OPENOSC_LITE)
    // The next `n` values in order, one at least. An extreme seldom moves: a branch for each, no conditional moves.
    [[gnu::noinline, gnu::optimize("O2")]] void push(const int32_t *values, unsigned n) {
        int32_t bottom = count ? low : *values, top = count ? high : *values;
        int64_t total = sum;
        if (!count) first = *values;
        for (unsigned i = 0; i < n; ++i) {
            const int32_t value = values[i];
            if (__builtin_expect(value < bottom, 0)) { bottom = value; lowAt = count + i; }
            if (__builtin_expect(value > top, 0)) { top = value; highAt = count + i; }
            total += value;
        }
        low = bottom; high = top; sum = total; last = values[n - 1]; count += n;
    }
#endif
    // An empty bucket given a whole column at once: the same fields push() would leave.
    void take(const scope::ColumnStats &c) {
        if (!c.count) return;
        first = c.first * 256; last = c.last * 256; low = c.low * 256; high = c.high * 256;
        sum = int64_t(c.sum) * 256; lowAt = c.lowAt; highAt = c.highAt; count = c.count;
    }
};
// MATH of a pairs() record over n points: both inputs read once per point. The inputs' extremes and
// sums are kept in codes and MATH's in Q8, all in locals, then written once as the buckets push()
// would leave them; a hidden input's bucket stays empty. The last MATH value is that of the last pair.
#if defined(OPENOSC_LITE)
template <class Combine>
__attribute__((noinline)) bool pairedMath(scope::FrameView::PairCursor &reader, uint32_t n, const Combine combine,
                                          bool showFirst, bool showSecond, Bucket (&bucket)[3]) {
#else
template <bool Count = false, class Combine>
__attribute__((noinline)) bool pairedMath(scope::FrameView::PairCursor &reader, uint32_t n, const Combine combine,
                                          bool showFirst, bool showSecond, Bucket (&bucket)[3], Phosphor *light = nullptr) {
#endif
    int16_t firstA, firstB;
    if (!reader.next(firstA, firstB)) return false;
#if !defined(OPENOSC_LITE)
    if constexpr (Count) light->countPair(firstA, firstB);
#endif
    const int32_t firstM = combine(firstA * 256, firstB * 256);
    int32_t lowA = firstA, highA = firstA, lowB = firstB, highB = firstB, lowM = firstM, highM = firstM;
    int32_t sumA = firstA, sumB = firstB, lastA = firstA, lastB = firstB; // 2^19 points of 128 fit.
    int64_t sumM = firstM;
    uint32_t lowAtA = 0, highAtA = 0, lowAtB = 0, highAtB = 0, lowAtM = 0, highAtM = 0, at = 0;
    if (n > 1 && reader.run(n - 1, [&](int16_t a, int16_t b) __attribute__((always_inline)) {
            ++at;
#if !defined(OPENOSC_LITE)
            if constexpr (Count) light->countPair(a, b);
#endif
            const int32_t m = combine(a * 256, b * 256);
            if (a < lowA) { lowA = a; lowAtA = at; }
            if (a > highA) { highA = a; highAtA = at; }
            if (b < lowB) { lowB = b; lowAtB = at; }
            if (b > highB) { highB = b; highAtB = at; }
            if (m < lowM) { lowM = m; lowAtM = at; }
            if (m > highM) { highM = m; highAtM = at; }
            sumA += a; sumB += b; sumM += m;
            lastA = a; lastB = b;
        }) != n - 1) return false;
    if (showFirst) bucket[0] = {firstA * 256, lastA * 256, lowA * 256, highA * 256, int64_t(sumA) * 256, lowAtA, highAtA, n};
    if (showSecond) bucket[1] = {firstB * 256, lastB * 256, lowB * 256, highB * 256, int64_t(sumB) * 256, lowAtB, highAtB, n};
    bucket[MathView::TraceIndex] = {firstM, combine(lastA * 256, lastB * 256), lowM, highM, sumM, lowAtM, highAtM, n};
    return true;
}
// Reduction::Adaptive: each column's average, in pixels, between the column pass and adapt(), within
// one projectTime(). GD32 puts this scratch beside the plugin session to keep DTCM for the stack.
#ifdef OPENOSC_GD32H737
__attribute__((section(".gd32_column_means")))
#endif
int16_t means[3][MaximumWidth];
#if !defined(OPENOSC_LITE)
// Channel > Filter: a column of filtered values. `whole`: also the unfiltered channel's and, with `math`, MATH of the
// inputs, all from one reading of a pairs() record; else the column was read as recorded, and the filtered
// channels' buckets are made again. Out of the GD32H737's fast RAM, as Source's own calls.
[[gnu::noinline, gnu::optimize("O2")]] void filterColumn(Source &source, uint32_t first, uint32_t last, Bucket (&bucket)[3], bool whole, bool math) {
    for (unsigned c = 0; c < 2; ++c)
        if (!whole && source.filtered(c)) {
            source.input(c, bucket[c].low, bucket[c].high); // Codes: an interleaved record's points lie between them.
            bucket[c] = {};
        }
    Source::Values values;
    for (unsigned n; first < last; first += n) {
        n = std::min<uint32_t>(Source::Block, last - first);
        source.read(first, n, values);
        if (math) {
            int32_t combined[Source::Block];
            const auto combine = source.combination();
            if (combine.narrowRatio()) for (unsigned i = 0; i < n; ++i) combined[i] = combine.narrow(values[0][i], values[1][i]);
            else for (unsigned i = 0; i < n; ++i) combined[i] = combine(values[0][i], values[1][i]);
            bucket[MathView::TraceIndex].push(combined, n);
        }
        source.filter(first, n, values);
        for (unsigned c = 0; c < 2; ++c)
            if (whole ? source.enabled(c) : source.filtered(c)) bucket[c].push(values[c], n);
    }
}
#endif
} // namespace
double Model::mathScaleAtGain(unsigned percent) const {
    return Source::niceStep(mathAtUnity_ * 100 / percent);
}

// Keep setup out of the RAM-resident column loop. Interpolation can read
// neighbouring samples, but the integral and mains fit use the visible span.
[[gnu::noinline]] void Model::prepareMath(Source &source, const scope::FrameMetadata &metadata) {
    constexpr unsigned math = MathView::TraceIndex;
#if !defined(OPENOSC_LITE)
    if (filters_.any()) { // Channel > Filter: the notch's fit over the same span as MATH's.
        const auto clip = [&](int64_t point) { return uint32_t(std::clamp<int64_t>(point, 0, metadata.samples)); };
        source.prepareFilters(clip(Viewport::floorSample(viewport_.startQ16)),
                              clip(Viewport::floorSample(viewport_.startQ16 + int64_t(viewport_.spanQ16)) + 1));
    }
    for (unsigned c = 0; c < 2; ++c) { filtered_[c] = source.filtered(c); filterIssues_[c] = source.filterIssue(c); }
    if (source.enabled(math) && source.advanced()) {
        const auto clip = [&](int64_t point) { return uint32_t(std::clamp<int64_t>(point, 0, metadata.samples)); };
        const uint32_t first = clip(Viewport::floorSample(viewport_.startQ16));
        const uint32_t last = clip(Viewport::floorSample(viewport_.startQ16 + int64_t(viewport_.spanQ16)) + 1);
        const double column = double(viewport_.spanQ16) / 65536 / std::max<int>(1, viewport_.width - 1);
        source.prepareMath(first, last, std::min<double>(column, metadata.samples), std::max<int64_t>(0, viewport_.startQ16) / 65536.);
    }
#endif
    mathIssue_ = source.mathIssue();
    mathUnit_ = source.mathUnit();
    mathPerDivision_ = 0; mathScaleStep_ = 0;
    if (source.enabled(math)) {
        const int divisions = PlotFrame::verticalDivisions(options_.usesSquareGrid());
        const auto &view = options_.mathView;
        const auto &input = metadata.channels[source.mathReference()];
        const double base = source.mathDivisionQ8(divisions);
        double divisionQ8 = base * 100 / view.gainPercent;
        if (!mathInVolts(options_.math)) { // A unit of its own: 1-2-5 steps of it, the gain stepping them.
            mathAtUnity_ = base * source.mathUnitPerQ8();
            mathPerDivision_ = mathScaleAtGain(view.gainPercent);
            divisionQ8 = mathPerDivision_ / source.mathUnitPerQ8();
        } else if (input.calibrated) {
            const double voltsPerQ8 = input.voltsPerCode / 256;
            mathScaleStep_ = view.scaleStep ? view.scaleStep : MathScale::atLeast(divisionQ8 * voltsPerQ8);
            const double inputVolts = MathScale::volts(mathScaleStep_);
            mathPerDivision_ = inputVolts * input.probeNumerator / input.probeDenominator;
            divisionQ8 = inputVolts / voltsPerQ8;
        } else {
            mathPerDivision_ = divisionQ8 / 256;
        }
        axes_[math].configureMath(divisionQ8, view.positionPermille, viewport_.height, divisions);
    }
}

OPENOSC_GD32_HOT_CODE("main") bool
#if defined(OPENOSC_LITE)
Model::projectTime(const scope::FrameView &frame, bool fresh, uint32_t now, const ColumnCache *cache) {
    Source source(frame, options_, statistics_);
#else
Model::projectTime(const scope::FrameView &frame, bool fresh, uint32_t now, const ColumnCache *cache, Phosphor *light) {
    Source source(frame, options_, statistics_, &filters_);
#endif
    constexpr unsigned math = MathView::TraceIndex;
    constexpr int DcLimit = 4096, AcLimit = 16384;
    prepareMath(source, frame.metadata());
    const bool removeDc = source.enabled(math) && options_.mathView.removeDc;
    int64_t mathSum = 0;
    uint32_t mathPoints = 0;
    // Columns reduced ahead (ColumnCache, while the display waited) for this frame and window.
    const unsigned ready = cache ? cache->ready(frame.metadata(), viewport_) : 0;
    const bool aggregate = viewport_.aggregates();
    const bool points = !aggregate && options_.style == Style::Points;
    for (unsigned c = 0; c < 3; ++c) {
        auto &trace = storage_.traces[c];
        trace.enabled = source.enabled(c);
        trace.sparsePoints = points;
        trace.clippedTop = trace.clippedBottom = false;
        trace.adcClipped = false;
        trace.zero = axes_[c].origin;
    }
    const bool advanced = source.enabled(math) && source.advanced(); // Its own reader (Source::mathAt), sample by sample.
    const bool pairsMath = source.enabled(math) && frame.pairs() && !advanced;
    const bool showFirst = source.enabled(0), showSecond = source.enabled(1);
    // A Roll record keeps its envelope: Adaptive decides from the whole screen's noise, so a change of
    // that decision would redraw all of the history in the other form.
    const bool adaptive = aggregate && options_.averaging <= 1 && options_.reduction == Reduction::Adaptive &&
                          !frame.metadata().hasRollPhase();
    int32_t excursion[2] = {};
    auto &screen = storage_.screen;
    screen.count[0] = screen.count[1] = 0;
    screen.valid[0] = screen.valid[1] = false;
    screen.first = UINT32_MAX; screen.last = 0;
    screen.minimum[0] = screen.minimum[1] = 127; screen.maximum[0] = screen.maximum[1] = -128;
    screen.sequence = frame.metadata().sequence; ++screen.projection;
    scope::BandEstimate bands[2];
#if !defined(OPENOSC_LITE)
    const bool filtering = source.filtering();
    const bool filterPairs = filtering && !light && frame.pairs();
#endif
    const auto collect = [&](unsigned x, uint32_t first, uint32_t last, Bucket (&bucket)[3]) {
        // Plain traces reduce channel pairs together, one visit per word. With MATH, use its
        // sample reader so the combined trace and the two inputs see the same samples.
#if defined(OPENOSC_LITE)
        if (options_.math == Math::Off || advanced) {
#else
        if (filterPairs) {
            filterColumn(source, first, last, bucket, true, pairsMath);
            statistics_.sourceReads += 2 * (last - first);
        } else if (light && (pairsMath || (showFirst && showSecond && frame.pairs()))) {
            // Count both bytes of each pair in the same pass as the two traces
            // and any MATH result. No second traversal of the acquisition.
            const uint32_t n = last - first;
            if (n) {
                light->beginPair();
                auto reader = frame.pairCursor(first);
                const auto combine = [pairsMath, op = source.combination()](int32_t a, int32_t b) __attribute__((always_inline)) {
                    if (!pairsMath) return int32_t(0);
                    return op.narrowRatio() ? op.narrow(a, b) : op(a, b);
                };
                if (light->ordered(n)) {
                    unsigned index = 0;
                    if (reader.run(n, [&](int16_t a, int16_t b) {
                            light->samplePair(index++, a, b);
                            if (showFirst) bucket[0].push(a * 256);
                            if (showSecond) bucket[1].push(b * 256);
                            if (pairsMath) bucket[math].push(combine(a * 256, b * 256));
                        }) != n) return false;
                } else if (!pairedMath<true>(reader, n, combine, showFirst, showSecond, bucket, light)) return false;
                if (!pairsMath) bucket[math] = {};
                statistics_.sourceReads += 2 * n;
            }
            for (unsigned c = 0; c < 2; ++c) {
                const auto &b = bucket[c];
                if (light->active(c))
                    light->shade(c, x, int16_t(b.low / 256), int16_t(b.high / 256), int16_t(b.last / 256), b.count);
            }
        } else if (options_.math == Math::Off || advanced || light) {
#endif
            if (showFirst && showSecond && frame.pairs()) {
                scope::ColumnStats columns[2];
                if (x < ready) cache->columns(x, columns);
                else if (!ColumnCache::reduce(frame, first, last, columns)) return false;
                bucket[0].take(columns[0]); bucket[1].take(columns[1]);
                statistics_.sourceReads += 2 * (last - first);
            } else for (unsigned c = 0; c < 2; ++c) if (source.enabled(c)) {
                auto reader = frame.cursor(scope::Channel(c), first);
                scope::ColumnStats column;
#if defined(OPENOSC_LITE)
                if (reader.column(last - first, column) != last - first) return false;
#else
                if (light && light->active(c)) {
                    if (!light->column(reader, c, x, last - first, column)) return false;
                } else if (reader.column(last - first, column) != last - first) return false;
#endif
                bucket[c].take(column);
                statistics_.sourceReads += last - first;
            }
        } else if (pairsMath) {
            const uint32_t n = last - first;
            if (!n) return true;
            auto reader = frame.pairCursor(first);
            const auto &combination = source.combination();
            if (!(combination.narrowRatio()
                      ? pairedMath(reader, n, [combination](int32_t a, int32_t b) __attribute__((always_inline)) { return combination.narrow(a, b); },
                                         showFirst, showSecond, bucket)
                      : pairedMath(reader, n, combination, showFirst, showSecond, bucket)))
                return false;
            statistics_.sourceReads += 2 * n;
        } else for (uint32_t i = first; i < last; ++i) {
            int32_t values[3];
            if (!source.recorded(i, values)) return false;
            for (unsigned c = 0; c < 3; ++c)
                if (source.enabled(c)) bucket[c].push(values[c]);
        }
#if !defined(OPENOSC_LITE)
        if (filtering && !filterPairs) filterColumn(source, first, last, bucket, false, false);
#endif
        if (advanced) { // The channels took their columns above; MATH's own values, in order.
            bucket[math] = {};
            for (uint32_t i = first; i < last; ++i) bucket[math].push(source.mathAt(i));
        }
        return true;
    };
    // The Screen readouts take each drawn column's record codes: one calculation per column, on
    // the plot's own grid. Filtered values lie between codes: to the nearest one.
#if defined(OPENOSC_LITE)
    const auto code = [](int32_t q8) { return int16_t(q8 / 256); };
#else
    const auto code = [filtering](int32_t q8) { return filtering ? Source::nearestCode(q8) : int16_t(q8 / 256); };
#endif
    const auto readout = [&](uint32_t first, uint32_t last, const Bucket (&bucket)[3]) {
        if (first >= last) return;
        screen.first = std::min(screen.first, first); screen.last = std::max(screen.last, last);
        for (unsigned c = 0; c < 2; ++c) if (bucket[c].count) {
            const auto &b = bucket[c];
            const auto n = screen.count[c]++;
            const auto low = code(b.low), high = code(b.high);
            screen.codes[c][n] = int8_t(code(b.first));
            screen.spans[c][n] = uint8_t(high - low);
            screen.minimum[c] = std::min(screen.minimum[c], low);
            screen.maximum[c] = std::max(screen.maximum[c], high);
            bands[c].add(low, high);
        }
    };
    // Compute each column boundary once.
    std::optional<Viewport::Columns> columns;
    if (aggregate) columns.emplace(viewport_, 0, frame.metadata().samples);
    else {
        // The readouts and Points use the same inclusive window. Clip before mapping to
        // pixels so that a sample just outside the record window cannot round onto an edge.
        const int64_t first = -Viewport::floorSample(-viewport_.startQ16);
        const int64_t end = Viewport::floorSample(viewport_.startQ16 + int64_t(viewport_.spanQ16)) + 1;
        screen.first = uint32_t(std::clamp<int64_t>(first, 0, frame.metadata().samples));
        screen.last = uint32_t(std::clamp<int64_t>(end, 0, frame.metadata().samples));
    }
    uint32_t boundary = columns ? columns->boundary() : 0;
    uint32_t sample = screen.first;
    unsigned nextX = points && sample < screen.last ? viewport_.sampleX(sample) : viewport_.width;
    for (unsigned x = 0; x < viewport_.width; ++x) {
        Bucket bucket[3];
        if (aggregate) {
            const uint32_t first = boundary;
            columns->next();
            const uint32_t last = boundary = columns->boundary();
            if (!collect(x, first, last, bucket)) return false;
            readout(first, last, bucket);
        } else if (!points || x == nextX) {
            int32_t values[3];
            // A sparse window has at most one acquired point per column. Use the exact
            // sample at its own X, leaving intervening columns Missing (#673).
            if (points ? source.sample(sample, values) : source.interpolate(viewport_.position(x), values))
                for (unsigned c = 0; c < 3; ++c)
                    if (source.enabled(c))
                        bucket[c].push(values[c]);
            if (points && ++sample < screen.last) nextX = viewport_.sampleX(sample);
        }
        if (adaptive)
            for (unsigned c = 0; c < 2; ++c) if (source.enabled(c) && bucket[c].count) {
                const auto &b = bucket[c];
                excursion[c] = std::max(excursion[c], (b.high - b.low - std::abs(b.last - b.first)) / 256);
            }
        for (unsigned c = 0; c < 3; ++c) {
            auto &out = storage_.traces[c].columns[x];
            out = {};
            if (!source.enabled(c) || !bucket[c].count) {
                storage_.averageValid[c][x] = false;
                continue;
            }
            const auto &b = bucket[c];
            const auto &axis = axes_[c];
            const int limit = removeDc && c == math ? AcLimit : DcLimit;
            if (removeDc && c == math) {
                mathSum += b.sum;
                mathPoints += b.count;
            }
            if (options_.averaging > 1) {
                const int32_t value = b.sum / b.count;
                auto &average = storage_.averages[c][x];
                if (!storage_.averageValid[c][x])
                    average = value;
                else if (fresh)
                    average += (value - average) / options_.averaging;
                storage_.averageValid[c][x] = true;
                out.first = out.a = out.b = out.last = axis.pixel(average, limit);
            } else if (options_.reduction==Reduction::Mean) {
                out.first=out.a=out.b=out.last=axis.pixel(b.sum/b.count, limit);
            } else {
                if (adaptive) means[c][x] = axis.pixel(b.sum / b.count, limit);
                out = {axis.pixel(b.first, limit), axis.pixel(b.lowAt <= b.highAt ? b.low : b.high, limit),
                       axis.pixel(b.lowAt <= b.highAt ? b.high : b.low, limit), axis.pixel(b.last, limit)};
            }
            auto &trace = storage_.traces[c];
            if (c < 2)
                trace.adcClipped = trace.adcClipped || Source::adcLimit(b.low, b.high);
            trace.clippedTop = trace.clippedTop || std::min(out.a, out.b) < 0;
            trace.clippedBottom = trace.clippedBottom || std::max(out.a, out.b) >= viewport_.height;
            ++statistics_.columns;
        }
    }
    // Frame averaging draws each column's mean, averaged over frames, whatever Samples says.
    for (unsigned c = 0; c < 3; ++c)
        storage_.traces[c].mean = options_.averaging > 1 || options_.reduction == Reduction::Mean;
    if (adaptive) adapt(excursion, fresh, now);
    else for (auto &choice : adaptive_) choice.reset(); // Decided afresh when Adaptive applies again.
    if (mathPoints) {
        // Remove the visible mean in the projected columns. The extended mapping above retains
        // headroom for an off-screen DC component until this shift is applied.
        const auto &axis = axes_[math];
        const int shift = axis.origin - axis.pixel(int32_t(mathSum / mathPoints), AcLimit);
        const auto move = [&](int16_t y) { return int16_t(std::clamp(y + shift, -DcLimit, DcLimit)); };
        auto &trace = storage_.traces[math];
        trace.clippedTop = trace.clippedBottom = false;
        for (unsigned x = 0; x < viewport_.width; ++x) {
            auto &c = trace.columns[x];
            if (c.first == Missing) continue;
            c = {move(c.first), move(c.a), move(c.b), move(c.last)};
            trace.clippedTop |= std::min(c.a, c.b) < 0;
            trace.clippedBottom |= std::max(c.a, c.b) >= viewport_.height;
        }
    }
    screenSeries(frame, source, bands);
    for (unsigned c = 0; c < 2; ++c)
        if (options_.peakHold && storage_.traces[c].enabled) {
            auto &peak = storage_.peaks[c];
            const auto &trace = storage_.traces[c];
            if (!peak.enabled)
                peak = trace;
            else
                for (unsigned x = 0; x < viewport_.width; ++x) {
                    const auto &p = trace.columns[x];
                    auto &b = peak.columns[x];
                    if (p.first == Missing)
                        continue;
                    if (b.first == Missing) {
                        b = p;
                        continue;
                    }
                    const auto low = std::min({b.a, b.b, p.a, p.b}), high = std::max({b.a, b.b, p.a, p.b});
                    b.a = low;
                    b.b = high;
                }
            peak.enabled = true;
        }
    xyCount_ = 0;
    return true;
}
void Model::adapt(const int32_t (&excursion)[2], bool fresh, uint32_t now) {
    const auto &screen = storage_.screen;
    bool mean[3] = {};
    for (unsigned c = 0; c < 2; ++c) {
        const unsigned n = screen.count[c];
        if (!storage_.traces[c].enabled || !n) {
            adaptive_[c].reset();
            continue;
        }
        uint8_t spans[MaximumWidth];
        std::copy(screen.spans[c], screen.spans[c] + n, spans);
        std::nth_element(spans, spans + n / 2, spans + n);
        const int noise = spans[n / 2], band = screen.maximum[c] - screen.minimum[c];
        // Columns holding the whole swing (a fast signal, or noise alone) or one with a narrow
        // excursion beyond its noise (a pulse an average would hide) keep their extremes; the
        // choice holds across records (AdaptiveChoice).
        mean[c] = adaptive_[c].update(noise, band, excursion[c], fresh, now);
    }
    mean[2] = mean[0] && mean[1]; // Preserve MATH's independent reduction decision.
#if !defined(OPENOSC_LITE)
    for (unsigned c = 0; c < 2; ++c)
        if (options_.channels[c].fixedPhosphor()) mean[c] = false; // Explicit intensity takes precedence over Auto HD.
#endif
    for (unsigned c = 0; c < 3; ++c) {
        auto &trace = storage_.traces[c];
        trace.mean = mean[c];
        if (!mean[c] || !trace.enabled) continue;
        trace.clippedTop = trace.clippedBottom = false;
        for (unsigned x = 0; x < viewport_.width; ++x) {
            auto &out = trace.columns[x];
            if (out.first == Missing) continue;
            out.first = out.a = out.b = out.last = means[c][x];
            trace.clippedTop = trace.clippedTop || out.a < 0;
            trace.clippedBottom = trace.clippedBottom || out.a >= viewport_.height;
        }
    }
}
// Completes the screen series of the plot's window: an aggregated one keeps its per-column samples; a
// window of fewer points than columns takes each of its record points (at most MaximumWidth) as they are.
void Model::screenSeries(const scope::FrameView &frame, Source &source, scope::BandEstimate (&bands)[2]) {
    auto &screen = storage_.screen;
    const auto &m = frame.metadata();
    const double rate = m.samplesPerSecond.value();
    screen.aggregated = viewport_.aggregates();
    if (screen.aggregated) {
        screen.samplesPerSecond = rate * viewport_.width * 65536.0 / double(viewport_.spanQ16 + 65536);
    } else {
        screen.samplesPerSecond = rate;
        for (unsigned c = 0; c < 2; ++c) {
            if (!source.enabled(c)) continue;
            for (uint32_t i = screen.first; i < screen.last && screen.count[c] < MaximumWidth; ++i) {
                int16_t code;
#if defined(OPENOSC_LITE)
                if (!frame.signedCode(scope::Channel(c), i, code)) break;
#else
                if (source.filtered(c)) {
                    source.input(c, i);
                    code = Source::nearestCode(source.filteredQ8(i, c));
                } else if (!frame.signedCode(scope::Channel(c), i, code)) break;
#endif
                screen.codes[c][screen.count[c]++] = int8_t(code);
                screen.minimum[c] = std::min(screen.minimum[c], code);
                screen.maximum[c] = std::max(screen.maximum[c], code);
                bands[c].add(code, code);
            }
        }
    }
#if !defined(OPENOSC_LITE)
    // A filter smooths clipped samples away (or adds its own overshoot): the input says whether the ADC clipped.
    for (unsigned c = 0; c < 2; ++c) if (source.filtered(c)) storage_.traces[c].adcClipped = source.inputClipped(c);
#endif
    if (screen.first >= screen.last) screen.first = screen.last = 0;
    for (unsigned c = 0; c < 2; ++c) {
        screen.valid[c] = source.enabled(c) && screen.count[c] > 0;
        screen.band[c] = screen.valid[c] ? bands[c].band() : scope::SignalBand{};
    }
}
} // namespace openosc::plot
