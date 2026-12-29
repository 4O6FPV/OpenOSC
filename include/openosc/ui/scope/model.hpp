#pragma once
#if !defined(OPENOSC_LITE)
#include "openosc/acquisition/spectrum_thd.hpp"
#endif
#include <array>
#include "openosc/ui/scope/adaptive_choice.hpp"
#include "openosc/ui/scope/viewport.hpp"
#include "openosc/ui/scope/column_map.hpp"
#include "openosc/ui/scope/row_map.hpp"
#include "openosc/ui/scope/persistence.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/ui/scope/waterfall.hpp"
#include "openosc/ui/scope/eye.hpp"
#endif
#include "openosc/acquisition/analysis.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/ui/scope/channel_filter.hpp"
#endif

namespace openosc::plot {
class Source;
class ColumnCache;
#if !defined(OPENOSC_LITE)
class Phosphor;
#endif
// The screen's compact view of a time projection, for the fast readouts. Extrema are exact over
// every record point the window covers; the series holds one record sample per display column
// (its first point), or every point when the window shows fewer points than columns.
struct ScreenSeries {
    int8_t codes[2][MaximumWidth]; // ADC codes are signed 8-bit; the arena shares AXI with this.
    // With one sample per column, the span of that column's own envelope (high - low of all its
    // record points); `aggregated` is false when the series holds every point instead.
    uint8_t spans[2][MaximumWidth];
    bool aggregated = false;
    unsigned count[2]{};
    int16_t minimum[2]{}, maximum[2]{};
    // The robust levels (BandEstimate): units are the columns' envelopes, or the points when the
    // series holds every point; one or two spiking units set no level.
    scope::SignalBand band[2];
    uint32_t first = 0, last = 0; // Record indices [first, last) the window covers.
    double samplesPerSecond = 0;  // Of the series: the record rate divided by points per column.
    uint32_t sequence = 0, projection = 0;
    bool valid[2]{};
};
struct Storage {
#if defined(OPENOSC_LITE)
    Trace traces[3], peaks[2];
#else
    Trace traces[3], reference, peaks[2], fft;
#endif
    ScreenSeries screen;
    Point xy[MaximumXYPoints];
    int32_t averages[3][MaximumWidth];
    bool averageValid[3][MaximumWidth];
    DrawnWindow drawn; // Of `traces`. Here: the application's Model has no stack to spare for it.
    Persistence persistence;
};
struct CursorReadout {
    double deltaSeconds = 0, reciprocalHz = 0, deltaCodes = 0, deltaVolts = 0;
    bool timeValid = false, reciprocalValid = false, codesValid = false, voltsValid = false;
    double deltaFrequencyHz=0;
    bool frequencyValid=false;
    double deltaDecibels=0;
    bool decibelsValid=false;
    // Each line's own value, valid with its difference, which is B - A of these. A and B: seconds from
    // DrawnWindow::zeroQ16 (frequencyValid: hertz). a and b: in levelUnit, dBFS, dBV, dBu, V, Vpk or cnt.
    double lineA = 0, lineB = 0, levelA = 0, levelB = 0;
    const char *levelUnit = "cnt";
};
struct Statistics {
    uint32_t frames = 0, projections = 0, sourceReads = 0, columns = 0, drawBatches = 0, fftCalculations = 0;
};
class Model {
public:
#if defined(OPENOSC_LITE)
    explicit Model(Storage &storage) : storage_(storage) {}
#else
    Model(Storage &storage, scope::SpectrumStorage &spectrum) : storage_(storage), spectrum_(spectrum) {}
#endif
    void reset();
    bool configure(const Options &options);
    // `cache`: columns reduced ahead for this frame (ColumnCache), or none.
    bool project(const scope::FrameView &frame, unsigned width, unsigned height, uint32_t now,
                 const ColumnCache *cache = nullptr);
    void trigger(scope::Channel channel, double codes); // In this record's codes; may lie off screen.
    // Preview pending channel positions and pretrigger edits on the cached trace.
    // A null next record restores the captured positions.
    bool previewPositions(const scope::FrameMetadata *next, const scope::TriggerSettings *trigger = nullptr);
    // GitHub #777: while no record is shown, the trigger's level and position come from the next capture's
    // settings on a plot of this size. Its first record then puts them in the same place. A null next
    // record, or one that shows no trigger, removes them. True when something changed.
    bool previewTrigger(const scope::FrameMetadata *next, const scope::TriggerSettings *trigger, unsigned width, unsigned height);
#if !defined(OPENOSC_LITE)
    // GitHub #780: the record on show takes the clamp sensitivity of the next capture, also once its samples
    // are gone. The traces, the FFT (dBFS) and their history keep their places, only MATH is computed
    // again. True when it changed: every reading in amperes is another.
    bool followSensitivity(const scope::FrameMetadata &next);
#endif
    int positionOffset(unsigned channel) const { return positionOffsets_[channel]; }
    // Issue #725: a new time/div, pan or zoom whose record's samples are gone (a one-slot capture waiting
    // for its trigger, or Auto before its next record). The window moves at once and the drawn columns
    // move and stretch with it, until a projection replaces them. True when the window changed.
    bool previewWindow();
    // Whether previewWindow can show a change of the window: drawn columns of a finite record's time view.
    bool windowFollows() const {
        return valid_ && options_.timeView() && !metadata_.rolling && storage_.drawn.spanQ16;
    }
    ColumnMap columnMap() const { return {storage_.drawn, viewport_}; }
    // Issue #743: a channel's axis as it is on show, its previewed position included. A change of the V/div,
    // gain or invert whose record's samples are gone applies at once, and rowMap() stretches the drawn
    // columns to it. The one they were projected on: axis().
    Axis shownAxis(unsigned channel) const;
    RowMap rowMap(unsigned channel) const { return {axes_[channel], shownAxis(channel)}; }
    bool cursorLines(const CursorOptions &cursors); // Only the overlay changes: nothing is re-projected.
    // Transient focus only affects guide visibility, never the captured frame or its projection.
    bool triggerFocus(bool focused); // Returns true when the plot needs repainting.
    bool triggerMarkersVisible() const;
    bool triggerLinesEnabled() const { return !options_.triggerLinesOnFocus || triggerFocus_; }
    void cursorFocus(CursorLine line) { cursorFocus_ = line; }
    CursorLine cursorFocus() const { return cursorFocus_; }
    // The selected channel's trace is drawn over the other's (GitHub #81): a view choice, the
    // record, its channels and the projection stay as they are.
    void frontChannel(unsigned channel) { frontChannel_ = channel <= MathView::TraceIndex ? channel : 0; }
    unsigned frontChannel() const { return frontChannel_; }
    std::array<unsigned, 3> traceOrder() const {
        if (frontChannel_ == MathView::TraceIndex) return {0, 1, MathView::TraceIndex};
        return {MathView::TraceIndex, frontChannel_ ^ 1, frontChannel_};
    }
    double mathPerDivision() const { return mathPerDivision_; }
    double mathScaleAtGain(unsigned percent) const;
    unsigned mathScaleStep() const { return mathScaleStep_; }
    const char *mathUnit() const { return mathUnit_; }
    MathIssue mathIssue() const { return mathIssue_; }
#if !defined(OPENOSC_LITE)
    // Channel > Filter (ChannelFilters, Source::prepareFilters): a change re-projects the record and clears
    // the trails. filterState: what the projection on show did with a channel's filter (Off for a hidden
    // channel, before the first projection with it, and in the views that draw no filtered trace).
    // filterIssue: why it was refused.
    bool filters(const ChannelFilters &filters);
    const ChannelFilters &filters() const { return filters_; }
    FilterState filterState(unsigned channel) const {
        if (channel > 1 || (options_.mode != Mode::Time && options_.mode != Mode::SpectrumOverlay)) return FilterState::Off;
        return filterIssues_[channel] != MathIssue::None ? FilterState::Refused
             : filtered_[channel] ? FilterState::Applied : FilterState::Off;
    }
    MathIssue filterIssue(unsigned channel) const { return channel < 2 ? filterIssues_[channel] : MathIssue::None; }
    bool captureReference(unsigned channel);
    void clearReference() { reference_ = false; }
#endif
    void clearHistory();
#if !defined(OPENOSC_LITE)
    // The foreground image replaces the history. Reproject even a held trace when it returns.
    uint8_t *lendHistory(bool enable) {
        dirty_ = true;
        return storage_.persistence.lend(enable);
    }
#endif
    void clear();
    CursorReadout cursors() const;
    const Options &options() const { return options_; }
    const Viewport &viewport() const { return viewport_; }
    const scope::FrameMetadata &metadata() const { return metadata_; }
    const Axis &axis(unsigned channel) const { return axes_[channel <= MathView::TraceIndex ? channel : 0]; }
    const Storage &storage() const { return storage_; }
    const ScreenSeries &screen() const { return storage_.screen; }
    // Whether a trace's columns show an average now (HD, Adaptive's choice, or frame averaging,
    // which overrides Samples) rather than their extremes.
    bool effectiveMean(unsigned trace) const { return trace < 3 && storage_.traces[trace].mean; }
    Statistics &statistics() { return statistics_; }
    const Statistics &statistics() const { return statistics_; }
    bool needsFrame() const { return dirty_; }
    bool hasFrame() const { return valid_; }
#if !defined(OPENOSC_LITE)
    bool hasReference() const { return reference_; }
    int referenceOffset() const { return referenceOffset_; }
#endif
    unsigned xyCount() const { return xyCount_; }
#if !defined(OPENOSC_LITE)
    // The next projection needs the samples themselves when grading is active.
    unsigned phosphorMask() const;
#endif
    bool agePersistence(uint32_t now);
#if defined(OPENOSC_LITE)
    void hold(bool held) { held_ = held; }
    void prepareSingle() { resetAdaptive(); } // A new Single has its own adaptive decision.
#else
    // HOLD (GitHub #85): no record steps or ages a density plane, and the time held ages nothing after.
    void hold(bool held, uint32_t now);
    // A new Single has its own adaptive decision and Phosphor exposure.
    // Colors and Mono still count this acquisition in their history.
    void prepareSingle();
#endif
    // Whether the record has a trigger position to mark: its trigger, or (untriggered: Auto's newest
    // points, an edge Noise reject refused, a forced record) its configured pretrigger point (#65).
    // Before the first record, previewTrigger places it.
    bool triggerPlaced() const { return valid_ ? metadata_.triggered || metadata_.pretriggerKnown : triggerAwaited_; }
    // The trigger's place: the crossing the window is placed by (Viewport::phaseQ16), else its index;
    // untriggered, the record's pretrigger point. A live edit can preview the next position (#687).
    int triggerX() const { return triggerX_; }
    int triggerY() const {
        return shownAxis(unsigned(triggerChannel_)).pixel(int32_t(triggerLevel_ * 256));
    }
    scope::Channel triggerChannel() const { return triggerChannel_; }
    double triggerLevel() const { return triggerLevel_; } // In the shown record's codes (trigger()).
#if !defined(OPENOSC_LITE)
    const scope::SpectrumResult &spectrum() const { return spectrum_.result; }
    // The shown FFT magnitudes in codes, bins 0 .. spectrum().bins - 1 at spectrum().binHz each: the
    // power mean of spectrum().averaged frames (GitHub #335).
    const float *spectrumMagnitudes() const { return spectrum_.amplitude; }
    // A valid FFT of the shown view, calculated for its current options and record: false while a
    // configured change waits for its projection, in a view without the FFT and without a valid result.
    bool spectrumCurrent() const {
        return valid_ && options_.showsSpectrum() && !spectrumDirty_ && spectrum_.result.valid;
    }
    // Counts valid FFT calculations (0: none yet); kept across reset() and clear().
    uint32_t spectrumRevision() const { return spectrumRevision_; }
    // The readout and SCPI share one calculation per FFT. Plain THD skips band integration.
    scope::SpectrumThd spectrumThd() const {
        return options_.spectrum.thd ? measureSpectrumThd(options_.spectrum.readout()!=scope::SpectrumDistortion::Thd)
                                     : scope::SpectrumThd{};
    }
    scope::SpectrumThd measureSpectrumThd(bool withNoise=true) const;
    double spectrumFrequency(unsigned permille) const;
    // The shown FFT trace's column of a bin, between bins too; outside the plot for one off the zoomed span.
    double spectrumColumn(double bin) const { return (bin-firstBin_)/binSpan_*(viewport_.width-1); }
    // The FFT waterfall's rows (GitHub #571) in the persistence bitmap, which that view borrows.
    // Model keeps no state of its own for them (its size is the stack budget's).
    WaterfallHistory waterfall() const { return {storage_.persistence.bytes(), storage_.persistence.byteCount()}; }
    // The waterfall's rows changed since the last call (whole in another view), for the repaint.
    WaterfallHistory::Change takeWaterfallRows();
    // The eye diagram (Mode::Eye, docs/EYE_DIAGRAM.md) in the persistence bitmap, which that view borrows
    // as the waterfall does; Model keeps no state of its own for it.
    EyeHistory eye() const { return {storage_.persistence.bytes(), storage_.persistence.byteCount()}; }
    EyeResult eyeResult() const { return options_.mode == Mode::Eye ? eye().result() : EyeResult{}; }
#endif

private:
    bool showsTrigger(const scope::FrameMetadata &metadata) const; // In this record, with the options in force.
    int64_t triggerPosition() const { // The Q16 record position triggerX marks.
        if (!metadata_.triggered && metadata_.pretriggerKnown) return int64_t(metadata_.pretrigger) * 65536;
        return int64_t(metadata_.triggerIndex) * 65536 - viewport_.phaseQ16;
    }
    void prepareMath(Source &source, const scope::FrameMetadata &metadata);
#if defined(OPENOSC_LITE)
    bool projectTime(const scope::FrameView &frame, bool fresh, uint32_t now, const ColumnCache *cache);
#else
    bool projectTime(const scope::FrameView &frame, bool fresh, uint32_t now, const ColumnCache *cache,
                     Phosphor *light = nullptr);
    bool projectPhosphor(const scope::FrameView &frame, bool fresh, uint32_t now, const ColumnCache *cache);
#endif
    // Reduction::Adaptive: each trace's columns become their averages unless they hold a whole
    // swing or a narrow excursion (excursion: the largest high - low - |last - first| of a column).
    void resetAdaptive() { for (auto &choice : adaptive_) choice.reset(); }
    void adapt(const int32_t (&excursion)[2], bool fresh, uint32_t now);
    // bands: the robust estimate of each channel, from the columns when aggregated; completed here.
    void screenSeries(const scope::FrameView &frame, Source &source, scope::BandEstimate (&bands)[2]);
    bool projectXY(const scope::FrameView &frame);
#if !defined(OPENOSC_LITE)
    // Folds a new record (or the shown one into an empty eye) into the eye diagram.
    bool projectEye(const scope::FrameView &frame, bool fresh, uint32_t now);
    // continuing: a new frame in the shown spectrum's context, which joins its mean (FFT averages).
    bool projectSpectrum(const scope::FrameView &frame, bool recalculate, bool continuing);
#endif
    void accumulate(uint32_t now);
    Storage &storage_;
#if !defined(OPENOSC_LITE)
    scope::SpectrumStorage &spectrum_;
#endif
    Options options_;
    Viewport viewport_;
    Axis axes_[3];
    scope::FrameMetadata metadata_;
    Statistics statistics_;
    unsigned xyCount_ = 0;
    int16_t positionOffsets_[2]{};
#if !defined(OPENOSC_LITE)
    int16_t referenceOffset_ = 0;
#endif
    uint8_t mathScaleStep_ = 0;
    MathIssue mathIssue_ = MathIssue::None;
#if !defined(OPENOSC_LITE)
    ChannelFilters filters_;
    MathIssue filterIssues_[2]{};
    bool filtered_[2]{};
#endif
    const char *mathUnit_ = "V";
    uint8_t projectedDivisions_ = PlotFrame::DefaultVerticalDivisions;
#if !defined(OPENOSC_LITE)
    bool spectrumDirty_ = true;
    bool spectrumRestart_ = true; // The FFT mean starts again with the next transform (GitHub #335).
    uint32_t spectrumRevision_ = 0;
    mutable uint32_t thdRevision_ = 0;
    mutable bool thdWithNoise_ = false;
    mutable scope::SpectrumThd spectrumThd_;
    double firstBin_=0,binSpan_=0;
#endif
    double mathPerDivision_ = 0, mathAtUnity_ = 0;
    scope::Channel triggerChannel_ = scope::Channel::Ch1;
    int16_t triggerX_ = 0; // In the padding before triggerLevel_: Model keeps its size (the stack budget).
    bool triggerAwaited_ = false; // previewTrigger placed the markers. Read only while there is no record.
    double triggerLevel_ = 0;
    CursorLine cursorFocus_ = CursorLine::None;
    bool triggerFocus_ = false;
    int16_t projectedTriggerX_ = 0; // Keep the real marker for HOLD and column hysteresis (#526).
    unsigned frontChannel_ = 0; // As the controller's first selection.
#if defined(OPENOSC_LITE)
    bool valid_ = false, dirty_ = true, held_ = false;
#else
    bool valid_ = false, dirty_ = true, reference_ = false, held_ = false;
    uint32_t heldAt_ = 0;
#endif
    AdaptiveChoice adaptive_[2]; // Reduction::Adaptive, per input channel (GitHub #215).
#if !defined(OPENOSC_LITE)
    scope::TriggerEdge densityEdge_; // The last live triggered record's: a new definition clears the density.
    struct EyeRoll { uint64_t start = 0, end = 0; } eyeRoll_; // The Roll points the eye folded last (projectEye).
#endif
};
Storage &applicationStorage();
#if !defined(OPENOSC_LITE)
scope::SpectrumStorage &applicationSpectrum();
#endif
ColumnCache &applicationColumns();
} // namespace openosc::plot
