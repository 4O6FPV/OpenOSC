#include "openosc/ui/scope/controls.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/scope/plugin_choice.hpp"
#include "openosc/ui/scope/view_zoom.hpp"
#include "openosc/ui/scope/format.hpp"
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
#if defined(OPENOSC_LITE)
    case PeakHold: case Visible: case Invert: case TimeCursors: case VoltageCursors: case PairedCursors:
    case SquareGrid: case GeneratorDetails: return Kind::Toggle;
#else
    case PeakHold: case Glow: case Visible: case Invert: case TimeCursors: case VoltageCursors: case PairedCursors:
    case FftDc: case FftFullRate: case SquareGrid: case GeneratorDetails: case FilterDetails: return Kind::Toggle;
#endif
    case Pan: case Gain: case Position: case CursorAX: case CursorBX: case CursorAY: case CursorBY: case CounterPpm: return Kind::Number;
#if defined(OPENOSC_LITE)
    case CenterTrigger: case Clear: case ResetPan: return Kind::Action;
#else
    case CenterTrigger: case Reference: case Clear: case ResetPan: return Kind::Action;
#endif
    default: return Kind::Choice;
    }
}
TextId Controls::nameId(unsigned row) const {
    const bool spectrum = options.mode == Mode::Spectrum;
    using T = TextId;
    switch (row) {
    case Section: return T::ControlsSection;
    case GeneratorDetails: return T::ControlsGeneratorDetails;
#if !defined(OPENOSC_LITE)
    case FilterDetails: return T::ControlsFilterDetails;
#endif
    case Channel: return T::Channel;
    case View: return T::ControlsView;
    case TraceStyle: return T::ScopeTraceStyle;
    case GridStyle: return T::ControlsGrid;
    case GridBrightness: return T::ControlsGridBrightness;
    case SquareGrid: return T::ControlsSquareGrid;
    case TriggerLines: return T::ControlsTriggerLines;
    case DelayReadout: return T::ControlsDelayLabel;
    case Persistence: return T::ControlsPersistence;
    case Average: return T::ControlsAverage;
    case PeakHold: return T::ControlsPeakHold;
#if !defined(OPENOSC_LITE)
    case Glow: return T::ControlsGlow;
#endif
    case Zoom: return T::ControlsZoom;
    case Pan: return T::ControlsPan;
    case CenterTrigger: return T::TriggerCenter;
    case ResetPan: return T::AnalyzeResetPan;
    case PairedCursors: return T::ControlsPairedCursors;
    case TimeCursors: return spectrum ? T::ControlsFrequencyCursors : T::ControlsTimeCursors;
    case VoltageCursors: return spectrum ? T::ControlsLevelCursors : T::ControlsVoltageCursors;
    case CursorAX: return spectrum ? T::ControlsCursorAFrequency : T::ControlsCursorATime;
    case CursorBX: return spectrum ? T::ControlsCursorBFrequency : T::ControlsCursorBTime;
    case CursorAY: return T::ControlsCursorALevel;
    case CursorBY: return T::ControlsCursorBLevel;
    case MathCoupling: return T::ControlsMathCoupling;
#if !defined(OPENOSC_LITE)
    case MathInput: return T::ControlsMathInput;
    case MathCutoff: return T::ControlsMathCutoff;
    case MathPoints: return T::ControlsMathPoints;
#endif
    case Clear: return T::ControlsClear;
    case SampleReduction: return T::ControlsSamples;
    case TraceInterpolation: return T::ControlsInterpolation;
#if !defined(OPENOSC_LITE)
    case FftSource: return T::ControlsFftSource;
    case FftWindow: return T::ControlsFftWindow;
    case FftScale: return T::ControlsFftScale;
    case FftDc: return T::ControlsFftRemoveDc;
    case FftFullRate: return T::ControlsFftFullRate;
    case FftAverages: return T::ControlsFftAverages;
    case FftThd: return T::ControlsFftThd;
#endif
    case CounterSource: return T::ControlsCounterSource;
    case CounterAverage: return T::ControlsCounterAverage;
    case CounterDecimals: return T::ControlsCounterDecimals;
    case CounterPpm: return T::ControlsClockCorrection;
    case CounterEstimate: return T::ControlsNoEdges;
#if !defined(OPENOSC_LITE)
    case EyeChannel: return T::EyeData;
    case EyeClockSource: return T::EyeClock;
    case EyeBitRate: return T::EyeBitRate;
    case EyeThreshold: return T::EyeThreshold;
    case EyeWindow: return T::EyeWindow;
    case EyeMask: return T::EyeMask;
    case EyeFrame: return T::EyeFrame;
    case EyeHistory: return T::ControlsHistory;
#endif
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
#if !defined(OPENOSC_LITE)
    case Reference: i18n::format<TextId::ControlsCaptureReference>(text, capacity, channelNumber); break;
#endif
    case CounterTimed: i18n::format<TextId::ControlsBelow5khz>(text, capacity, i18n::Integer(long(view.number(0)))); break; // CH1's input (TIM2).
    default: i18n::copy(text, capacity, nameId(row)); break;
    }
}
unsigned Controls::choices(unsigned row) const {
    switch (row) {
    case Section: return unsigned(Group::Count);
    case Channel: case TriggerLines: case CounterEstimate: case CounterTimed: case MathCoupling: return 2;
#if defined(OPENOSC_LITE)
    case View: return unsigned(Mode::XY) + 1;
#else
    case FftScale: return scope::SpectrumScales;
    case FftThd: return 1 + scope::SpectrumDistortions; // Off, then each readout.
    case FftSource: return 1U + enabled[0] + enabled[1];
    case View: return unsigned(Mode::Eye) + 1;
    case EyeChannel: return 2;
    case EyeClockSource: return unsigned(EyeClock::Count);
    case EyeBitRate: return EyeOptions::RateCount;
    case EyeThreshold: return EyeOptions::ThresholdCount;
    case EyeWindow: return EyeOptions::MaximumWindow;
    case EyeMask: return unsigned(plot::EyeMask::Count);
    case EyeFrame: return EyeOptions::MaximumFrameBits - EyeOptions::MinimumFrameBits + 1;
    case EyeHistory: return EyeOptions::Histories;
#endif
    case DelayReadout: return unsigned(DelayLabel::Count);
#if defined(OPENOSC_LITE)
    case GridStyle: case Average: return 4;
    case MathTrace: return unsigned(Math::Divide) + 1;
#else
    case GridStyle: case Average: case FftWindow: case FftAverages: return 4;
    case MathTrace: return unsigned(Math::Count) + (PluginChoice::curve() ? 1 : 0); // Last, so that the operations keep their indices.
    case MathInput: return 2;
    case MathCutoff: return MathFilter::CutoffCount;
    case MathPoints: return MathFilter::PointsCount;
#endif
    case TraceStyle: case TraceInterpolation: case SampleReduction: case CounterSource: case CounterAverage: return 3;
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
    case TriggerLines: return o.triggerLinesOnFocus;
    case DelayReadout: return unsigned(o.delayLabel);
    case Persistence: return indexOf(o.persistenceMs, Persistences);
    case Average: return indexOf(o.averaging, Averages);
    case Zoom: return o.zoomOut > 1 ? choices(row) : indexOf(o.zoom, Zooms); // Below 1x: none of the list.
    case MathTrace: return unsigned(PluginChoice::takesMath(o) ? Math::Count : o.math);
#if !defined(OPENOSC_LITE)
    case MathInput: return o.mathInput & 1U;
    case MathCutoff: return o.mathCutoff();
    case MathPoints: return o.mathPoints();
#endif
    case MathCoupling: return o.mathView.removeDc;
    case SampleReduction: return unsigned(o.reduction);
    case TraceInterpolation: return unsigned(o.interpolation);
#if !defined(OPENOSC_LITE)
    case FftSource:
        if (!o.showsSpectrum() || (!enabled[0] && !enabled[1])) return 0;
        return enabled[0] && enabled[1] ? view.number(o.spectrum.channel) : 1;
    case FftWindow: return unsigned(o.spectrum.window);
    case FftScale: return unsigned(o.spectrum.scale);
#endif
    case GeneratorDetails: return o.showGeneratorDetails;
#if !defined(OPENOSC_LITE)
    case FilterDetails: return filters.details();
#endif
    case PeakHold: return o.peakHold;
#if !defined(OPENOSC_LITE)
    case Glow: return o.glow;
#endif
    case Visible: return c.visible;
    case Invert: return c.invert;
    case PairedCursors: return o.cursors.paired;
    case TimeCursors: return o.cursors.time;
    case VoltageCursors: return o.cursors.voltage;
#if !defined(OPENOSC_LITE)
    case FftDc: return o.spectrum.removeDc;
    case FftFullRate: return o.spectrum.fullRate;
    case FftAverages: return indexOf(o.spectrum.averages, Averages);
    case FftThd: return o.spectrum.thd ? 1 + o.spectrum.distortion : 0;
#endif
    case CounterSource: return o.counter.source;
    case CounterAverage: return o.counter.average == 1 ? 0 : o.counter.average == 3 ? 1 : 2;
    case CounterEstimate: return o.counter.estimate;
    case CounterTimed: return o.counter.timed;
    case CounterDecimals: return o.counter.decimals ? 1 + o.counter.decimals - CounterOptions::MinimumDecimals : 0;
#if !defined(OPENOSC_LITE)
    case EyeChannel: return view.number(o.eye().channel) - 1; // By its on-screen number.
    case EyeClockSource: return unsigned(o.eye().clock);
    case EyeBitRate: return EyeOptions::rateIndex(o.eye().bitRate);
    case EyeThreshold: return EyeOptions::thresholdIndex(o.eye().threshold);
    case EyeWindow: return o.eye().window - 1U;
    case EyeMask: return unsigned(o.eye().mask);
    case EyeFrame: return o.eye().frameBits - unsigned(EyeOptions::MinimumFrameBits);
    case EyeHistory: return o.eye().history;
#endif
    default: return 0;
    }
}
void Controls::choiceName(unsigned row, unsigned i, char *text, size_t capacity) const {
    using T = TextId;
#if defined(OPENOSC_LITE)
    static constexpr const char *views[] = {"Y-T", "X-Y"}, *averaged[] = {"1", "3", "10"}; // The same in every language.
#else
    static constexpr const char *views[] = {"Y-T", "X-Y", "FFT", "Y-T+FFT"}, *windows[] = {"Rectangular", "Hann", "Hamming", "Blackman"},
        *averaged[] = {"1", "3", "10"}; // Modes, the windows' own names and counts: the same in every language.
#endif
    static constexpr T styles[] = {T::ControlsVectors, T::ControlsPoints, T::ControlsEnvelope},
        triggerLines[] = {T::AlwaysOn, T::ControlsOnlyF3},
        delayLabels[] = {T::Off, T::Auto, T::AlwaysOn},
        grids[] = {T::ControlsGridFull, T::ControlsGridMajor, T::ControlsGridAxes, T::ControlsGridNone},
        reductions[] = {T::ControlsPeak, T::ControlsHdMean, T::ControlsAutoReduction},
        interpolations[] = {T::ControlsLinear, T::ControlsSinc, T::ControlsSpline},
#if defined(OPENOSC_LITE)
        estimates[] = {T::ControlsNoSignal, T::ControlsTraceFrequency},
#else
        scales[] = {T::ControlsLinear, T::ControlsDbfs, T::ControlsDbv, T::ControlsDbu}, estimates[] = {T::ControlsNoSignal, T::ControlsTraceFrequency},
#endif
        timings[] = {T::ControlsGate, T::ControlsTimedEdges};
    const auto pick = [&](const char *const *names, unsigned n) { std::snprintf(text, capacity, "%s", i < n ? names[i] : ""); };
    const auto take = [&](const T *names, unsigned n) { i18n::copy(text, capacity, i < n ? names[i] : T::Count); };
    switch (row) {
    case Section: i18n::copy(text, capacity, groupId(i)); break;
    case Channel: std::snprintf(text, capacity, "CH%u", view.number(i)); break;
#if !defined(OPENOSC_LITE)
    case FftSource:
        if (i && i < choices(row)) std::snprintf(text, capacity, "CH%u", view.number(fftInput(i)));
        else i18n::copy(text, capacity, i ? T::Count : T::Off);
        break;
#endif
    case CounterSource: // Off, then each input by its on-screen number.
        if (i == 1 || i == 2) std::snprintf(text, capacity, "CH%u", view.number(i - 1));
        else i18n::copy(text, capacity, i ? T::Count : T::Off);
        break;
#if defined(OPENOSC_LITE)
    case View: pick(views, 2); break;
#else
    case View: // The waterfall's and the eye's names are translated: the older views keep theirs in every language.
        if (i == unsigned(Mode::Waterfall)) i18n::copy(text, capacity, T::ControlsWaterfall);
        else if (i == unsigned(Mode::Eye)) i18n::copy(text, capacity, T::ControlsEye);
        else pick(views, 4);
        break;
    case EyeChannel: std::snprintf(text, capacity, "CH%u", i + 1); break; // On-screen numbers.
    case EyeClockSource: { // The clock modes name the other input by its on-screen number.
        const i18n::Integer other{long(view.number(options.eye().channel ^ 1U))};
        if (i == unsigned(EyeClock::Recovered)) i18n::copy(text, capacity, T::EyeRecovered);
        else if (i == unsigned(EyeClock::Uart)) std::snprintf(text, capacity, "UART");
        else if (i == unsigned(EyeClock::Rising)) i18n::format<T::EyeClockRising>(text, capacity, other);
        else if (i == unsigned(EyeClock::Falling)) i18n::format<T::EyeClockFalling>(text, capacity, other);
        else if (i == unsigned(EyeClock::Both)) i18n::format<T::EyeClockBoth>(text, capacity, other);
        else if (capacity) text[0] = 0;
        break;
    }
    case EyeBitRate: {
        const uint32_t rate = i < EyeOptions::RateCount ? EyeOptions::Rates[i] : options.eye().bitRate;
        if (!rate) i18n::copy(text, capacity, T::Auto);
        else Format::quantity(double(rate), "b/s", text, capacity, 5);
        break;
    }
    case EyeThreshold:
        if (i && i < EyeOptions::ThresholdCount) std::snprintf(text, capacity, "%u %%", EyeOptions::Thresholds[i]);
        else i18n::copy(text, capacity, i ? T::Count : T::Auto);
        break;
    case EyeWindow: std::snprintf(text, capacity, "%u UI", i + 1); break;
    case EyeMask: {
        static constexpr T masks[] = {T::Off, T::EyeMaskSmall, T::EyeMaskMedium, T::EyeMaskLarge};
        take(masks, 4);
        break;
    }
    case EyeFrame:
        i18n::format<T::EyeFrameBits>(text, capacity, i18n::Integer(long(i + EyeOptions::MinimumFrameBits)));
        break;
    case EyeHistory:
        if (i == 0) i18n::copy(text, capacity, T::ControlsInfinite);
        else std::snprintf(text, capacity, "%u s", EyeOptions::halfLifeMs(uint8_t(i)) / 1000U);
        break;
#endif
    case TraceStyle: take(styles, 3); break;
    case GridStyle: take(grids, 4); break;
    case TriggerLines: take(triggerLines, 2); break;
    case DelayReadout: take(delayLabels, choices(row)); break;
    case MathTrace: { // CH1 op CH2 by input, each named by its on-screen number; the one-input operations by name.
        static constexpr const char *signs[] = {"", "+", "-", "\xc3\x97", "\xc3\xb7"}; // + - × ÷
#if defined(OPENOSC_LITE)
        if (i >= 1 && i <= 4) std::snprintf(text, capacity, "CH%u%sCH%u", view.number(0), signs[i], view.number(1));
#else
        static constexpr T single[] = {T::ControlsMathIntegral, T::ControlsMathDerivative, T::ControlsMathLowPass, T::ControlsMathHighPass,
                                       T::ControlsMathNotch50, T::ControlsMathNotch60, T::ControlsMathAverage};
        if (i >= 1 && i <= 4) std::snprintf(text, capacity, "CH%u%sCH%u", view.number(0), signs[i], view.number(1));
        else if (i >= unsigned(Math::Integral) && i < unsigned(Math::Count)) i18n::copy(text, capacity, single[i - unsigned(Math::Integral)]);
        else if (const char *plugin = PluginChoice::curve(); plugin && i == unsigned(Math::Count)) std::snprintf(text, capacity, "%s", plugin);
#endif
        else i18n::copy(text, capacity, i ? T::Count : T::Off);
        break;
    }
#if !defined(OPENOSC_LITE)
    case MathInput: std::snprintf(text, capacity, "CH%u", view.number(i & 1U)); break;
    case MathCutoff: {
        const uint32_t hz = i < MathFilter::CutoffCount ? MathFilter::CutoffsHz[i] : 0;
        if (hz >= 1000000) std::snprintf(text, capacity, "%lu MHz", static_cast<unsigned long>(hz / 1000000));
        else if (hz >= 1000) std::snprintf(text, capacity, "%lu kHz", static_cast<unsigned long>(hz / 1000));
        else std::snprintf(text, capacity, "%lu Hz", static_cast<unsigned long>(hz));
        break;
    }
    case MathPoints: std::snprintf(text, capacity, "%u", i < MathFilter::PointsCount ? unsigned(MathFilter::Points[i]) : 0U); break;
#endif
    case SampleReduction: take(reductions, 3); break;
    case MathCoupling: if (i) i18n::copy(text, capacity, T::ControlsRemoveDc); else std::snprintf(text, capacity, "DC"); break;
    case TraceInterpolation: take(interpolations, 3); break;
#if !defined(OPENOSC_LITE)
    case FftWindow: pick(windows, 4); break;
    case FftScale: take(scales, scope::SpectrumScales); break;
    case FftThd: { // Off, then the readouts by their standard names.
        static constexpr const char *readouts[] = {"THD", "THD+N", "SINAD"};
        if (i) std::snprintf(text, capacity, "%s", i <= scope::SpectrumDistortions ? readouts[i - 1] : "");
        else i18n::copy(text, capacity, T::Off);
        break;
    }
#endif
    case CounterAverage: pick(averaged, 3); break;
    case CounterDecimals: // Auto, then the digit counts.
        if (i) std::snprintf(text, capacity, "%u", i - 1 + CounterOptions::MinimumDecimals);
        else i18n::copy(text, capacity, T::Auto);
        break;
    case CounterEstimate: take(estimates, 2); break;
    case CounterTimed: take(timings, 2); break;
    case Persistence: {
#if !defined(OPENOSC_LITE)
        const auto autoDensity = [](const ChannelOptions &channel) {
            return channel.graded() && !channel.phosphor() && !channel.hasDensityDuration();
        };
#endif
        if (i < choices(row) && Persistences[i] == InfinitePersistence) i18n::copy(text, capacity, T::ControlsInfinite);
#if !defined(OPENOSC_LITE)
        // A graded channel (GitHub #85) keeps its density for the persistence, or this with none.
        else if (i == 0 && options.graded() && (autoDensity(options.channels[0]) || autoDensity(options.channels[1])))
            i18n::format<T::ControlsOffDensity>(text, capacity, i18n::Integer(long(Options::DensityHistoryMs / 1000U)));
#endif
        else std::snprintf(text, capacity, "%u ms", i < choices(row) ? Persistences[i] : options.persistenceMs);
        break;
    }
    case Average: std::snprintf(text, capacity, "%u", i < choices(row) ? Averages[i] : options.averaging); break;
#if !defined(OPENOSC_LITE)
    case FftAverages: // Off, then the frame counts.
        if (i && i < choices(row)) std::snprintf(text, capacity, "%u", Averages[i]);
        else i18n::copy(text, capacity, i ? T::Count : T::Off);
        break;
#endif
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
