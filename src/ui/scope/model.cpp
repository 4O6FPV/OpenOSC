#include "openosc/ui/scope/model.hpp"
#include "openosc/ui/scope/display_scale.hpp"
#include "openosc/ui/scope/trigger_phase.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace openosc::plot {
namespace {
// The record point a trigger position asks for, as TriggerRecord::select places it.
uint32_t pretriggerPoint(const scope::FrameMetadata &m, const scope::TriggerSettings &trigger) {
    return (m.samples - 1) * trigger.position / 1000;
}
} // namespace
void Model::reset() {
    triggerFocus_ = false;
    valid_ = triggerAwaited_ = false;
    previewPositions(nullptr);
    dirty_ = true;
#if !defined(OPENOSC_LITE)
    reference_ = false;
#endif
    for (auto &t : storage_.traces)
        t.enabled = false;
    clearHistory();
#if !defined(OPENOSC_LITE)
    densityEdge_ = {};
#endif
    held_ = false;
    xyCount_ = 0;
#if !defined(OPENOSC_LITE)
    spectrumDirty_ = true;
#endif
    statistics_ = {};
#if !defined(OPENOSC_LITE)
    spectrum_.result={};
    spectrum_.windowCount=0;
#endif
}
void Model::clearHistory() {
#if !defined(OPENOSC_LITE)
    if (storage_.persistence.phosphor()) dirty_ = true; // Redraw a held distribution after clearing trails.
#endif
    storage_.persistence.clear();
    std::memset(storage_.averageValid, 0, sizeof storage_.averageValid);
    for (auto &trace : storage_.peaks)
        trace.enabled = false;
    resetAdaptive();
}
void Model::clear() {
#if !defined(OPENOSC_LITE)
    spectrum_.result={};
#endif
    valid_ = triggerAwaited_ = false;
    previewPositions(nullptr);
    dirty_ = true;
    xyCount_ = 0;
#if !defined(OPENOSC_LITE)
    reference_ = false;
#endif
    clearHistory();
    for (auto &t : storage_.traces)
        t.enabled = false;
}
bool Model::configure(const Options &options) {
    if (!options.valid())
        return false;
#if defined(OPENOSC_LITE)
    if (!options_.sameTransform(options) || options_.persistenceMs != options.persistenceMs ||
        (valid_ && !viewport_.aggregates() && options.mode == Mode::Time &&
         (options_.style == Style::Points) != (options.style == Style::Points)))
        clearHistory(); // Interpolated columns and isolated samples cannot share peaks or averages.
#else
    // The waterfall's rows follow its own settings alone: a trace's scale, the held time/div or the
    // persistence leave them (GitHub #571). Another view clears them with the trails.
    if (options_.mode == Mode::Waterfall && options.mode == Mode::Waterfall) {
        if (!options_.sameWaterfall(options)) clearHistory();
    } else if (options_.mode == Mode::Eye && options.mode == Mode::Eye) {
        if (!options_.sameEye(options)) clearHistory(); // Panning or another FFT keeps what the eye has counted.
    } else {
        if (!options_.sameTransform(options)) {
            clearHistory();
            reference_ = false;
        } else if (options_.persistenceMs != options.persistenceMs ||
                   (valid_ && !viewport_.aggregates() && (options.mode == Mode::Time || options.mode == Mode::SpectrumOverlay) &&
                    (options_.style == Style::Points) != (options.style == Style::Points))) {
            // Interpolated columns and isolated samples cannot share trails, peaks or averages.
            clearHistory();
        }
    }
    if (options_.mode == Mode::Eye && options.mode == Mode::Eye && options_.eye().mask != options.eye().mask)
        eye().changeMask(options.eye().mask, axes_[options.eye().channel]);
#endif
    if (options_.peakHold != options.peakHold)
        for (auto &trace : storage_.peaks)
            trace.enabled = false;
#if !defined(OPENOSC_LITE)
    for (unsigned c = 0; c < 2; ++c) {
        if (options_.style != options.style || options_.channels[c].grade != options.channels[c].grade)
            storage_.persistence.clearPhosphor(c);
        if (options_.densityHistoryMs(c) != options.densityHistoryMs(c))
            storage_.persistence.restartDensityClock(c); // The new rate starts with the next fade or record.
    }
    const bool spectrumChanged = options_.spectrum.channel != options.spectrum.channel ||
        options_.spectrum.window != options.spectrum.window || options_.spectrum.removeDc != options.spectrum.removeDc ||
        options_.spectrum.fullRate != options.spectrum.fullRate;
    // FFT averages (GitHub #335): another count, or another view showing the FFT (FFT, Y-T+FFT, or
    // either after a view without it), shows its own mean from the current frame.
    const bool restart = spectrumChanged || options_.spectrum.averages != options.spectrum.averages ||
        (options.showsSpectrum() && options_.mode != options.mode);
    spectrumDirty_ = spectrumDirty_ || restart;
    spectrumRestart_ = spectrumRestart_ || restart;
#endif
    options_ = options;
#if !defined(OPENOSC_LITE)
    // Graded channels in a time view only (X-Y and the FFT keep their own drawing): a change clears.
    const bool time = options.mode == Mode::Time || options.mode == Mode::SpectrumOverlay;
    storage_.persistence.grade(time ? uint8_t(options.channels[0].graded() | options.channels[1].graded() << 1) : 0,
                               uint8_t(options.channels[0].phosphor() | options.channels[1].phosphor() << 1));
#endif
    dirty_ = true;
    return true;
}
#if !defined(OPENOSC_LITE)
bool Model::filters(const ChannelFilters &filters) {
    if (filters == filters_) return false;
    const bool refilter = !filters.sameFiltering(filters_);
    for (unsigned c = 0; c < 2; ++c) // The trace on show is still the earlier filter's: no tag until it is projected.
        if (filters.channels[c] != filters_.channels[c]) { filtered_[c] = false; filterIssues_[c] = MathIssue::None; }
    filters_ = filters;
    if (!refilter) return true; // Only the tags: a repaint.
    // The traces' trails and averages were of the other values (the waterfall and the eye keep theirs).
    if (options_.mode == Mode::Time || options_.mode == Mode::SpectrumOverlay) clearHistory();
    dirty_ = true;
    return true;
}
#endif
bool Model::project(const scope::FrameView &frame, unsigned width, unsigned height, uint32_t now,
                    const ColumnCache *cache) {
#if !defined(OPENOSC_LITE)
    if (storage_.persistence.borrowed()) return false;
#endif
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
#if !defined(OPENOSC_LITE)
    const bool waterfallView = options_.mode == Mode::Waterfall;
    bool waterfallContext = context || m.layout != metadata_.layout;
#endif
    for (unsigned c = 0; c < 2; ++c) {
        const auto &a = m.channels[c];
        const auto &b = metadata_.channels[c];
        const bool channelContext = a.enabled != b.enabled || a.calibrated != b.calibrated ||
                a.millivoltsPerDivision != b.millivoltsPerDivision || a.probeNumerator != b.probeNumerator ||
                a.probeDenominator != b.probeDenominator || a.voltsPerCode != b.voltsPerCode ||
                a.zeroCode != b.zeroCode || a.analogPosition != b.analogPosition || a.coupling != b.coupling ||
                a.probeKind != b.probeKind;
        context |= channelContext;
#if !defined(OPENOSC_LITE)
        if (c == options_.spectrum.channel) waterfallContext |= channelContext || a.calibrationCrc != b.calibrationCrc;
#endif
    }
#if !defined(OPENOSC_LITE)
    waterfallContext &= waterfallView;
#endif
    bool reset = context || width != viewport_.width || height != viewport_.height;
    const auto &edge = m.triggerEdge, &before = metadata_.triggerEdge; // What the crossing is found for (#34).
#if !defined(OPENOSC_LITE)
    if (storage_.persistence.phosphor()) {
        // Trigger shifts move the record origin but keep the crossing fixed on screen.
        const bool moved = int64_t(m.triggerIndex) - m.triggerShift != int64_t(metadata_.triggerIndex) - metadata_.triggerShift;
        for (unsigned c = 0; c < 2; ++c) {
            if (m.layout != metadata_.layout || moved || edge.known != before.known ||
                m.channels[c].calibrationCrc != metadata_.channels[c].calibrationCrc) {
                storage_.persistence.clearPhosphor(c);
                dirty_ = true;
            }
        }
    }
#endif
    const bool alignment = m.origin != metadata_.origin || m.layout != metadata_.layout ||
                           m.triggered != metadata_.triggered || m.triggerIndex != metadata_.triggerIndex ||
                           edge.known != before.known || edge.level != before.level || edge.rising != before.rising ||
                           edge.channel != before.channel;
#if !defined(OPENOSC_LITE)
    const bool fftMarkerChanged = options_.spectrum.fullRate && !m.triggered && !m.rolling &&
        (m.pretriggerKnown != metadata_.pretriggerKnown || (m.pretriggerKnown && m.pretrigger != metadata_.pretrigger));
    // The same frame re-read (origin, layout) or a full-rate window placed anew (its trigger) changes
    // the FFT's input: one calculation replaces the shown result. A plot geometry change does not.
    const bool spectrumInput = fresh || context || waterfallContext || fftMarkerChanged || m.origin != metadata_.origin || m.layout != metadata_.layout ||
        (options_.spectrum.fullRate && (m.triggered != metadata_.triggered || m.triggerIndex != metadata_.triggerIndex));
#endif
#if defined(OPENOSC_LITE)
    if (!fresh && !dirty_ && !reset && !alignment)
#else
    if (!fresh && !dirty_ && !reset && !alignment && !waterfallContext && !fftMarkerChanged)
#endif
        return true;
    if (!fresh && alignment)
        reset = true;
#if defined(OPENOSC_LITE)
    if (reset) clearHistory();
    else if (fresh && m.rolling) // Each Roll snapshot moves the samples under the columns: no frame average.
#else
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
#endif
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
    storage_.drawn = options_.timeView() ? DrawnWindow{next.startQ16, next.spanQ16} : DrawnWindow{};
    metadata_ = m;
    storage_.drawn.zeroQ16 = m.rolling ? viewport_.rollZero(m, options_) : triggerPosition();
    projectedTriggerX_ = int16_t(keepMarker ? viewport_.keptX(triggerPosition(), projectedTriggerX_) : viewport_.positionX(triggerPosition()));
    triggerX_ = projectedTriggerX_;
    statistics_.sourceReads = statistics_.columns = 0;
    projectedDivisions_ = PlotFrame::verticalDivisions(square);
    for (unsigned c = 0; c < 2; ++c)
        if (!axes_[c].configure(m.channels[c], options_.channels[c], height, projectedDivisions_)) {
            clear();
            return false;
        }
#if !defined(OPENOSC_LITE)
    spectrumDirty_ = spectrumDirty_ || spectrumInput;
#endif
    storage_.persistence.resize(width,height); // Before any projection: a new size clears the waterfall too.
    storage_.persistence.advance(now, options_.persistenceMs);
    if (fresh && held_) prepareSingle(); // A record taken while held (Single) has no stream behind it.
#if defined(OPENOSC_LITE)
    const bool success = options_.mode == Mode::XY ? projectXY(frame) : projectTime(frame, fresh, now, cache);
#else
    bool success = true;
    if (options_.mode == Mode::XY) success = projectXY(frame);
    else if (options_.mode == Mode::Eye) success = projectEye(frame, fresh, now);
    else if (storage_.persistence.phosphor()) success = projectPhosphor(frame, fresh, now, cache);
    else if (!options_.spectrumOnly()) success = projectTime(frame, fresh, now, cache);
    if (options_.showsSpectrum())
        success = success && projectSpectrum(frame, spectrumDirty_, fresh && !context && !waterfallContext);
#endif
    if (!success) {
        clear();
        return false;
    }
    positionOffsets_[0] = positionOffsets_[1] = 0;
#if defined(OPENOSC_LITE)
    if (options_.persistenceMs && fresh) accumulate(now);
#else
    // Fresh records only: a repaint or a held view never counts again (GitHub #85). The eye diagram's
    // counts fill the persistence bitmap: a Y-T trail kept in the settings must not draw into them.
    if ((options_.persistenceMs || storage_.persistence.accumulates()) && fresh &&
        !options_.spectrumOnly() && options_.mode != Mode::Eye) accumulate(now);
#endif
    if (fresh) ++statistics_.frames;
    dirty_ = false;
    ++statistics_.projections;
    valid_ = true;
    return true;
}
#if !defined(OPENOSC_LITE)
bool Model::projectEye(const scope::FrameView &frame, bool fresh, uint32_t now) {
    // A record is folded once: a repaint, a held record or another projection of it adds nothing, except
    // into an empty eye (cleared by a change while the record is shown). The FFT's input buffer is the
    // rate estimate's scratch: this view has no FFT.
    auto history = eye();
    const auto &m = frame.metadata();
    const bool empty = history.empty();
    bool fold = fresh || empty;
    // Roll: each snapshot holds the newest points and most of the one before, so folding every snapshot
    // would count the same bits many times. Fold one only once it starts past the last folded snapshot's
    // end (or before its start: a new Roll history); a slow Roll then fills the eye a screen at a time.
    // Without a phase only an empty eye takes one.
    if (fold && !empty && m.rolling)
        fold = m.hasRollPhase() && (m.rollPhase >= eyeRoll_.end || m.rollPhase < eyeRoll_.start);
    if (!fold) return true;
    history.add(frame, options_.eye(), axes_, viewport_.width, viewport_.height, spectrum_.real, now);
    eyeRoll_ = m.hasRollPhase() ? EyeRoll{m.rollPhase, m.rollPhase + m.samples} : EyeRoll{};
    return true;
}
#endif
bool Model::agePersistence(uint32_t now) {
#if defined(OPENOSC_LITE)
    return storage_.persistence.advance(now, options_.persistenceMs);
#else
    if (storage_.persistence.borrowed()) return false;
    if (options_.mode == Mode::Eye) return !held_ && eye().age(now, options_.eye().history);
    auto &p = storage_.persistence;
    bool changed = p.advance(now, options_.persistenceMs);
    if (!held_) {
        for (unsigned c = 0; c < 2; ++c)
            if (options_.channels[c].hasDensityDuration() && p.graded(c) && p.hasPixels(c))
                changed |= p.advanceDensity(c, now, options_.densityHistoryMs(c));
    }
    return changed;
#endif
}
#if !defined(OPENOSC_LITE)
void Model::prepareSingle() {
    resetAdaptive();
    if (storage_.persistence.phosphor()) dirty_ = true;
    for (unsigned c = 0; c < 2; ++c) storage_.persistence.clearPhosphor(c);
}
void Model::hold(bool held, uint32_t now) {
    if (held && !held_) heldAt_ = now;
    if (!held && held_) {
        auto &plane = storage_.persistence;
        plane.delayDensity(now - heldAt_);
        // Keep the frozen image until RUN delivers its first new record.
        for (unsigned c = 0; c < 2; ++c) if (plane.phosphor(c)) plane.restartDensityClock(c);
    }
    held_ = held;
}
#endif
void Model::trigger(scope::Channel channel, double codes) {
    if (unsigned(channel) < 2 && std::isfinite(codes) && std::abs(codes) < 32768) {
        triggerChannel_ = channel;
        triggerLevel_ = codes;
    }
}
#if !defined(OPENOSC_LITE)
bool Model::followSensitivity(const scope::FrameMetadata &next) {
    if (!valid_ || !metadata_.followSensitivity(next)) return false;
    if (options_.showsMath()) {
        clearHistory();
        dirty_ = true;
    }
    return true;
}
#endif
bool Model::previewWindow() {
    if (!dirty_ || !windowFollows()) return false;
    // The crossing found in the samples stays the trigger's place in every window of this record. An
    // aggregating window does not use it; keep it there for the next one that does.
    const uint16_t phase = viewport_.phaseQ16;
    Viewport next;
    if (!next.calculate(metadata_, options_, viewport_.width, viewport_.height, phase)) return false;
    next.phaseQ16 = phase;
    if (next == viewport_) return false;
    viewport_ = next;
    const int x = viewport_.positionX(triggerPosition());
    triggerX_ = int16_t(triggerX_ + x - projectedTriggerX_); // A previewed pretrigger moves along.
    projectedTriggerX_ = int16_t(x);
    return true;
}
Axis Model::shownAxis(unsigned channel) const {
    Axis axis = axes_[channel];
    if (dirty_ && windowFollows() &&
        !axis.configure(metadata_.channels[channel], options_.channels[channel], viewport_.height, projectedDivisions_))
        axis = axes_[channel];
    axis.origin = int16_t(axes_[channel].origin + positionOffsets_[channel]);
    return axis;
}
bool Model::previewPositions(const scope::FrameMetadata *next, const scope::TriggerSettings *trigger) {
    const bool time = options_.timeView();
    // Repeated edits can rearm capture faster than a record completes. Move only the
    // marker and guide until a matching record supplies their actual position.
    int x = projectedTriggerX_;
    if (windowFollows() && next && trigger && !held_ && metadata_.pretriggerKnown) {
        const uint32_t point = pretriggerPoint(metadata_, *trigger);
        if (point != metadata_.pretrigger) x = viewport_.pretriggerX(metadata_, options_, point);
    }
    bool changed = x != triggerX_;
    triggerX_ = int16_t(x);
    for (unsigned c = 0; c < 2; ++c) {
        int16_t offset = 0;
        if (valid_ && time && next) {
            const auto &shown = metadata_.channels[c];
            const auto &target = next->channels[c];
            if (shown.enabled && target.enabled && shown.calibrated && target.calibrated &&
                shown.calibrationCrc == target.calibrationCrc && shown.coupling == target.coupling &&
                (Axis::held(shown, options_.channels[c]) || shown.voltsPerCode == target.voltsPerCode) &&
                !DisplayScale::voltsPending(metadata_, options_, *next, c)) { // On show at the next V/div.
                const int position = Axis::base(target) + options_.channels[c].positionPermille - 500;
                offset = Axis::positionOrigin(position, viewport_.height, projectedDivisions_) - axes_[c].origin;
            }
        }
        changed |= offset != positionOffsets_[c];
        positionOffsets_[c] = offset;
    }
    return changed;
}
bool Model::previewTrigger(const scope::FrameMetadata *next, const scope::TriggerSettings *trigger, unsigned width, unsigned height) {
    if (valid_) return false;
    const bool before = triggerAwaited_;
    const int x = triggerX_, y = triggerY();
    const unsigned source = unsigned(triggerChannel_);
    Viewport window;
    triggerAwaited_ = next && trigger && showsTrigger(*next) && window.calculate(*next, options_, width, height) &&
                      axes_[source].configure(next->channels[source], options_.channels[source], height,
                                              PlotFrame::verticalDivisions(options_.usesSquareGrid()));
    if (!triggerAwaited_) return before;
    triggerX_ = int16_t(window.pretriggerX(*next, options_, pretriggerPoint(*next, *trigger)));
    return !before || triggerX_ != x || triggerY() != y;
}
bool Model::showsTrigger(const scope::FrameMetadata &m) const {
    const unsigned source = unsigned(triggerChannel_);
    return options_.showTrigger && options_.timeView() && !m.rolling && m.channels[source].enabled && options_.channels[source].visible;
}
bool Model::triggerMarkersVisible() const { return valid_ ? showsTrigger(metadata_) : triggerAwaited_; }
bool Model::triggerFocus(bool focused) {
    if (triggerFocus_ == focused) return false;
    triggerFocus_ = focused;
    return options_.triggerLinesOnFocus && triggerMarkersVisible();
}
bool Model::cursorLines(const CursorOptions &cursors) {
    auto candidate = options_;
    candidate.cursors = cursors;
    if (!candidate.valid()) return false;
    options_.cursors = cursors;
    return true;
}
#if !defined(OPENOSC_LITE)
bool Model::captureReference(unsigned channel) {
    if (!valid_ || (options_.mode != Mode::Time && options_.mode != Mode::SpectrumOverlay) || channel > 1 || !storage_.traces[channel].enabled)
        return false;
    storage_.reference = storage_.traces[channel];
    referenceOffset_ = positionOffset(channel);
    reference_ = true;
    return true;
}
#endif
} // namespace openosc::plot
