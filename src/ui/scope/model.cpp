#include "openosc/ui/scope/model.hpp"
#include "openosc/ui/scope/trigger_phase.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace openosc::plot {
void Model::reset() {
    valid_ = false;
    previewPositions(nullptr);
    dirty_ = true;
    reference_ = false;
    for (auto &t : storage_.traces)
        t.enabled = false;
    clearHistory();
    densityEdge_ = {};
    held_ = false;
    xyCount_ = 0;
    spectrumDirty_ = true;
    statistics_ = {};
    spectrum_.result={};
    spectrum_.windowCount=0;
}
void Model::clearHistory() {
    if (storage_.persistence.phosphor()) dirty_ = true; // Redraw a held distribution after clearing trails.
    storage_.persistence.clear();
    std::memset(storage_.averageValid, 0, sizeof storage_.averageValid);
    for (auto &trace : storage_.peaks)
        trace.enabled = false;
    resetAdaptive();
}
void Model::clear() {
    spectrum_.result={};
    valid_ = false;
    previewPositions(nullptr);
    dirty_ = true;
    xyCount_ = 0;
    reference_ = false;
    clearHistory();
    for (auto &t : storage_.traces)
        t.enabled = false;
}
bool Model::configure(const Options &options) {
    if (!options.valid())
        return false;
    // The waterfall's rows follow its own settings alone: a trace's scale, the held time/div or the
    // persistence leave them (GitHub #571). Another view clears them with the trails.
    if (options_.mode == Mode::Waterfall && options.mode == Mode::Waterfall) {
        if (!options_.sameWaterfall(options)) clearHistory();
    } else {
        if (!options_.sameTransform(options)) {
            clearHistory();
            reference_ = false;
        }
        if (options_.persistenceMs != options.persistenceMs) clearHistory();
    }
    if (options_.peakHold != options.peakHold)
        for (auto &trace : storage_.peaks)
            trace.enabled = false;
    for (unsigned c = 0; c < 2; ++c)
        if (options_.densityHistoryMs(c) != options.densityHistoryMs(c))
            storage_.persistence.restartDensityClock(c); // The new rate starts with the next fade or record.
    const bool spectrumChanged = options_.spectrum.channel != options.spectrum.channel ||
        options_.spectrum.window != options.spectrum.window || options_.spectrum.removeDc != options.spectrum.removeDc ||
        options_.spectrum.fullRate != options.spectrum.fullRate;
    // FFT averages (GitHub #335): another count, or another view showing the FFT (FFT, Y-T+FFT, or
    // either after a view without it), shows its own mean from the current frame.
    const bool restart = spectrumChanged || options_.spectrum.averages != options.spectrum.averages ||
        (options.showsSpectrum() && options_.mode != options.mode);
    spectrumDirty_ = spectrumDirty_ || restart;
    spectrumRestart_ = spectrumRestart_ || restart;
    options_ = options;
    if (spectrumCurrent()) updateSpectrumThd(); // A held FFT can show THD immediately.
    // Graded channels in a time view only (X-Y and the FFT keep their own drawing): a change clears.
    const bool time = options.mode == Mode::Time || options.mode == Mode::SpectrumOverlay;
    storage_.persistence.grade(time ? uint8_t(options.channels[0].graded() | options.channels[1].graded() << 1) : 0,
                               uint8_t(options.channels[0].phosphor() | options.channels[1].phosphor() << 1));
    dirty_ = true;
    return true;
}
bool Model::project(const scope::FrameView &frame, unsigned width, unsigned height, uint32_t now,
                    const ColumnCache *cache) {
    if (!frame.valid() || width > MaximumWidth || height > MaximumHeight) {
        clear();
        return false;
    }
    const bool square = options_.usesSquareGrid();
    const auto area = PlotFrame::fit(int(width), int(height), square);
    width = unsigned(area.width); height = unsigned(area.height);
    Viewport next;
    if (!next.calculate(frame.metadata(), options_, width, height)) {
        clear();
        return false;
    }
    const auto &m = frame.metadata();
    const bool fresh = !valid_ || m.sequence != metadata_.sequence || m.timestampUs != metadata_.timestampUs;
    // The record's context (what its samples mean); reset adds the plot geometry, which the FFT does not use.
    bool context = m.samples != metadata_.samples || m.ring != metadata_.ring ||
                 m.timebaseNs != metadata_.timebaseNs || m.rolling!=metadata_.rolling ||
                 m.interleaveOffset != metadata_.interleaveOffset || m.interleaveMatch != metadata_.interleaveMatch ||
                 m.samplesPerSecond.numerator != metadata_.samplesPerSecond.numerator ||
                 m.samplesPerSecond.denominator != metadata_.samplesPerSecond.denominator;
    const bool waterfallView = options_.mode == Mode::Waterfall;
    bool waterfallContext = context || m.layout != metadata_.layout;
    for (unsigned c = 0; c < 2; ++c) {
        const auto &a = m.channels[c];
        const auto &b = metadata_.channels[c];
        const bool channelContext = a.enabled != b.enabled || a.calibrated != b.calibrated ||
                a.millivoltsPerDivision != b.millivoltsPerDivision || a.probeNumerator != b.probeNumerator ||
                a.probeDenominator != b.probeDenominator || a.voltsPerCode != b.voltsPerCode ||
                a.zeroCode != b.zeroCode || a.analogPosition != b.analogPosition || a.coupling != b.coupling;
        context |= channelContext;
        if (c == options_.spectrum.channel) waterfallContext |= channelContext || a.calibrationCrc != b.calibrationCrc;
    }
    waterfallContext &= waterfallView;
    bool reset = context || width != viewport_.width || height != viewport_.height;
    const auto &edge = m.triggerEdge, &before = metadata_.triggerEdge; // What the crossing is found for (#34).
    const bool alignment = m.origin != metadata_.origin || m.layout != metadata_.layout ||
                           m.triggered != metadata_.triggered || m.triggerIndex != metadata_.triggerIndex ||
                           edge.known != before.known || edge.level != before.level || edge.rising != before.rising ||
                           edge.channel != before.channel;
    const bool fftMarkerChanged = options_.spectrum.fullRate && !m.triggered && !m.rolling &&
        (m.pretriggerKnown != metadata_.pretriggerKnown || (m.pretriggerKnown && m.pretrigger != metadata_.pretrigger));
    // The same frame re-read (origin, layout) or a full-rate window placed anew (its trigger) changes
    // the FFT's input: one calculation replaces the shown result. A plot geometry change does not.
    const bool spectrumInput = fresh || context || waterfallContext || fftMarkerChanged || m.origin != metadata_.origin || m.layout != metadata_.layout ||
        (options_.spectrum.fullRate && (m.triggered != metadata_.triggered || m.triggerIndex != metadata_.triggerIndex));
    if (!fresh && !dirty_ && !reset && !alignment && !waterfallContext && !fftMarkerChanged)
        return true;
    if (!fresh && alignment)
        reset = true;
    if (fresh && !held_ && edge.known) { // Another trigger level, slope or source: other paths (GitHub #85).
        if (densityEdge_.known && (edge.level != densityEdge_.level || edge.rising != densityEdge_.rising ||
                                   edge.channel != densityEdge_.channel))
            storage_.persistence.clearDensity();
        densityEdge_ = edge;
    }
    if (waterfallView) {
        if (waterfallContext) waterfall().clear();
        else if (reset) waterfall().redraw();
    } else if (reset) {
        clearHistory();
        reference_ = false;
    } else if (fresh && m.rolling) // Each Roll snapshot moves the samples under the columns: no frame average.
        std::memset(storage_.averageValid, 0, sizeof storage_.averageValid);
    // Only for a projection that runs (a new frame, a change): the drawn curve's crossing (GitHub #34).
    // A new frame's own crossing keeps its averages (they are aligned by it); the same frame with
    // another trigger tag was reset above as any re-annotated frame.
    if (next.phased(m, options_))
        if (const uint32_t phase = TriggerPhase::before(frame, options_)) next.calculate(m, options_, width, height, phase);
    // Records a few points apart move a panned window by a fraction of a pixel: the same view keeps
    // the trigger marker's column through that (issue #526). Only the record's length may differ.
    const bool keepMarker = valid_ && !dirty_ && next.width == viewport_.width && next.spanQ16 == viewport_.spanQ16 &&
                            m.timebaseNs == metadata_.timebaseNs && m.samplesPerSecond.numerator == metadata_.samplesPerSecond.numerator &&
                            m.samplesPerSecond.denominator == metadata_.samplesPerSecond.denominator;
    viewport_ = next;
    metadata_ = m;
    triggerX_ = int16_t(keepMarker ? viewport_.keptX(triggerPosition(), triggerX_) : viewport_.positionX(triggerPosition()));
    statistics_.sourceReads = statistics_.columns = 0;
    projectedDivisions_ = PlotFrame::verticalDivisions(square);
    for (unsigned c = 0; c < 2; ++c)
        if (!axes_[c].configure(m.channels[c], options_.channels[c], height, projectedDivisions_)) {
            clear();
            return false;
        }
    spectrumDirty_ = spectrumDirty_ || spectrumInput;
    storage_.persistence.resize(width,height); // Before any projection: a new size clears the waterfall too.
    storage_.persistence.advance(now, options_.persistenceMs);
    if (fresh && held_) resetAdaptive(); // A record taken while held (Single) has no stream behind it.
    bool success = true;
    if (options_.mode == Mode::XY) success = projectXY(frame);
    else if (storage_.persistence.phosphor()) success = projectPhosphor(frame, fresh, now, cache);
    else if (!options_.spectrumOnly()) success = projectTime(frame, fresh, now, cache);
    if (options_.showsSpectrum())
        success = success && projectSpectrum(frame, spectrumDirty_, fresh && !context && !waterfallContext);
    if (!success) {
        clear();
        return false;
    }
    positionOffsets_[0] = positionOffsets_[1] = 0;
    // Fresh records only: a repaint or a held view never counts again (GitHub #85).
    if ((options_.persistenceMs || storage_.persistence.accumulates()) && fresh &&
        !options_.spectrumOnly()) accumulate(now);
    if (fresh) ++statistics_.frames;
    dirty_ = false;
    ++statistics_.projections;
    valid_ = true;
    return true;
}
bool Model::agePersistence(uint32_t now) {
    auto &p = storage_.persistence;
    bool changed = p.advance(now, options_.persistenceMs);
    if (!held_) {
        for (unsigned c = 0; c < 2; ++c)
            if (options_.channels[c].hasDensityDuration() && p.graded(c) && p.hasPixels(c))
                changed |= p.advanceDensity(c, now, options_.densityHistoryMs(c));
    }
    return changed;
}
void Model::hold(bool held, uint32_t now) {
    if (held && !held_) heldAt_ = now;
    if (!held && held_) storage_.persistence.delayDensity(now - heldAt_);
    held_ = held;
}
void Model::trigger(scope::Channel channel, double codes) {
    if (unsigned(channel) < 2 && std::isfinite(codes) && std::abs(codes) < 32768) {
        triggerChannel_ = channel;
        triggerLevel_ = codes;
    }
}
bool Model::previewPositions(const scope::FrameMetadata *next) {
    const bool time = options_.mode == Mode::Time || options_.mode == Mode::SpectrumOverlay;
    bool changed = false;
    for (unsigned c = 0; c < 2; ++c) {
        int16_t offset = 0;
        if (valid_ && time && next) {
            const auto &shown = metadata_.channels[c];
            const auto &target = next->channels[c];
            if (shown.enabled && target.enabled && shown.calibrated && target.calibrated &&
                shown.calibrationCrc == target.calibrationCrc && shown.coupling == target.coupling &&
                shown.millivoltsPerDivision == target.millivoltsPerDivision && shown.voltsPerCode == target.voltsPerCode &&
                shown.probeNumerator == target.probeNumerator && shown.probeDenominator == target.probeDenominator) {
                const int position = Axis::base(target) + options_.channels[c].positionPermille - 500;
                offset = Axis::positionOrigin(position, viewport_.height, projectedDivisions_) - axes_[c].origin;
            }
        }
        changed |= offset != positionOffsets_[c];
        positionOffsets_[c] = offset;
    }
    return changed;
}
bool Model::cursorLines(const CursorOptions &cursors) {
    auto candidate = options_;
    candidate.cursors = cursors;
    if (!candidate.valid()) return false;
    options_.cursors = cursors;
    return true;
}
bool Model::captureReference(unsigned channel) {
    if (!valid_ || (options_.mode != Mode::Time && options_.mode != Mode::SpectrumOverlay) || channel > 1 || !storage_.traces[channel].enabled)
        return false;
    storage_.reference = storage_.traces[channel];
    referenceOffset_ = positionOffset(channel);
    reference_ = true;
    return true;
}
} // namespace openosc::plot
