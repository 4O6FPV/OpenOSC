#pragma once
#include <cstdint>
#include "openosc/acquisition/spectrum.hpp"

namespace openosc::plot {
#if defined(OPENOSC_LITE)
// The Scope's plot is always 176 rows high here (ScopeScreen checks it), so the persistence bitmap needs no more.
constexpr unsigned MaximumWidth = 320, MaximumHeight = 176, MaximumXYPoints = 640;
#else
constexpr unsigned MaximumWidth = 320, MaximumHeight = 240, MaximumXYPoints = 640;
#endif
constexpr int16_t Missing = -32768;
constexpr uint16_t InfinitePersistence=65535;
// Waterfall (GitHub #571): the FFT's history, one row per record. Eye: the eye diagram (EyeOptions,
// docs/EYE_DIAGRAM.md). The values are stored and listed in this order: a new view goes last.
enum class Mode : uint8_t { Time, XY, Spectrum, SpectrumOverlay, Waterfall, Eye };
enum class Style : uint8_t { Vectors, Points, Envelope };
enum class Grid : uint8_t { Full, Major, Axes, None };
enum class DelayLabel : uint8_t { Off, Auto, Always, Count };
// MATH (docs/SCOPE_MATH.md): CH1 with CH2 (sum, difference, product, quotient), or one input (Options::mathInput)
// integrated, differentiated, filtered (low-pass, high-pass at Options::mathCutoff), cleared of mains hum
// (50 or 60 Hz and two harmonics) or averaged over Options::mathPoints points.
enum class Math : uint8_t { Off, Add, Subtract, Multiply, Divide, Integral, Derivative, LowPass, HighPass, Notch50, Notch60, Average, Count };
enum class MathIssue : uint8_t { None, Inputs, Cutoff, Period };
inline constexpr bool mathOfBoth(Math m) { return m == Math::Add || m == Math::Subtract || m == Math::Multiply || m == Math::Divide; }
#if defined(OPENOSC_LITE)
inline constexpr bool mathOfOne(Math) { return false; } // LITE keeps the two-input operations.
#else
inline constexpr bool mathOfOne(Math m) { return m >= Math::Integral && m < Math::Count; }
#endif
// Its trace in its input's volts, or amperes with a current probe (filters, notch, average), or in a unit of
// its own (V², W, ratio, V·s, V/s).
inline constexpr bool mathInVolts(Math m) { return m == Math::Add || m == Math::Subtract || (m >= Math::LowPass && m < Math::Count); }
// The settings of the advanced operations: the filters' cutoff and the average's length, by index.
struct MathFilter {
    static constexpr uint32_t CutoffsHz[] = {10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000, 200000, 500000, 1000000};
    static constexpr uint16_t Points[] = {2, 4, 8, 16, 32, 64, 128, 256, 512, 1024};
    static constexpr unsigned CutoffCount = sizeof CutoffsHz / sizeof *CutoffsHz, PointsCount = sizeof Points / sizeof *Points;
    static_assert(CutoffCount <= 16 && PointsCount <= 16, "Both MATH indices must fit four bits");
    static constexpr unsigned DefaultCutoff = 6, DefaultPoints = 3; // 1 kHz, 16 points.
    static constexpr uint8_t DefaultPacked = uint8_t(DefaultCutoff | DefaultPoints << 4);
};
// Samples of a column: Peak (its extremes), Mean (HD: their average), Adaptive (each trace takes
// Mean when its columns hold only noise around a slower signal, else Peak: Model::effectiveMean).
enum class Reduction : uint8_t { Peak, Mean, Adaptive };
enum class Interpolation : uint8_t { Linear, Sinc, Spline };
// What the arrows act on: F1..F4, and Zoom & Pan (issue #96: Up/Down zoom, Left/Right pan; F4 Back).
enum class Focus : uint8_t { Scale, Position, Trigger, Cursor, Zoom };
enum class CursorLine : uint8_t { None, TimeA, TimeB, LevelA, LevelB, PairA, PairB };
// Density grading (GitHub #85): a channel drawn by how often its recent fresh records crossed each
// pixel (Persistence keeps the levels), in heat colours or one colour's intensity.
// Phosphor grades dwell within each column and integrates aligned live vectors. The first three
// values are the original channel menu and remote control indices.
enum class Grade : uint8_t { Off, Colors, Mono, Phosphor, PhosphorAuto, PhosphorSoft, Count };
struct DensityDuration {
    static constexpr uint8_t Tenths[] = {0, 1, 2, 3, 10, 30};
    static constexpr unsigned Count = sizeof Tenths;
    static constexpr unsigned choice(uint16_t ms) {
        for (unsigned i = 0; i < Count; ++i)
            if (Tenths[i] * 100U == ms) return i;
        return Count;
    }
};
// Grid and trace brightness (GitHub #86): the percent of a colour shown over the plot's background
// (100: the colour itself, 0: the background), in steps of Step. A trace keeps at least LowestTrace:
// Visible hides it. A value between steps (a hand-edited file) moves to the adjacent step.
struct Brightness {
    static constexpr uint8_t Full = 100, Step = 10, LowestGrid = 0, LowestTrace = 10;
    static constexpr unsigned choices(uint8_t lowest) { return (Full - lowest) / Step + 1U; }
    // The choice of a percent; choices(lowest) for one between steps.
    static constexpr unsigned choice(uint8_t percent, uint8_t lowest) {
        return percent >= lowest && percent <= Full && percent % Step == 0 ? unsigned(percent - lowest) / Step : choices(lowest);
    }
    static constexpr uint8_t percent(unsigned choice, uint8_t lowest) { return uint8_t(lowest + choice * Step); }
    static constexpr uint8_t step(uint8_t percent, int direction, uint8_t lowest) {
        const int next = direction > 0 ? (percent / Step + 1) * Step : ((percent + Step - 1) / Step - 1) * Step;
        return uint8_t(next < lowest ? lowest : next > Full ? Full : next);
    }
};
struct ChannelOptions {
    static constexpr uint8_t InheritColor = 0xff;
    int16_t positionPermille = 500;
    uint16_t gainPercent = 100;
    uint8_t width = 1, opacity = 255;
    bool visible = true, invert = false;
    // The held view's mV/div at the probe tip, or 0 for the recorded scale. This changes only
    // projection; the held samples, calibration and acquisition metadata retain their values.
    float heldMillivoltsAtTip = 0;
    Grade grade = Grade::Off;
    uint8_t gradeColor = InheritColor; // Mono and Phosphor use the channel colour or a swatch.
    // Its trace's shade (Brightness, GitHub #86): trace, Peak Hold, Persistence, Glow, X-Y and
    // density alike; opacity stays the older see-through alpha of the settings file.
    uint8_t brightness = Brightness::Full;
    uint8_t densityDuration = 0; // DensityDuration choice for Colors. Zero follows Persistence.
#if !defined(OPENOSC_LITE)
    bool graded() const { return grade != Grade::Off; }
    bool phosphor() const { return grade >= Grade::Phosphor; }
    bool fixedPhosphor() const { return grade == Grade::Phosphor || grade == Grade::PhosphorSoft; }
    bool singleColor() const { return grade == Grade::Mono || phosphor(); }
    bool hasDensityDuration() const { return grade == Grade::Colors && densityDuration != 0; }
    uint16_t densityDurationMs() const { return DensityDuration::Tenths[densityDuration] * 100U; }
#endif
};
struct CursorOptions {
    uint16_t xA = 250, xB = 750, yA = 250, yB = 750;
    uint8_t channel = 0;
    bool time = false, voltage = false, paired = false; // F4 selects A or B across both axes (#630).
};
// Cursor positions are thousandths of the plot, so they survive a change of its size.
inline int cursorPixel(unsigned permille, int span) { return int((int64_t(permille) * span + 500) / 1000); }
// The frequency counter overlay: its source (0 off, 1 CH1, 2 CH2), readings averaged, correction.
// estimate (GitHub #172): 1 shows the record's own edge frequency, marked "~", for a Clean count of
// no edges (CounterEstimate); 0 says "no signal". timed (GitHub #173): 1 times CH1's edges below
// 5 kHz (a reciprocal count), 0 keeps the gate count. Both 0 by default, absent from older themes.
struct CounterOptions {
    uint8_t source = 0, average = 1;
    int16_t ppm = 0;
    uint8_t estimate = 0, timed = 0;
    // GitHub #229: digits after the decimal point of the counter's frequency: Auto (0, the default and
    // every older theme: the digits its scatter supports) or 2 to 6. In the struct's padding after
    // `timed`: Options keeps its size.
    static constexpr uint8_t AutoDecimals = 0, MinimumDecimals = 2, MaximumDecimals = 6;
    uint8_t decimals = AutoDecimals;
    bool valid() const {
        return source <= 2 && (average == 1 || average == 3 || average == 10) && ppm >= -1000 && ppm <= 1000 && estimate <= 1 && timed <= 1 &&
               (decimals == AutoDecimals || (decimals >= MinimumDecimals && decimals <= MaximumDecimals));
    }
};
struct MathView {
    static constexpr unsigned TraceIndex = 2;
    static constexpr uint16_t MinimumGain = 1, MaximumGain = 6400;
    int16_t positionPermille = 500;
    uint16_t gainPercent = 100;
    bool removeDc = false;
    uint8_t scaleStep = 0; // Calibrated MATH uses this V/div preset, or the automatic scale at zero.
    bool operator==(const MathView &o) const {
        return positionPermille == o.positionPermille && gainPercent == o.gainPercent &&
               removeDc == o.removeDc && scaleStep == o.scaleStep;
    }
};
// The eye diagram (docs/EYE_DIAGRAM.md): every bit of each record folded onto a window of one to
// three unit intervals (UI) and counted per pixel. The clock that places the bits: Recovered from the
// data's own edges (a software PLL), the other channel's Rising, Falling or both edges (SPI, I2S, DDR:
// the data sampled on them), or Uart: each frame placed by its start bit at the bit rate.
enum class EyeClock : uint8_t { Recovered, Rising, Falling, Both, Uart, Count };
// A hexagon in the eye's opening that no trace should cross; the size it takes of the opening.
enum class EyeMask : uint8_t { Off, Small, Medium, Large, Count };
struct EyeOptions {
    // The bit rates to choose from (Auto first) and the thresholds (Auto, then percent of the swing):
    // Options keeps an index of each (packed()).
    static constexpr uint32_t Rates[] = {0, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 250000, 460800, 500000,
                                         921600, 1000000, 1500000, 2000000, 2500000, 3000000, 4000000, 5000000, 8000000, 10000000,
                                         12000000, 12500000, 16000000, 20000000, 25000000, 30000000, 40000000, 50000000};
    static constexpr unsigned RateCount = sizeof Rates / sizeof *Rates;
    static constexpr uint8_t Thresholds[] = {0, 10, 20, 30, 40, 50, 60, 70, 80, 90};
    static constexpr unsigned ThresholdCount = sizeof Thresholds;
    static constexpr uint32_t MaximumBitRate = 50000000;
    static constexpr uint8_t MinimumFrameBits = 7, MaximumFrameBits = 13, DefaultFrameBits = 10, MaximumWindow = 3;
    static constexpr unsigned Histories = 3; // Infinite, then a half-life of 1 s or 5 s.
    uint32_t bitRate = 0; // Bits per second, one of Rates; 0: Auto, from the record's own edges.
    uint8_t channel = 0;  // The data input; the clock modes take the other.
    EyeClock clock = EyeClock::Recovered;
    uint8_t threshold = 0; // One of Thresholds: 0 Auto (halfway between the levels), else percent of the swing.
    uint8_t window = 2;    // Unit intervals across the plot.
    EyeMask mask = EyeMask::Off;
    uint8_t frameBits = DefaultFrameBits; // Uart: start, data, parity and stop bits.
    uint8_t history = 0;
    static constexpr uint16_t halfLifeMs(uint8_t history) { return history == 1 ? 1000 : history == 2 ? 5000 : 0; }
    static constexpr unsigned rateIndex(uint32_t rate) {
        for (unsigned i = 0; i < RateCount; ++i) if (Rates[i] == rate) return i;
        return RateCount;
    }
    // The listed rate nearest to `rate` (a UART decoder's own: 0 stays Auto).
    static constexpr uint32_t nearestRate(uint32_t rate) {
        uint32_t best = 0;
        for (unsigned i = 1; i < RateCount; ++i) {
            const uint32_t d = Rates[i] > rate ? Rates[i] - rate : rate - Rates[i], b = best > rate ? best - rate : rate - best;
            if (rate && (best == 0 || d < b)) best = Rates[i];
        }
        return best;
    }
    static constexpr unsigned thresholdIndex(uint8_t percent) {
        for (unsigned i = 0; i < ThresholdCount; ++i) if (Thresholds[i] == percent) return i;
        return ThresholdCount;
    }
    bool clocked() const { return clock == EyeClock::Rising || clock == EyeClock::Falling || clock == EyeClock::Both; }
    bool valid() const {
        return rateIndex(bitRate) < RateCount && channel < 2 && clock < EyeClock::Count && thresholdIndex(threshold) < ThresholdCount &&
               window >= 1 && window <= MaximumWindow && mask < EyeMask::Count && frameBits >= MinimumFrameBits &&
               frameBits <= MaximumFrameBits && history < Histories;
    }
    // What the folded bits depend on: another of these starts the eye again. The mask and the history keep it.
    bool sameFold(const EyeOptions &o) const {
        return bitRate == o.bitRate && channel == o.channel && clock == o.clock && threshold == o.threshold && window == o.window &&
               frameBits == o.frameBits;
    }
    bool operator==(const EyeOptions &o) const { return sameFold(o) && mask == o.mask && history == o.history; }
    // Three bytes, all zero for the defaults (Options keeps them in its padding):
    // [0] rate index (5 bits), channel (1), window code (2: 2, 1, 3 UI); [1] clock (3), mask (2), history (2);
    // [2] threshold index (4), frame code (3: 10, 11, 12, 13, 7, 8, 9 bits).
    struct Packed { uint8_t a = 0, b = 0, c = 0; };
    Packed packed() const {
        const unsigned w = window == 1 ? 1 : window == 3 ? 2 : 0, f = unsigned(frameBits + 7 - DefaultFrameBits) % 7;
        return {uint8_t((rateIndex(bitRate) % RateCount) | (channel & 1) << 5 | w << 6),
                uint8_t((unsigned(clock) & 7) | (unsigned(mask) & 3) << 3 | (history & 3) << 5),
                uint8_t((thresholdIndex(threshold) % ThresholdCount) | f << 4)};
    }
    // False for bytes no EyeOptions packs (a hand-edited or corrupt value).
    static bool unpack(Packed p, EyeOptions &out) {
        const unsigned rate = p.a & 31, w = p.a >> 6, clock = p.b & 7, mask = p.b >> 3 & 3, history = p.b >> 5 & 3,
                       threshold = p.c & 15, f = p.c >> 4 & 7;
        if (rate >= RateCount || w > 2 || clock >= unsigned(EyeClock::Count) || history >= Histories || threshold >= ThresholdCount ||
            f > 6 || (p.b & 0x80) || (p.c & 0x80))
            return false;
        out.bitRate = Rates[rate]; out.channel = uint8_t(p.a >> 5 & 1); out.window = uint8_t(w == 1 ? 1 : w == 2 ? 3 : 2);
        out.clock = EyeClock(clock); out.mask = EyeMask(mask); out.history = uint8_t(history);
        out.threshold = Thresholds[threshold]; out.frameBits = uint8_t((f + DefaultFrameBits - MinimumFrameBits) % 7 + MinimumFrameBits);
        return true;
    }
};
struct Options {
    Mode mode = Mode::Time;
    Style style = Style::Vectors;
    Grid grid = Grid::Full;
    Math math = Math::Off;
    Reduction reduction = Reduction::Peak;
    Interpolation interpolation = Interpolation::Linear;
    DelayLabel delayLabel = DelayLabel::Auto;
    uint8_t eyePacked0 = 0; // The eye diagram's settings (eye()): in the padding of three places, so Options keeps its size.
    ChannelOptions channels[2];
    CursorOptions cursors;
    scope::SpectrumOptions spectrum;
    uint8_t eyePacked1 = 0;
    uint16_t zoom = 1, persistenceMs = 0;
    // MATH's one-input operations (docs/SCOPE_MATH.md), in the padding before panPpb: Options keeps its size
    // (the theme slots in SRAM4 hold it). mathInput: 0 CH1, 1 CH2; mathFilter: the cutoff index in the low
    // nibble, the average's points index in the high one (MathFilter).
    uint8_t mathInput = 0;
    uint8_t mathFilter = MathFilter::DefaultPacked;
    unsigned mathReference() const { return mathOfOne(math) ? mathInput : 0; }
    unsigned mathCutoff() const { return mathFilter & 15U; }
    void mathCutoff(unsigned i) { mathFilter = uint8_t((mathFilter & 0xf0) | (i & 15U)); }
    unsigned mathPoints() const { return mathFilter >> 4; }
    void mathPoints(unsigned i) { mathFilter = uint8_t((mathFilter & 0x0f) | (i & 15U) << 4); }
    int32_t panPpb = 0; // Parts per billion of the record (PanFull: all of it).
    static constexpr int32_t PanFull = 1000000000;
    // zoomOut views more than one screen of a longer record. Zoom & Pan keeps one of zoom/zoomOut at 1 (ViewZoom).
    uint8_t averaging = 1, zoomOut = 1;
    uint8_t gridBrightness = Brightness::Full; // Brightness, GitHub #86.
    static constexpr uint16_t MaximumZoom = 256;
    static constexpr uint8_t MaximumZoomOut = 64;
    bool lockTrigger = true, showTrigger = true, showZero = true, glow = false, peakHold = false,
         showScale = true, showGeneratorDetails = true;
    bool triggerLinesOnFocus = false; // Restrict the dashed guides to F3, keeping the edge markers (#625).
    uint8_t eyePacked2 = 0;
    // The time/div a held record is shown at: the next capture's, chosen in HOLD (issue #7), so the
    // held view shows what RUN will use. 0: the record's own. View only, never the record's metadata.
    uint64_t heldTimebaseNs = 0;
    bool centerHeldTrigger = false; // View-only override of a held record's original pretrigger.
    // Square divisions, 10 x 6 at whole pixels (centred in the plot). False keeps the 10 x 8 grid.
    bool squareGrid = false;
    CounterOptions counter;
    MathView mathView;
    // The eye diagram's settings, unpacked (invalid bytes read as the defaults; valid() refuses them).
    EyeOptions eye() const {
        EyeOptions e;
        EyeOptions::unpack({eyePacked0, eyePacked1, eyePacked2}, e);
        return e;
    }
    void eye(const EyeOptions &e) {
        const auto p = e.packed();
        eyePacked0 = p.a; eyePacked1 = p.b; eyePacked2 = p.c;
    }
    bool eyeValid() const { EyeOptions e; return EyeOptions::unpack({eyePacked0, eyePacked1, eyePacked2}, e); }
    bool usesSquareGrid() const { return squareGrid; }
#if defined(OPENOSC_LITE)
    // LITE draws Y-T and X-Y alone.
    static constexpr bool showsSpectrum() { return false; }
    static constexpr bool spectrumOnly() { return false; }
    static constexpr bool graded() { return false; }
    bool timeView() const { return mode == Mode::Time; }
#else
    bool showsSpectrum() const { return mode == Mode::Spectrum || mode == Mode::SpectrumOverlay || mode == Mode::Waterfall; }
    bool timeView() const { return mode == Mode::Time || mode == Mode::SpectrumOverlay; } // Traces over a time axis.
    // A view of the FFT alone: no time traces, markers or time-domain history.
    bool spectrumOnly() const { return mode == Mode::Spectrum || mode == Mode::Waterfall; }
#endif
    bool showsMath() const { return math != Math::Off && timeView(); }
#if !defined(OPENOSC_LITE)
    // Auto follows Persistence, with a one-second default when Persistence is off.
    static constexpr uint16_t DensityHistoryMs = 1000;
    uint16_t densityHistoryMs(unsigned c) const {
        if (channels[c].hasDensityDuration()) return channels[c].densityDurationMs();
        return persistenceMs ? persistenceMs : DensityHistoryMs;
    }
    bool hasDensityDuration() const {
        return graded() && (channels[0].hasDensityDuration() || channels[1].hasDensityDuration());
    }
    bool graded() const { return (mode == Mode::Time || mode == Mode::SpectrumOverlay) && (channels[0].graded() || channels[1].graded()); }
#endif
    bool valid() const;
    bool sameTransform(const Options &other) const;
#if !defined(OPENOSC_LITE)
    // The waterfall's rows stay valid: the same transform, scale and shown bins (GitHub #571).
    bool sameWaterfall(const Options &other) const;
    // The eye diagram's counts stay valid: its fold and what places a code on a row (a channel's gain,
    // position, inversion and held scale, the plot's grid). Zoom, pan, the held time/div, the FFT, the
    // trace looks and the persistence do not take part in it.
    bool sameEye(const Options &other) const;
#endif
    // What HOLD may change to explore one record; a new capture starts from `saved` again.
    void restoreHeldView(const Options &saved);
};
struct Point {
    int16_t x = Missing, y = Missing;
};
// First, two chronological extrema, last. Missing never becomes an on-screen zero.
struct Column {
    int16_t first = Missing, a = Missing, b = Missing, last = Missing;
};
struct Trace {
    Column columns[MaximumWidth];
    int16_t zero = 0;
    bool enabled = false, clippedTop = false, clippedBottom = false, adcClipped = false;
    bool mean = false; // Its columns show the average of their samples (HD or frame averaging), not their extremes.
    bool sparsePoints = false; // A captured reference must still draw isolated samples after a style change.
};
} // namespace openosc::plot
