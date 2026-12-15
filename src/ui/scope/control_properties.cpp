#include "openosc/ui/scope/controls.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/scope/view_zoom.hpp"
#include <algorithm>
#include <cstdio>

namespace openosc::plot {
namespace {
using Kind = ui::PropertyKind;
constexpr uint16_t Persistences[] = {0, 250, 500, 1000, 5000, 10000, InfinitePersistence}, Zooms[] = {1, 2, 4, 8, 16, 32, 64, 128, 256};
constexpr uint8_t Averages[] = {1, 4, 16, 64};
template <class T, size_t N> unsigned indexOf(T value, const T (&choices)[N]) {
    for (unsigned i = 0; i < N; ++i) if (choices[i] == value) return i;
    return N;
}
}
Kind Controls::kind(unsigned row) const {
    switch (row) {
    case PeakHold: case Glow: case Visible: case Invert: case TimeCursors: case VoltageCursors:
    case FftDc: case FftFullRate: case FftThd: case SquareGrid: return Kind::Toggle;
    case Pan: case Gain: case Position: case CursorAX: case CursorBX: case CursorAY: case CursorBY: case CounterPpm: return Kind::Number;
    case CenterTrigger: case Reference: case Clear: case ResetPan: return Kind::Action;
    default: return Kind::Choice;
    }
}
TextId Controls::nameId(unsigned row) const {
    const bool spectrum = options.mode == Mode::Spectrum;
    using T = TextId;
    switch (row) {
    case Section: return T::ControlsSection;
    case Channel: return T::Channel;
    case View: return T::ControlsView;
    case TraceStyle: return T::ScopeTraceStyle;
    case GridStyle: return T::ControlsGrid;
    case GridBrightness: return T::ControlsGridBrightness;
    case SquareGrid: return T::ControlsSquareGrid;
    case Persistence: return T::ControlsPersistence;
    case Average: return T::ControlsAverage;
    case PeakHold: return T::ControlsPeakHold;
    case Glow: return T::ControlsGlow;
    case Zoom: return T::ControlsZoom;
    case Pan: return T::ControlsPan;
    case CenterTrigger: return T::TriggerCenter;
    case ResetPan: return T::AnalyzeResetPan;
    case TimeCursors: return spectrum ? T::ControlsFrequencyCursors : T::ControlsTimeCursors;
    case VoltageCursors: return spectrum ? T::ControlsLevelCursors : T::ControlsVoltageCursors;
    case CursorAX: return spectrum ? T::ControlsCursorAFrequency : T::ControlsCursorATime;
    case CursorBX: return spectrum ? T::ControlsCursorBFrequency : T::ControlsCursorBTime;
    case CursorAY: return T::ControlsCursorALevel;
    case CursorBY: return T::ControlsCursorBLevel;
    case MathCoupling: return T::ControlsMathCoupling;
    case Clear: return T::ControlsClear;
    case SampleReduction: return T::ControlsSamples;
    case TraceInterpolation: return T::ControlsInterpolation;
    case FftSource: return T::ControlsFftSource;
    case FftWindow: return T::ControlsFftWindow;
    case FftScale: return T::ControlsFftScale;
    case FftDc: return T::ControlsFftRemoveDc;
    case FftFullRate: return T::ControlsFftFullRate;
    case FftAverages: return T::ControlsFftAverages;
    case FftThd: return T::ControlsFftThd;
    case CounterSource: return T::ControlsCounterSource;
    case CounterAverage: return T::ControlsCounterAverage;
    case CounterDecimals: return T::ControlsCounterDecimals;
    case CounterPpm: return T::ControlsClockCorrection;
    case CounterEstimate: return T::ControlsNoEdges;
    default: return T::Count; // MATH and the channel's rows: name().
    }
}
void Controls::name(unsigned row, char *text, size_t capacity) const {
    const i18n::Integer channelNumber{long(view.number(channel))};
    switch (row) {
    case Visible: i18n::format<TextId::ControlsVisible>(text, capacity, channelNumber); break;
    case Invert: i18n::format<TextId::ControlsInvert>(text, capacity, channelNumber); break;
    case Gain: i18n::format<TextId::ControlsDigitalGain>(text, capacity, channelNumber); break;
    case Position: i18n::format<TextId::ControlsDigitalOffset>(text, capacity, channelNumber); break;
    case MathTrace: std::snprintf(text, capacity, "MATH"); break;
    case Reference: i18n::format<TextId::ControlsCaptureReference>(text, capacity, channelNumber); break;
    case CounterTimed: i18n::format<TextId::ControlsBelow5khz>(text, capacity, i18n::Integer(long(view.number(0)))); break; // CH1's input (TIM2).
    default: i18n::copy(text, capacity, nameId(row)); break;
    }
}
unsigned Controls::choices(unsigned row) const {
    switch (row) {
    case Section: return unsigned(Group::Count);
    case Channel: case FftScale: case CounterEstimate: case CounterTimed: case MathCoupling: return 2;
    case FftSource: return 1U + enabled[0] + enabled[1];
    case View: return unsigned(Mode::Waterfall) + 1;
    case GridStyle: case Average: case FftWindow: case FftAverages: return 4;
    case TraceStyle: case MathTrace: case TraceInterpolation: case SampleReduction: case CounterSource: case CounterAverage: return 3;
    case CounterDecimals: return 1 + CounterOptions::MaximumDecimals - CounterOptions::MinimumDecimals + 1; // Auto, 2..6.
    case Persistence: return sizeof Persistences / sizeof *Persistences;
    case GridBrightness: return Brightness::choices(Brightness::LowestGrid);
    case Zoom: return sizeof Zooms / sizeof *Zooms;
    default: return kind(row) == Kind::Toggle ? 2 : 0;
    }
}
unsigned Controls::choice(unsigned row) const {
    const auto &o = options;
    const auto &c = o.channels[channel];
    switch (row) {
    case Section: return unsigned(group);
    case Channel: return channel;
    case View: return unsigned(o.mode);
    case TraceStyle: return unsigned(o.style);
    case GridStyle: return unsigned(o.grid);
    case GridBrightness: return Brightness::choice(o.gridBrightness, Brightness::LowestGrid);
    case SquareGrid: return o.squareGrid;
    case Persistence: return indexOf(o.persistenceMs, Persistences);
    case Average: return indexOf(o.averaging, Averages);
    case Zoom: return o.zoomOut > 1 ? choices(row) : indexOf(o.zoom, Zooms); // Below 1x: none of the list.
    case MathTrace: return unsigned(o.math);
    case MathCoupling: return o.mathView.removeDc;
    case SampleReduction: return unsigned(o.reduction);
    case TraceInterpolation: return unsigned(o.interpolation);
    case FftSource:
        if (!o.showsSpectrum() || (!enabled[0] && !enabled[1])) return 0;
        return enabled[0] && enabled[1] ? view.number(o.spectrum.channel) : 1;
    case FftWindow: return unsigned(o.spectrum.window);
    case FftScale: return unsigned(o.spectrum.scale);
    case PeakHold: return o.peakHold;
    case Glow: return o.glow;
    case Visible: return c.visible;
    case Invert: return c.invert;
    case TimeCursors: return o.cursors.time;
    case VoltageCursors: return o.cursors.voltage;
    case FftDc: return o.spectrum.removeDc;
    case FftFullRate: return o.spectrum.fullRate;
    case FftAverages: return indexOf(o.spectrum.averages, Averages);
    case FftThd: return o.spectrum.thd;
    case CounterSource: return o.counter.source;
    case CounterAverage: return o.counter.average == 1 ? 0 : o.counter.average == 3 ? 1 : 2;
    case CounterEstimate: return o.counter.estimate;
    case CounterTimed: return o.counter.timed;
    case CounterDecimals: return o.counter.decimals ? 1 + o.counter.decimals - CounterOptions::MinimumDecimals : 0;
    default: return 0;
    }
}
void Controls::choiceName(unsigned row, unsigned i, char *text, size_t capacity) const {
    using T = TextId;
    static constexpr const char *views[] = {"Y-T", "X-Y", "FFT", "Y-T+FFT"}, *windows[] = {"Rectangular", "Hann", "Hamming", "Blackman"},
        *averaged[] = {"1", "3", "10"}; // Modes, the windows' own names and counts: the same in every language.
    static constexpr T styles[] = {T::ControlsVectors, T::ControlsPoints, T::ControlsEnvelope},
        grids[] = {T::ControlsGridFull, T::ControlsGridMajor, T::ControlsGridAxes, T::ControlsGridNone},
        reductions[] = {T::ControlsPeak, T::ControlsHdMean, T::ControlsAutoReduction},
        interpolations[] = {T::ControlsLinear, T::ControlsSinc, T::ControlsSpline},
        scales[] = {T::ControlsLinear, T::ControlsDbfs}, estimates[] = {T::ControlsNoSignal, T::ControlsTraceFrequency},
        timings[] = {T::ControlsGate, T::ControlsTimedEdges};
    const auto pick = [&](const char *const *names, unsigned n) { std::snprintf(text, capacity, "%s", i < n ? names[i] : ""); };
    const auto take = [&](const T *names, unsigned n) { i18n::copy(text, capacity, i < n ? names[i] : T::Count); };
    switch (row) {
    case Section: i18n::copy(text, capacity, groupId(i)); break;
    case Channel: std::snprintf(text, capacity, "CH%u", view.number(i)); break;
    case FftSource:
        if (i && i < choices(row)) std::snprintf(text, capacity, "CH%u", view.number(fftInput(i)));
        else i18n::copy(text, capacity, i ? T::Count : T::Off);
        break;
    case CounterSource: // Off, then each input by its on-screen number.
        if (i == 1 || i == 2) std::snprintf(text, capacity, "CH%u", view.number(i - 1));
        else i18n::copy(text, capacity, i ? T::Count : T::Off);
        break;
    case View: // The waterfall's name is translated: the older views keep theirs in every language.
        if (i == unsigned(Mode::Waterfall)) i18n::copy(text, capacity, T::ControlsWaterfall);
        else pick(views, 4);
        break;
    case TraceStyle: take(styles, 3); break;
    case GridStyle: take(grids, 4); break;
    case MathTrace: // CH1 op CH2 by input, each named by its on-screen number.
        if (i == 1 || i == 2) std::snprintf(text, capacity, "CH%u%cCH%u", view.number(0), i == 1 ? '+' : '-', view.number(1));
        else i18n::copy(text, capacity, i ? T::Count : T::Off);
        break;
    case SampleReduction: take(reductions, 3); break;
    case MathCoupling: if (i) i18n::copy(text, capacity, T::ControlsRemoveDc); else std::snprintf(text, capacity, "DC"); break;
    case TraceInterpolation: take(interpolations, 3); break;
    case FftWindow: pick(windows, 4); break;
    case FftScale: take(scales, 2); break;
    case CounterAverage: pick(averaged, 3); break;
    case CounterDecimals: // Auto, then the digit counts.
        if (i) std::snprintf(text, capacity, "%u", i - 1 + CounterOptions::MinimumDecimals);
        else i18n::copy(text, capacity, T::Auto);
        break;
    case CounterEstimate: take(estimates, 2); break;
    case CounterTimed: take(timings, 2); break;
    case Persistence: {
        const auto autoDensity = [](const ChannelOptions &channel) {
            return channel.graded() && !channel.phosphor() && !channel.hasDensityDuration();
        };
        if (i < choices(row) && Persistences[i] == InfinitePersistence) i18n::copy(text, capacity, T::ControlsInfinite);
        // A graded channel (GitHub #85) keeps its density for the persistence, or this with none.
        else if (i == 0 && options.graded() && (autoDensity(options.channels[0]) || autoDensity(options.channels[1])))
            i18n::format<T::ControlsOffDensity>(text, capacity, i18n::Integer(long(Options::DensityHistoryMs / 1000U)));
        else std::snprintf(text, capacity, "%u ms", i < choices(row) ? Persistences[i] : options.persistenceMs);
        break;
    }
    case Average: std::snprintf(text, capacity, "%u", i < choices(row) ? Averages[i] : options.averaging); break;
    case FftAverages: // Off, then the frame counts.
        if (i && i < choices(row)) std::snprintf(text, capacity, "%u", Averages[i]);
        else i18n::copy(text, capacity, i ? T::Count : T::Off);
        break;
    case GridBrightness: // A value between the steps (choices()) as it is.
        std::snprintf(text, capacity, "%u%%", i < choices(row) ? Brightness::percent(i, Brightness::LowestGrid) : options.gridBrightness);
        break;
    case Zoom:
        if (i < choices(row)) std::snprintf(text, capacity, "%ux", Zooms[i]);
        else ViewZoom::factor(options, text, capacity); // Zoom & Pan's own factor (below 1x).
        break;
    default:
        if (kind(row) == Kind::Toggle) i18n::copy(text, capacity, i ? T::On : T::Off);
        else if (capacity) text[0] = 0;
        break;
    }
}
bool Controls::channelValue(const ChannelOptions &channel, unsigned row, char *text, size_t capacity) {
    if (row == Gain) std::snprintf(text, capacity, "%u%%", channel.gainPercent);
    else if (row == Position) std::snprintf(text, capacity, "%d/1000", channel.positionPermille - 500);
    else return false;
    return true;
}
void Controls::value(unsigned row, char *text, size_t capacity) const {
    const auto &o = options;
    const auto &cursor = o.cursors;
    switch (row) {
    case Pan:
        std::snprintf(text, capacity, "%ld/1000", long(number(row)));
        break;
    case Gain: case Position: channelValue(o.channels[channel], row, text, capacity); break;
    case CursorAX: std::snprintf(text, capacity, "%u/1000", cursor.xA); break;
    case CursorBX: std::snprintf(text, capacity, "%u/1000", cursor.xB); break;
    case CursorAY: std::snprintf(text, capacity, "%u/1000", cursor.yA); break;
    case CursorBY: std::snprintf(text, capacity, "%u/1000", cursor.yB); break;
    case CounterPpm: std::snprintf(text, capacity, "%+d ppm", o.counter.ppm); break;
    default:
        if (kind(row) == Kind::Choice || kind(row) == Kind::Toggle) choiceName(row, choice(row), text, capacity);
        else if (capacity) text[0] = 0;
        break;
    }
}
int32_t Controls::number(unsigned row) const {
    const auto &cursor = options.cursors;
    switch (row) {
    case Pan: return (options.panPpb + (options.panPpb < 0 ? -PpbPerPermille / 2 : PpbPerPermille / 2)) / PpbPerPermille;
    case Gain: return options.channels[channel].gainPercent;
    case Position: return options.channels[channel].positionPermille;
    case CursorAX: return cursor.xA;
    case CursorBX: return cursor.xB;
    case CursorAY: return cursor.yA;
    case CursorBY: return cursor.yB;
    case CounterPpm: return options.counter.ppm;
    default: return 0;
    }
}
void Controls::setNumber(unsigned row, int32_t value) {
    auto &cursor = options.cursors;
    switch (row) {
    case Pan: options.panPpb = std::clamp(value, int32_t(-1000), int32_t(1000)) * PpbPerPermille; break;
    case Gain: options.channels[channel].gainPercent = uint16_t(value); break;
    case Position: options.channels[channel].positionPermille = int16_t(value); break;
    case CursorAX: cursor.xA = uint16_t(value); break;
    case CursorBX: cursor.xB = uint16_t(value); break;
    case CursorAY: cursor.yA = uint16_t(value); break;
    case CursorBY: cursor.yB = uint16_t(value); break;
    case CounterPpm: options.counter.ppm = int16_t(std::clamp<int32_t>(value, -1000, 1000)); break;
    default: break;
    }
}
} // namespace openosc::plot
