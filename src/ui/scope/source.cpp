#include "openosc/ui/scope/source.hpp"
#include "openosc/acquisition/adc_bus_glitch.hpp"
#include <algorithm>
#include <cmath>

namespace openosc::plot {
#if defined(OPENOSC_LITE)
Source::Source(const scope::FrameView &frame, const Options &options, Statistics &statistics)
#else
Source::ChannelState Source::channels_[2];
Source::Source(const scope::FrameView &frame, const Options &options, Statistics &statistics, const ChannelFilters *filters)
#endif
    : frame_(frame), options_(options), statistics_(statistics) {
    valid_ = frame.valid();
    const auto &metadata = frame.metadata();
    count_ = metadata.samples;
    origin_ = metadata.origin;
    ring_ = metadata.ring;
    mask_ = ring_ - 1;
    layout_ = metadata.layout;
    powerOfTwo_ = ring_ && (ring_ & (ring_ - 1)) == 0;
    for (unsigned i = 0; i < 4; ++i)
        banks_[i] = frame.bank(i);
    split_ = frame.split();
    const auto *c = frame.metadata().channels;
    for (unsigned i = 0; i < 2; ++i)
        enabled_[i] = read_[i] = c[i].enabled && options.channels[i].visible;
    // Volts and amperes never add up (GitHub #324). Their product is power, their ratio resistance or conductance.
    const bool mixed = c[0].probeKind != c[1].probeKind;
    bool compatible = c[0].enabled && c[1].enabled && c[0].calibrated == c[1].calibrated &&
                      (!mixed || options.math == Math::Multiply || options.math == Math::Divide);
    if (compatible && c[0].calibrated) {
        const double ratio = c[1].voltsPerCode * c[1].probeNumerator * c[0].probeDenominator /
                             (c[0].voltsPerCode * c[0].probeNumerator * c[1].probeDenominator);
        compatible = std::isfinite(ratio) && ratio >= 1.0 / 16384 && ratio <= 16384 &&
                     std::abs(c[0].zeroCode) <= 32768 && std::abs(c[1].zeroCode) <= 32768;
        if (compatible) {
            combination_.ratioQ24 = int64_t(std::llround(ratio * 16777216));
            combination_.zero1Q8 = int32_t(std::lround(c[0].zeroCode * 256));
            combination_.zero2Q8 = int32_t(std::lround(c[1].zeroCode * 256));
        }
    } else if (compatible) {
        compatible = c[0].millivoltsPerDivision == c[1].millivoltsPerDivision &&
                     uint64_t(c[0].probeNumerator) * c[1].probeDenominator ==
                         uint64_t(c[1].probeNumerator) * c[0].probeDenominator;
    }
    op_ = options.math;
    advanced_ = options.showsMath() && op_ >= Math::Multiply;
    if (mathOfOne(op_)) { // One input: it alone must be there.
        input_ = reference_ = options.mathInput & 1U;
        enabled_[2] = options.showsMath() && c[input_].enabled && !(input_ && layout_ == scope::Layout::InterleavedCh1);
        if (enabled_[2]) read_[input_] = true;
    } else {
        enabled_[2] = options.showsMath() && compatible;
        if (enabled_[2]) {
            read_[0] = read_[1] = true;
            if (options.math == Math::Subtract) combination_.ratioQ24 = -combination_.ratioQ24;
        }
    }
    if (options.showsMath() && !enabled_[2]) issue_ = MathIssue::Inputs;
    for (unsigned i = 0; i < 2; ++i) zeroQ8_[i] = c[i].enabled ? int32_t(std::lround(c[i].zeroCode * 256)) : 0;
    // What one Q8 of the trace is worth: the reference input's volts or amperes at the probe tip (codes uncalibrated).
    const auto &r = c[reference_];
    const bool volts = r.calibrated;
    const double u = volts ? r.voltsPerCode / 256 * r.probeNumerator / r.probeDenominator : 1.0 / 256;
    unitPerQ8_ = u;
    unit_ = volts ? r.unit() : "cnt";
    if (op_ == Math::Multiply || op_ == Math::Divide) scale_ = double(combination_.ratioQ24) / 16777216;
    if (op_ == Math::Multiply) { unitPerQ8_ = 32768 * u * u; unit_ = mixed && volts ? "W" : inputUnit("V\xc2\xb2", "A\xc2\xb2", "cnt\xc2\xb2"); }
    else if (op_ == Math::Divide) { unitPerQ8_ = 1.0 / 4096; unit_ = mixed ? inputUnit("\xce\xa9", "S", "") : ""; }
#if !defined(OPENOSC_LITE)
    // Channel > Filter: a channel drawn (and read) with its filter on. prepareFilters decides whether it applies.
    if (filters)
        for (unsigned i = 0; i < 2; ++i) {
            const auto &f = filters->channels[i];
            wanted_[i] = f.on() && enabled_[i] && !(i && layout_ == scope::Layout::InterleavedCh1);
            if (!wanted_[i]) continue;
            auto &filter = channels_[i].filter;
            filter = Filter();
            filter.kind = f.kind();
            filter.input = i;
            filter.hz = f.cutoffHz();
        }
#endif
}
const char *Source::inputUnit(const char *volts, const char *amperes, const char *codes) const {
    const auto &input = frame_.metadata().channels[reference_];
    return !input.calibrated ? codes : input.probeKind == scope::ProbeKind::Current ? amperes : volts;
}
namespace {
#if !defined(OPENOSC_LITE)
constexpr double Pi = 3.14159265358979323846;
constexpr unsigned NotchTerms = 7; // The DC and the sine and cosine of the mains and its 2nd and 3rd harmonics.
// The normal equations of the notch's fit, the first `n` of them solved in place (Gaussian elimination,
// partial pivoting).
bool solve(double (&a)[NotchTerms][NotchTerms], double (&b)[NotchTerms], unsigned n) {
    for (unsigned k = 0; k < n; ++k) {
        unsigned p = k;
        for (unsigned i = k + 1; i < n; ++i) if (std::fabs(a[i][k]) > std::fabs(a[p][k])) p = i;
        if (!(std::fabs(a[p][k]) > 1e-9 * (std::fabs(a[0][0]) + 1))) return false;
        if (p != k) { for (unsigned j = 0; j < n; ++j) std::swap(a[k][j], a[p][j]); std::swap(b[k], b[p]); }
        for (unsigned i = k + 1; i < n; ++i) {
            const double f = a[i][k] / a[k][k];
            for (unsigned j = k; j < n; ++j) a[i][j] -= f * a[k][j];
            b[i] -= f * b[k];
        }
    }
    for (unsigned k = n; k-- > 0;) {
        double s = b[k];
        for (unsigned j = k + 1; j < n; ++j) s -= a[k][j] * b[j];
        b[k] = s / a[k][k];
    }
    return true;
}
#endif
// Round directly to a trace code. A 64-bit library conversion for each sample is expensive on M7.
inline int32_t roundedQ8(double value) {
    if (value >= Source::MathLimitQ8) return Source::MathLimitQ8;
    if (value <= -Source::MathLimitQ8) return -Source::MathLimitQ8;
    return int32_t(value + (value < 0 ? -0.5 : 0.5));
}
} // namespace
double Source::niceStep(double wanted) {
    if (!(wanted > 0) || !std::isfinite(wanted)) return 1;
    double nice = std::pow(10.0, std::floor(std::log10(wanted)));
    for (const double m : {1.0, 2.0, 5.0, 10.0}) if (nice * m >= wanted * 0.999) return nice * m;
    return nice * 10;
}
int32_t Source::rawQ8(uint32_t index, unsigned channel) const {
    if (index >= count_) index = count_ ? count_ - 1 : 0;
    int32_t value = 0;
    if (layout_ == scope::Layout::InterleavedCh1) { frame_.interleavedQ8(index, value); return value - zeroQ8_[0]; }
    unsigned byte = byteAt(index, channel);
    if (__builtin_expect(scope::AdcBusGlitch::suspect(uint8_t(byte)), 0)) byte = resolved(uint8_t(byte), index, channel);
    return (byte < 128 ? int32_t(byte) : int32_t(byte) - 256) * 256 - zeroQ8_[channel];
}
double Source::span(unsigned channel) const {
    return std::max(std::abs(-32768.0 - zeroQ8_[channel]), std::abs(32512.0 - zeroQ8_[channel]));
}
#if !defined(OPENOSC_LITE)
// The span the projection reads ([first, last) points, `columnSamples` of them a column): the filters' warm-up,
// the integral's start and divisor, the derivative's step, the notch's fit. False: no trace (mathIssue()).
bool Source::prepareMath(uint32_t first, uint32_t last, double columnSamples, double edge) {
    if (!advanced_ || !enabled_[2]) return enabled_[2];
    const double fs = frame_.metadata().samplesPerSecond.value();
    first_ = std::min(first, count_); last_ = std::min(std::max(last, first_ + 1), count_);
    started_ = false;
    if (!(fs > 0) || count_ < 2) { enabled_[2] = false; issue_ = MathIssue::Inputs; return false; }
    const double u = unitPerQ8_;
    switch (op_) {
    case Math::Integral: { // The area from the screen's left edge, a whole screen of full scale at 32768.
        edge_ = std::clamp(edge >= 0 ? edge : double(first_), 0.0, double(count_ - 1));
        const double n = std::max<double>(1, last_ - first_);
        scale_ = 1 / n;
        unitPerQ8_ = u * n / fs; unit_ = inputUnit("V\xc2\xb7s", "A\xc2\xb7s", "cnt\xc2\xb7s");
        break;
    }
    case Math::Derivative: { // The change across one column, centred: its noise follows the zoom.
        const double cs = std::max(1.0, columnSamples);
        half_ = std::max<uint32_t>(1, uint32_t(std::lround(cs / 2)));
        scale_ = cs / (2.0 * half_);
        unitPerQ8_ = u * fs / cs; unit_ = inputUnit("V/s", "A/s", "cnt/s");
        break;
    }
    case Math::LowPass: case Math::HighPass: case Math::Notch50: case Math::Notch60: {
        static constexpr FilterKind kinds[] = {FilterKind::LowPass, FilterKind::HighPass, FilterKind::Notch50, FilterKind::Notch60};
        filter_ = Filter();
        filter_.kind = kinds[unsigned(op_) - unsigned(Math::LowPass)];
        filter_.input = input_;
        filter_.hz = MathFilter::CutoffsHz[std::min<unsigned>(options_.mathCutoff(), MathFilter::CutoffCount - 1)];
        filter_.first = first_; filter_.last = last_;
        issue_ = design(filter_, fs);
        if (issue_ != MathIssue::None) { enabled_[2] = false; return false; }
        return true;
    }
    case Math::Average:
        window_ = MathFilter::Points[std::min<unsigned>(options_.mathPoints(), MathFilter::PointsCount - 1)];
        break;
    default: break;
    }
    return true;
}
MathIssue Source::design(Filter &f, double fs) {
    if (f.mains()) return fitNotch(f, fs);
    // Second-order Butterworth (bilinear transform).
    const double fc = f.hz;
    if (!(fc < 0.5 * fs)) return MathIssue::Cutoff;
    const bool low = f.kind == FilterKind::LowPass;
    const double w = 2 * Pi * fc / fs, alpha = std::sin(w) / (2 * 0.70710678118654752);
    // Half angles retain precision at both ends of the cutoff range.
    const double s = std::sin(w / 2), c = std::cos(w / 2), a0 = 1 + alpha;
    auto &b = f.biquad;
    b.gain = (low ? s * s : c * c) / a0;
    b.middle = low ? 2 : -2;
    b.pull = 4 * s * s / a0;
    b.damping = (1 - alpha) / a0 - b.pull;
    f.warmup = uint32_t(std::min(262144.0, std::ceil(8 * fs / (2 * Pi * fc)))); // Eight time constants.
    return MathIssue::None;
}
MathIssue Source::fitNotch(Filter &f, double fs) {
    const double f0 = f.kind == FilterKind::Notch50 ? 50 : 60;
    const uint32_t first = f.first, last = f.last;
    auto &hum = f.hum.harmonics;
    f.omega = 2 * Pi * f0 / fs;
    if (last - first < fs / f0) return MathIssue::Period;
    // Keep the harmonics clear of Nyquist. Fit every sample so that a high-frequency input
    // cannot alias to the mains frequency on long records.
    unsigned orders = 0;
    while (orders < 3 && (orders + 1) * f0 < 0.45 * fs) ++orders;
    if (!orders) return MathIssue::Cutoff;
    const unsigned n = 1 + 2 * orders;
    double a[NotchTerms][NotchTerms]{}, b[NotchTerms]{};
    // At the centre of the interval the sine and cosine columns are orthogonal. Compute the
    // remaining inner products once from finite cosine sums instead of a matrix per sample.
    double sums[NotchTerms]{double(last - first)};
    for (unsigned k = 1; k <= 2 * orders; ++k) {
        const double half = k * f.omega / 2;
        sums[k] = std::sin(half * sums[0]) / std::sin(half);
    }
    a[0][0] = sums[0];
    for (unsigned j = 1; j <= orders; ++j) {
        a[0][2 * j] = a[2 * j][0] = sums[j];
        for (unsigned k = 1; k <= orders; ++k) {
            const double diff = sums[j > k ? j - k : k - j];
            a[2 * j - 1][2 * k - 1] = (diff - sums[j + k]) / 2;
            a[2 * j][2 * k] = (diff + sums[j + k]) / 2;
        }
    }
    // Use differences for the Goertzel recurrence. 4 sin²(w/2) retains precision even
    // when the window contains just one cycle across hundreds of thousands of samples.
    for (unsigned k = 0; k < 3; ++k) {
        const double half = std::sin((k + 1) * f.omega / 2);
        hum[k] = {4 * half * half};
    }
    double dc = 0;
    Values values;
    for (uint32_t i = first; i < last;) {
        const unsigned count = std::min<uint32_t>(Block, last - i);
        read(i, count, values);
        auto [h0, h1, h2] = hum; // Registers for the block.
        for (unsigned k = 0; k < count; ++k) {
            const double x = values[f.input][k] - zeroQ8_[f.input];
            dc += x;
            h0.advance(x); h1.advance(x); h2.advance(x);
        }
        hum[0] = h0; hum[1] = h1; hum[2] = h2;
        i += count;
    }
    b[0] = dc;
    for (unsigned k = 0; k < orders; ++k) {
        // The final resonator state references the last sample. Rotate it to the same
        // centre as the normal matrix, keeping the sign of the sine column.
        const auto &h = hum[k];
        const double previous = h.value - h.delta;
        const double real = h.delta + 0.5 * h.factor * previous;
        const double imag = std::sin((k + 1) * f.omega) * previous;
        const double angle = (k + 1) * f.angle(last - 1);
        const double c = std::cos(angle), s = std::sin(angle);
        b[2 * k + 1] = s * real - c * imag;
        b[2 * k + 2] = c * real + s * imag;
    }
    if (!solve(a, b, n)) return MathIssue::Period;
    for (unsigned k = 0; k < orders; ++k) {
        hum[k].sine = b[2 * k + 1];
        hum[k].cosine = b[2 * k + 2];
    }
    return MathIssue::None;
}
void Source::seedNotch(Filter &f, uint32_t index) {
    for (unsigned k = 0; k < 3; ++k) {
        auto &h = f.hum.harmonics[k];
        const auto signal = [&](double a) { return h.sine * std::sin(a) + h.cosine * std::cos(a); };
        const double angle = (k + 1) * f.angle(index);
        h.value = signal(angle);
        h.delta = h.value - signal(angle - (k + 1) * f.omega);
    }
}
// The filter's state at `start`: a biquad settled on the input a warm-up earlier (`start` moves back to it),
// the notch's resonators on its fitted sinusoids.
void Source::settle(Filter &f, uint32_t &start, int32_t zero) {
    if (f.mains()) { seedNotch(f, start); return; }
    start = start > f.warmup ? start - f.warmup : 0;
    auto &b = f.biquad;
    b.x1 = b.x2 = rawQ8(start, f.input) + zero; // Settled on the first point.
    b.last = f.kind == FilterKind::LowPass ? b.x1 : 0;
    b.feed = -b.pull * b.last;
}
double Source::stepFilter(Filter &f, uint32_t n) {
    const int32_t x = rawQ8(n, f.input);
    if (!f.mains()) return f.biquad.output(f.biquad.input(x));
    if (n % Reseed == 0) seedNotch(f, n);
    return f.hum.output(f.hum.input(x));
}
// -O2 orders the steps around each other's latencies, at half the cycles of -Os.
template <class Section>
[[gnu::noinline, gnu::optimize("O2")]] bool Source::run(Section &section, int32_t *values, unsigned count, int32_t offset) {
    Section s = section;
    const double bias = offset + 32768.5; // Positive within the span: the conversion rounds to the nearest.
    const auto code = [bias](double y) __attribute__((always_inline)) {
        const int32_t rounded = int32_t(y + bias);
        return std::min(rounded & ~(rounded >> 31), int32_t(65280)) - 32768; // Below 0: 0.
    };
    bool clipped = adcLimit(*values, *values);
    double in = s.input(*values);
    for (const int32_t *last = values + count - 1; values != last; ++values) {
        const double y = s.output(in);
        const int32_t x = values[1];
        clipped |= adcLimit(x, x);
        in = s.input(x);
        *values = code(y);
    }
    *values = code(s.output(in));
    section = s;
    return clipped;
}
void Source::prepareFilters(uint32_t first, uint32_t last) {
    const double fs = frame_.metadata().samplesPerSecond.value();
    for (unsigned c = 0; c < 2; ++c) {
        filtered_[c] = false;
        filterIssue_[c] = MathIssue::None;
        if (!wanted_[c]) continue;
        auto &state = channels_[c];
        auto &f = state.filter;
        f.first = std::min(first, count_); f.last = std::min(std::max(last, f.first + 1), count_);
        state.started = false;
        filterIssue_[c] = !(fs > 0) || count_ < 2 ? MathIssue::Inputs : design(f, fs);
        filtered_[c] = filterIssue_[c] == MathIssue::None;
    }
}
int32_t Source::filteredQ8(uint32_t index, unsigned c) {
    const auto &state = channels_[c & 1];
    if (!(state.started && index < state.next && state.next - index <= Kept)) {
        reach(c & 1, index);
        readTo(c & 1, index + 1);
    }
    return state.kept[index % Kept];
}
void Source::filter(uint32_t first, unsigned count, Values &values) {
    for (unsigned c = 0; c < 2; ++c)
        if (filtered_[c]) {
            reach(c, first);
            clipped_[c] |= advance(c, values[c], count);
        }
}
void Source::reach(unsigned c, uint32_t index) {
    auto &state = channels_[c];
    // Behind, or far ahead: start again a few points back (the biquad a warm-up before them).
    if (!state.started || index < state.next || index - state.next > 65536) {
        uint32_t start = index - std::min<uint32_t>(index, Kept - 1);
        settle(state.filter, start, zeroQ8_[c]);
        state.next = start;
        state.started = true;
    }
    if (state.next != index) readTo(c, index);
}
[[gnu::noinline]] void Source::readTo(unsigned c, uint32_t end) {
    Values values;
    for (const auto &next = channels_[c].next; next < end;) {
        const unsigned count = std::min<uint32_t>(Block, end - next);
        read(next, count, values);
        advance(c, values[c], count);
    }
}
// The channel's next `count` points, filtered in place.
bool Source::advance(unsigned c, int32_t *values, unsigned count) {
    auto &state = channels_[c];
    auto &f = state.filter;
    bool clipped = false;
    while (count) {
        unsigned n = count;
        if (f.mains()) { // The codes' zero passes the notch and the low-pass; the high-pass removes it.
            n = std::min<uint32_t>(n, Reseed - state.next % Reseed);
            if (state.next % Reseed == 0) seedNotch(f, state.next);
            clipped |= run(f.hum, values, n, 0);
        } else {
            clipped |= run(f.biquad, values, n, f.kind == FilterKind::HighPass ? zeroQ8_[c] : 0);
        }
        for (unsigned i = n > Kept ? n - Kept : 0; i < n; ++i) state.kept[(state.next + i) % Kept] = values[i];
        state.next += n; values += n; count -= n;
    }
    return clipped;
}
// The state again from Kept - 1 points before `index`, so every output kept_ holds afterwards is valid
// (interpolation reads a few points back).
void Source::restart(uint32_t index) {
    uint32_t start = index - std::min<uint32_t>(index, Kept - 1);
    switch (op_) {
    case Math::Integral: { // Trapezoids of the linear interpolation, zero at the edge: I(start) directly.
        const uint32_t e0 = uint32_t(edge_);
        const double f = edge_ - e0, x0 = rawQ8(e0, input_), xe = x0 + (rawQ8(e0 + 1, input_) - x0) * f;
        double area;
        if (start > e0) {
            area = (1 - f) * (xe + rawQ8(e0 + 1, input_)) / 2;
            for (uint32_t k = e0 + 1; k < start; ++k) area += (double(rawQ8(k, input_)) + rawQ8(k + 1, input_)) / 2;
        } else {
            area = -f * (x0 + xe) / 2;
            for (uint32_t k = e0; k > start; --k) area -= (double(rawQ8(k - 1, input_)) + rawQ8(k, input_)) / 2;
        }
        sum_ = area; x1_ = rawQ8(start, input_);
        kept_[start % Kept] = roundedQ8(area * scale_);
        next_ = start + 1; started_ = true;
        return;
    }
    case Math::LowPass: case Math::HighPass: case Math::Notch50: case Math::Notch60: settle(filter_, start); break;
    case Math::Average: {
        sum_ = 0;
        const int64_t from = int64_t(start) - window_ / 2;
        for (uint32_t k = 0; k < window_; ++k) sum_ += rawQ8(uint32_t(std::max<int64_t>(0, from + k)), input_);
        break;
    }
    default: break;
    }
    next_ = start;
    started_ = true;
}
int32_t Source::step(uint32_t n) {
    double y = 0;
    switch (op_) {
    case Math::Integral: { const double x = rawQ8(n, input_); sum_ += (x1_ + x) / 2; x1_ = x; y = sum_ * scale_; break; }
    case Math::LowPass: case Math::HighPass: case Math::Notch50: case Math::Notch60: y = stepFilter(filter_, n); break;
    case Math::Average: {
        y = sum_ / window_;
        const int64_t out = int64_t(n) - window_ / 2, in = out + window_;
        sum_ += rawQ8(uint32_t(std::min<int64_t>(in, count_ - 1)), input_) - rawQ8(uint32_t(std::max<int64_t>(0, out)), input_);
        break;
    }
    default: break;
    }
    return roundedQ8(y);
}
#endif
int32_t Source::mathAt(uint32_t index) {
    switch (op_) {
    case Math::Multiply: { // CH2 in CH1's codes without rounding it first: a coarser CH2 keeps its exact steps.
        const double a = rawQ8(index, 0), b = rawQ8(index, 1) * scale_;
        return roundedQ8(a * b / 32768);
    }
    case Math::Divide: {
        // The divisor within half of its own code of zero (on its own range, before the ratio): saturated.
        const int32_t a = rawQ8(index, 0), second = rawQ8(index, 1);
        if (std::abs(second) < 128) return a == 0 ? 0 : a > 0 ? MathLimitQ8 : -MathLimitQ8;
        const double ratio = double(a) * 4096 / (second * scale_);
        return roundedQ8(ratio);
    }
#if defined(OPENOSC_LITE)
    default: break;
    }
    return 0;
}
#else
    case Math::Derivative: {
        const uint32_t lo = index >= half_ ? index - half_ : 0, hi = std::min(index + half_, count_ - 1);
        if (hi <= lo) return 0;
        return roundedQ8(double(rawQ8(hi, input_) - rawQ8(lo, input_)) * (2.0 * half_ / (hi - lo)) * scale_);
    }
    default: break;
    }
    if (started_ && index < next_ && next_ - index <= Kept) return kept_[index % Kept];
    // Far ahead: start again closer (warm-up), except the integral, which steps on from where it is.
    if (!started_ || index < next_ || (op_ != Math::Integral && index - next_ > 65536)) restart(index);
    while (next_ <= index) { kept_[next_ % Kept] = step(next_); ++next_; }
    return kept_[index % Kept];
}
#endif
double Source::mathDivisionQ8(int divisions) const {
    if (advanced_) { // Each operation's own reach: its inputs' spans, less their zeros; twice that for the derivative.
        double reach = span(input_);
        if (op_ == Math::Multiply) reach = span(0) * span(1) * std::fabs(double(combination_.ratioQ24) / 16777216) / 32768;
        else if (op_ == Math::Divide) reach = 32768; // A ratio of 8.
#if !defined(OPENOSC_LITE)
        else if (op_ == Math::Derivative) reach = 65536;
#endif
        reach *= options_.mathView.removeDc ? 2 : 1;
        const double half = divisions * .5;
        return std::max(1.0, reach / (half - .25));
    }
    // Bound the sum or difference by the two ADC spans, including their recorded DC zeros.
    const bool add = options_.math == Math::Add;
    const int32_t low = combine(-32768, add ? -32768 : 32512);
    const int32_t high = combine(32512, add ? 32512 : -32768);
    // With DC removal, the visible mean can sit anywhere in this interval.
    const int32_t reach = options_.mathView.removeDc ? high - low : std::max(std::abs(low), std::abs(high));
    const double half = divisions * .5;
    // Calibrated MATH rounds up to the next preset, which usually supplies its own margin.
    const double fit = frame_.metadata().channels[0].calibrated ? half : half - .25;
    return std::max(1.0, reach / fit);
}
uint8_t Source::byteAt(uint32_t index, unsigned channel) const {
    uint32_t position = uint32_t(origin_ + index);
    position = powerOfTwo_ ? position & mask_ : position % ring_;
    if (layout_ == scope::Layout::FourByteBanks)
        return reinterpret_cast<const uint8_t *>(banks_[position & 3])[position >> 2];
    const uint16_t word =
        layout_ == scope::Layout::Linear ? banks_[0][position] : this->word(position);
    return uint8_t(word >> (channel * 8));
}
__attribute__((noinline, cold)) uint8_t Source::resolved(uint8_t byte, uint32_t index, unsigned channel) const {
    if (count_ < 2) return byte;
    return scope::AdcBusGlitch::resolve(byte, byteAt(index ? index - 1 : index + 1, channel),
                                        byteAt(index + 1 < count_ ? index + 1 : index - 1, channel));
}
#if !defined(OPENOSC_LITE)
[[gnu::optimize("O2")]] void Source::read(uint32_t first, unsigned count, Values &values) const {
    if (frame_.pairs()) {
        int32_t *a = values[0], *b = values[1];
        frame_.pairCursor(first).run(count, [&](int16_t ch1, int16_t ch2) __attribute__((always_inline)) { *a++ = ch1 * 256; *b++ = ch2 * 256; });
    } else if (layout_ == scope::Layout::InterleavedCh1) { // With the fraction of its correction.
        for (unsigned i = 0; i < count; ++i) frame_.interleavedQ8(first + i, values[0][i]);
    } else {
        const unsigned c = frame_.metadata().channels[0].enabled ? 0 : 1;
        int32_t *out = values[c];
        frame_.cursor(scope::Channel(c), first).run(count, [&](int16_t code) __attribute__((always_inline)) { *out++ = code * 256; });
    }
}
bool Source::sample(uint32_t index, int32_t (&v)[3]) {
    if (!recorded(index, v)) return false;
    for (unsigned c = 0; c < 2; ++c) if (filtered_[c]) v[c] = filteredQ8(index, c);
    return true;
}
#endif
bool Source::recorded(uint32_t index, int32_t (&v)[3]) {
    if (!valid_ || index >= count_)
        return false;
    v[0] = v[1] = v[2] = 0;
    if (!read_[0] && !read_[1])
        return true;
    if (layout_ == scope::Layout::InterleavedCh1) { // CH1 alone: the frame's own pairs, correction and bus rule.
        if (!frame_.interleavedQ8(index, v[0])) return false;
        ++statistics_.sourceReads;
        if (enabled_[2] && advanced_) v[2] = mathAt(index); // One-input MATH of CH1 (interpolated views).
        return true;
    }
    uint32_t position = uint32_t(origin_ + index);
    position = powerOfTwo_ ? position & mask_ : position % ring_;
    uint16_t word;
    if (layout_ == scope::Layout::FourByteBanks) {
        // The one enabled channel's byte, placed in that channel's half of the word.
        const uint8_t byte = reinterpret_cast<const uint8_t *>(banks_[position & 3])[position >> 2];
        word = read_[1] ? uint16_t(byte << 8) : byte;
    } else {
        word = layout_ == scope::Layout::Linear ? banks_[0][position] : this->word(position);
    }
    for (unsigned c = 0; c < 2; ++c)
        if (read_[c]) {
            unsigned byte = (word >> (c * 8)) & 255;
            if (__builtin_expect(scope::AdcBusGlitch::suspect(uint8_t(byte)), 0))
                byte = resolved(uint8_t(byte), index, c);
            const int raw = byte < 128 ? int(byte) : int(byte) - 256;
            v[c] = int32_t(raw) * 256;
            ++statistics_.sourceReads;
        }
    if (enabled_[2]) v[2] = advanced_ ? mathAt(index) : combine(v[0], v[1]);
    return true;
}
} // namespace openosc::plot
