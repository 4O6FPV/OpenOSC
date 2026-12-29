#include "openosc/application/controller.hpp"
#include "openosc/application/menu_rows.hpp"
#include "openosc/application/plugin_display.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/ui/editors/scope_actions.hpp"
#include "openosc/acquisition/timebases.hpp"
#include "openosc/acquisition/ranges.hpp"
#include "openosc/ui/scope/display_scale.hpp"
#include "openosc/ui/scope/math_scale.hpp"
#include "openosc/ui/scope/plugin_choice.hpp"
#include "openosc/ui/scope/trace_move.hpp"
#include "openosc/ui/scope/view_zoom.hpp"
#include <algorithm>
#include <cstdio>
#include <iterator>

namespace openosc {
namespace {
int axis(uint32_t keys, uint32_t negative, uint32_t positive) {
    return (keys & positive ? 1 : 0) - (keys & negative ? 1 : 0);
}
// Its own frame, after the apply has returned: the text is not on the stack during the capture restart.
[[gnu::noinline]] void notifyPretrigger(ApplicationView &view, unsigned position, bool held, uint32_t now) {
    char text[64], value[16];
    std::snprintf(value, sizeof value, "%u.%u%%", position / 10, position % 10);
    if (held) i18n::format<TextId::PretriggerForRun>(text, sizeof text, value);
    else i18n::format<TextId::PretriggerValue>(text, sizeof text, value);
    view.notify(Tooltip::Done, text, now);
}
// With Invert scale keys enabled, Up and Right select smaller divisions (#317).
uint32_t scaleSteps(uint32_t keys, bool invert) {
    if (!invert) return keys;
    const auto swap = [keys](uint32_t a, uint32_t b) { return (keys & a ? b : 0U) | (keys & b ? a : 0U); };
    return (keys & ~uint32_t(Keypad::Up | Keypad::Down | Keypad::Left | Keypad::Right)) |
           swap(Keypad::Up, Keypad::Down) | swap(Keypad::Left, Keypad::Right);
}
// Left/Right: the next capture's time/div, one 1-2-5 step, in RUN and HOLD alike (issue #7).
void stepTimebase(ScopeRequest &request, uint32_t keys) {
    if (keys & Keypad::Right) request.timebaseNs = scope::Timebases::step(request.timebaseNs, 1);
    if (keys & Keypad::Left) request.timebaseNs = scope::Timebases::step(request.timebaseNs, -1);
}
bool stepMathScale(plot::MathView &view, const plot::Model &model, int direction) {
    if (!direction || !model.hasFrame() || !model.storage().traces[plot::MathView::TraceIndex].enabled) return false;
    const auto &o = model.options();
    if (model.metadata().channels[o.mathReference()].calibrated && plot::mathInVolts(o.math)) {
        const int current = view.scaleStep ? view.scaleStep : int(model.mathScaleStep());
        const int next = std::clamp(current + direction, 1, int(plot::MathScale::Count));
        if (next == current) return false;
        view.scaleStep = uint8_t(next);
        return true;
    }
    // Two adjacent gain settings can round to the same 1-2-5 division.
    // Skip that duplicate so each key press visibly changes the scale.
    static constexpr uint16_t gains[] = {1, 2, 3, 6, 12, 25, 50, 100, 200, 400, 800, 1600, 3200, 6400};
    auto gain = view.gainPercent;
    do {
        if (direction > 0 && gain > gains[0])
            gain = *std::prev(std::lower_bound(std::begin(gains), std::end(gains), gain));
        else if (direction < 0 && gain < gains[std::size(gains) - 1])
            gain = *std::upper_bound(std::begin(gains), std::end(gains), gain);
        else return false;
    } while (!plot::mathInVolts(o.math) && model.mathScaleAtGain(gain) == model.mathPerDivision());
    view.gainPercent = gain;
    return true;
}
}
void ApplicationController::setScopeFocus(plot::Focus focus) {
    focus_ = focus;
    if (focus != plot::Focus::Scale) scaleRepeat_.reset();
    if (focus != plot::Focus::Scale && focus != plot::Focus::Position) mathSelected_ = false;
    view_.cursorFocus(focus == plot::Focus::Cursor ? cursors_.line() : plot::CursorLine::None);
    view_.scopeContext(selectedChannel_, focus_, prefs_.panReverse != 0, mathSelected_);
}
void ApplicationController::cycleScopeTrace(plot::Focus focus) {
    if (focus_ != focus) { focus_ = focus; return; }
    const auto &channelView = view_.channelView();
    if (mathSelected_) {
        mathSelected_ = false;
        selectedChannel_ = channelView.input(channelShown(channelView.input(0)) ? 0 : 1);
    } else if (view_.waveform().options().showsMath() && mathInputsShown() &&
               (channelView.slot(selectedChannel_) == 1 || !channelShown(selectedChannel_ ^ 1))) {
        mathSelected_ = true;
    } else if (channelShown(selectedChannel_ ^ 1)) selectedChannel_ ^= 1;
}
// MATH's inputs on screen: both for CH1 with CH2, the chosen one for the one-input operations. None while a plugin's
// curve has MATH's place: its scale and position are its own.
bool ApplicationController::mathInputsShown() {
    const auto &o = view_.waveform().options();
    if (plot::PluginChoice::takesMath(o)) return false;
    return plot::mathOfBoth(o.math) ? channelShown(0) && channelShown(1) : channelShown(o.mathReference());
}
void ApplicationController::openMath() { openDisplaySection(plot::Controls::Group::Math, plot::Controls::MathCoupling); }
// The active line has to be one that is drawn: follow every change of the cursor mode or view.
void ApplicationController::syncCursorFocus() {
    if (focus_ != plot::Focus::Cursor) return;
    const auto &options = view_.waveform().options();
    if (!plot::CursorControl::available(options)) { setScopeFocus(plot::Focus::Scale); return; }
    cursors_.sync(options.cursors);
    setScopeFocus(plot::Focus::Cursor);
}
void ApplicationController::enterCursors(uint32_t now) {
    auto cursors = view_.waveform().options().cursors;
    if (!cursors.time && !cursors.voltage) cursors.time = cursors.voltage = true;
    cursors.channel = channelShown(selectedChannel_) ? selectedChannel_ : selectedChannel_ ^ 1;
    view_.cursorLines(cursors);
    cursors_.enter(cursors);
    setScopeFocus(plot::Focus::Cursor);
    queuePlotSave(now);
}
void ApplicationController::moveCursor(uint32_t keys, uint32_t now, bool fine) {
    const auto &view = view_.waveform().model().viewport();
    auto cursors = view_.waveform().options().cursors;
    const auto moved = cursors_.move(cursors, axis(keys, Keypad::Left, Keypad::Right),
                                     axis(keys, Keypad::Up, Keypad::Down), fine, view.width, view.height);
    if (moved == plot::CursorLine::None) return;
    view_.cursorLines(cursors);
    queuePlotSave(now);
    if (scopeAdjustmentsEnabled()) scopeCursorAdjustment(moved, now);
}
void ApplicationController::resetPan(uint32_t now) {
    if (!view_.waveform().options().panPpb) return;
    const bool held = data_.scopeHeld();
    if (held) beginHeldView();
    auto options = view_.waveform().options(); options.panPpb = 0;
    view_.waveform().configure(options);
    if (!held) queuePlotSave(now);
}
bool ApplicationController::centerTrigger(uint32_t now, const MenuRequest *remote) {
    auto options = view_.waveform().options();
    if (options.mode != plot::Mode::Time && options.mode != plot::Mode::SpectrumOverlay) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgCenterTriggerNeedsYT), now);
        return false;
    }
    auto request = data_.scopeRequest();
    const bool held = data_.scopeHeld();
    request.trigger.position = 500;
    const bool changed = !request.same(data_.scopeRequest());
    if (remote && changed && !held) remote->releaseCapture();
    if (changed && !applyScope(request, now, ScopeApply::StageIfHeld)) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishDataTransferFirst), now);
        return false;
    }
    bool plotChanged = options.panPpb || !options.lockTrigger;
    if (held) {
        beginHeldView();
        plotChanged |= heldView_.panPpb != 0;
        heldView_.panPpb = 0; // Use the centered start for the next RUN as well.
    }
    options.panPpb = 0;
    options.lockTrigger = true;
    options.centerHeldTrigger = held;
    view_.waveform().configure(options);
    if (plotChanged) queuePlotSave(now);
    dataRefresh_ = true;
    view_.notify(Tooltip::Done, tr(TextId::MsgTriggerCentered), now); // Also when already centered: the action is done (#65).
    return true;
}
void ApplicationController::beginHeldView() {
    if (heldViewActive_) return;
    heldView_ = view_.waveform().options();
    heldViewActive_ = true;
    heldViewRelease_ = data_.scopeHoldReleases();
}
// The Horizontal position control (the Position card's Left/Right, DISPLAY's row) sets the pan RUN
// keeps, as F2's reset does; Zoom & Pan only explores the held record. The pan is a share of the
// record from its trigger reference, so the held value places the next records the same way.
bool ApplicationController::keepHeldPan() {
    const int32_t pan = view_.waveform().options().panPpb;
    if (!heldViewActive_ || heldView_.panPpb == pan) return false;
    heldView_.panPpb = pan;
    return true;
}
int ApplicationController::triggerStep(int direction, bool fine) {
    constexpr unsigned DoubleEvery = 8, MaxRepeats = 3 * DoubleEvery;
    triggerRepeats_ = fine || direction != triggerSign_ ? 0 : std::min<unsigned>(MaxRepeats, triggerRepeats_ + 1);
    triggerSign_ = int8_t(direction);
    return direction * (1 << (triggerRepeats_ / DoubleEvery));
}
// Issue #7, as on the factory firmware: the time/div is shared by HOLD and RUN. A held record is
// shown at the next capture's time/div, whoever chose it (Left/Right, the Timebase menu, a host),
// and RUN keeps it; the record's metadata, lease and capture are untouched. FFT keeps its own axis.
// Issue #93: so is each channel's V/div (its range and probe, F1 Up/Down, the Channel menu, a host),
// for a calibrated record (an uncalibrated one has no volts to rescale: the change stays pending).
// Issues #725, #743: a running capture may take seconds to bring its first record at a new time/div or
// V/div (Normal or Single waiting, a slow Auto). Until then a finite record on show follows both too, with
// the zoom kept. `record`: the one the view shows, or a new one just before its projection, which then
// needs no second one.
// Issue #780: a current clamp's sensitivity converts the shown record itself. Its scale, readings, cursors
// and MATH change together, and the trace stays in place.
void ApplicationController::followNextCapture(const scope::FrameMetadata &record) {
    const auto &model = view_.waveform().model();
    const auto &request = data_.scopeRequest();
    const auto &next = data_.scopeMetadata();
    const auto &current = view_.waveform().options();
#if !defined(OPENOSC_LITE)
    if (!data_.zeroBusy() && view_.waveform().followSensitivity(next)) dataRefresh_ = true; // `record` may be the model's own.
#endif
    const bool held = data_.scopeHeld() && model.hasFrame() && !current.spectrumOnly();
    const bool live = !data_.scopeHeld() && !autoBusy() && !data_.zeroBusy() && !request.rolling() && !record.rolling && current.timeView();
    const uint64_t timebase = (held || live) && record.timebaseNs && request.timebaseNs != record.timebaseNs ? request.timebaseNs : 0;
    const bool time = timebase != current.heldTimebaseNs;
    float millivolts[2]{};
    for (unsigned c = 0; c < 2; ++c) {
        const auto &own = record.channels[c];
        const auto &target = next.channels[c];
        // Only within one probe type (GitHub #324): a record in volts never takes an ampere scale. It keeps
        // its own, and the card shows the next one as pending.
        if ((held || live) && own.enabled && own.calibrated && target.probeKind == own.probeKind &&
            (target.millivoltsPerDivision != own.millivoltsPerDivision || target.probeNumerator != own.probeNumerator ||
             target.probeDenominator != own.probeDenominator))
            millivolts[c] = float(plot::DisplayScale::nominalMillivolts(target));
    }
    const bool scales = millivolts[0] != current.channels[0].heldMillivoltsAtTip || millivolts[1] != current.channels[1].heldMillivoltsAtTip;
    if (!time && !scales) return;
    auto options = current;
    options.heldTimebaseNs = timebase;
    for (unsigned c = 0; c < 2; ++c) options.channels[c].heldMillivoltsAtTip = millivolts[c];
    if (held) beginHeldView();
    if (held && time && !prefs_.scope.keys.keepZoom) { // By default the new time/div replaces the zoom.
        options.zoom = options.zoomOut = 1;
        heldView_.zoom = heldView_.zoomOut = 1;
    }
    view_.waveform().configure(options);
    dataRefresh_ = true;
}
// A press must not change the view unseen (issue #89): with no record on show nothing redraws it. A
// time view of a finite record always follows, from its stored samples or its drawn columns (issue #725).
// Any other view needs the samples, which a capture waiting for its trigger (WAIT) may have taken. A
// running capture that waits for no edge brings its next record in the new view, also when it reuses
// the shown record's memory meanwhile, as a single slot does on the ZT703S (issue #106). Roll redraws
// itself; HOLD keeps its record.
bool ApplicationController::viewFollows() const {
    const auto &model = view_.waveform().model();
    if (!model.hasFrame()) return false;
    return model.metadata().rolling || model.windowFollows() || data_.scopeRecordStored() ||
           (!data_.scopeHeld() && !data_.scopeWaiting());
}
void ApplicationController::moveTrace(uint32_t keys, uint32_t now, bool fine) {
    const bool held = data_.scopeHeld();
    if (held) beginHeldView();
    const auto &currentRequest = data_.scopeRequest();
    const auto &currentOptions = view_.waveform().options();
    auto request = currentRequest;
    auto options = currentOptions;
    // "Move waveform": Right shows earlier samples (X-Y: the axis shift keeps its sign).
    int horizontal = axis(keys, Keypad::Left, Keypad::Right) * (prefs_.panReverse && options.mode != plot::Mode::XY ? -1 : 1);
    // A held key (S09): x1, x2, x4, x8, doubling every PanDoubling repeats; a new press or the other
    // direction starts again at x1.
    const int sign = (horizontal > 0) - (horizontal < 0);
    panRepeats_ = fine || !sign || sign != panSign_ ? 0 : panRepeats_ + 1;
    panSign_ = sign;
    if (options.mode != plot::Mode::XY) horizontal *= 1 << std::min(3U, panRepeats_ / PanDoubling);
    const auto &model = view_.waveform().model();
    if (horizontal && options.mode != plot::Mode::XY && !viewFollows()) {
        if (fine) view_.notify(Tooltip::Unavailable, tr(TextId::MsgNoRecordToMove), now); // Once per press: a held key repeats silently.
        horizontal = 0;
    }
    auto run = heldView_; // Held: the view RUN returns to, with the staged move.
    const auto change = focus_ == plot::Focus::Zoom // Pan only: no channel moves.
        ? plot::TraceMove::Change{false, plot::TraceMove::pan(options, horizontal, &model, false)}
        : plot::TraceMove::apply(request, options, mathSelected_ ? plot::MathView::TraceIndex : selectedChannel_,
                                 held, horizontal, axis(keys, Keypad::Up, Keypad::Down), fine,
                                 &model, held ? &run : nullptr);
    const auto trace = [&](unsigned channel) {
        return channel == plot::MathView::TraceIndex ? options.mathView.positionPermille != currentOptions.mathView.positionPermille
             : options.channels[channel].positionPermille != currentOptions.channels[channel].positionPermille;
    };
    unsigned channel = mathSelected_ ? plot::MathView::TraceIndex : selectedChannel_;
    if (options.mode == plot::Mode::XY)
        channel = request.frontend.position[1] != currentRequest.frontend.position[1] || trace(1) ? 1 : 0;
    const bool analogMoved = channel < 2 && request.frontend.position[channel] != currentRequest.frontend.position[channel];
    const bool panMoved = options.panPpb != currentOptions.panPpb;
    // Held, the move is staged for RUN (issue #501); a finished Single is not armed by it.
    const bool applied = !change.request ||
        (held ? applyFollowing(request, now, ScopeApply::StageIfHeld) : applyEdited(request, now));
    if (!applied) view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishDataTransferFirst), now);
    bool runMoved = false;
    if (held && channel < 2 && options.mode != plot::Mode::XY) {
        if (!applied) options.channels[channel].positionPermille = currentOptions.channels[channel].positionPermille;
        else if ((runMoved = run.channels[channel].positionPermille != heldView_.channels[channel].positionPermille))
            heldView_.channels[channel].positionPermille = run.channels[channel].positionPermille;
    }
    const bool digitalMoved = trace(channel);
    if (change.view) view_.waveform().configure(options);
    const bool panKept = held && panMoved && focus_ != plot::Focus::Zoom && keepHeldPan();
    if ((change.view && !held) || runMoved || panKept) queuePlotSave(now);
    if (!scopeAdjustmentsEnabled()) return;
    if (digitalMoved || (analogMoved && applied)) scopePositionAdjustment(channel, options, held, now);
    else if (panMoved) scopePanAdjustment(options.panPpb, now);
}
// Issue #123: the Trigger card's Left/Right set the pretrigger, the share of the next records before their
// trigger, 0-100 %: a press 1 %, a held key 5 %. Right adds history before the trigger. Held (HOLD or a
// finished Single), it is staged for the next capture and the held record and its view stay (as Center
// trigger); Roll has no trigger to place.
void ApplicationController::movePretrigger(uint32_t arrows, uint32_t now, bool fine) {
    const int direction = axis(arrows, Keypad::Left, Keypad::Right);
    if (!direction) return;
    auto request = data_.scopeRequest();
    if (request.rolling()) {
        if (fine) view_.notify(Tooltip::Unavailable, tr(TextId::MsgPretriggerNotInRoll), now);
        return;
    }
    const int position = std::clamp(int(request.trigger.position) + direction * (fine ? 10 : 50), 0, 1000);
    if (position == request.trigger.position) {
        if (fine) view_.notify(Tooltip::Unavailable, tr(position ? TextId::PretriggerAtMaximum : TextId::PretriggerAtMinimum), now);
        return;
    }
    request.trigger.position = uint16_t(position);
    if (!applyScope(request, now, ScopeApply::StageIfHeld)) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishDataTransferFirst), now);
        return;
    }
    if (!scopeAdjustmentsEnabled() || !scopePretriggerAdjustment(unsigned(position), now))
        notifyPretrigger(view_, unsigned(position), data_.scopeHeld(), now);
}
bool ApplicationController::holdKeys(uint32_t keys, uint32_t now) {
    if (!(keys & Keypad::HoldSave)) return false;
    if (!data_.scopeHeld()) data_.holdScope(true);
    else if (!data_.runScope() && uiReady_) view_.notify(Tooltip::Unavailable, tr(TextId::MsgCannotRunTheRecordIsInUse), now);
    return true;
}
void ApplicationController::scopeKeys(uint32_t keys, uint32_t now, bool fine, uint32_t repeated) {
    keys &= ~uint32_t(Keypad::AutoRange); // AUTO has strokes of its own (scopeAutoKeys).
    if (!keys) return;
    followShownChannel(); // Before any key acts on the selection.
    constexpr uint32_t Arrows = ScopeScaleRepeat::Arrows;
    if (autoBusy()) {
        // F4 cancels Auto Setup, HOLD cancels it back to a held record; a Scale arrow cancels it and its
        // V/div or time/div step follows once the starting acquisition is back (finishAutoStep).
        if (keys & (Keypad::F4 | Keypad::HoldSave)) cancelAuto(now, keys & Keypad::HoldSave);
        else if (focus_ == plot::Focus::Scale && (keys & Arrows)) {
            autoStep_ = uint16_t(keys & Arrows); // The latest request; applied once (cancelAuto or serviceAuto).
            cancelAuto(now);
        }
        return;
    }
    syncCursorFocus();
    syncZoomFocus();
    // F3 (issue #95): from another card only the Trigger card; on it each tap the next mode, Auto,
    // Normal, Single (held: staged for the next RUN). The source is in its menu.
    if (keys & Keypad::F3) {
        if (focus_ != plot::Focus::Trigger) setScopeFocus(plot::Focus::Trigger);
        else triggerModeStep(now);
        return;
    }
    if (keys & Keypad::Menu) { // Zoom & Pan: the menu of the card it came from.
        const auto card = focus_ == plot::Focus::Zoom ? zoomReturn_ : focus_;
        beginScopeMenu(); // Back from its first level: the waveform.
        if (card == plot::Focus::Trigger) { beginTriggerEditor(); openPanel(Panel::Trigger, triggerEditor_); return; }
        if (card == plot::Focus::Cursor) { openAnalyze(ui::ScopeActions::Cursors); return; }
        if (mathSelected_) { openMath(); return; }
        openChannel();
        return;
    }
    if (keys & Keypad::F4) {
        const auto &cursors = view_.waveform().options().cursors;
        if (focus_ == plot::Focus::Zoom) leaveZoom(); // Back, the view as zoomed and panned.
        else if (focus_ == plot::Focus::Cursor) { // Next line or A/B pair.
            cursors_.next(cursors);
            setScopeFocus(plot::Focus::Cursor);
        } else if (plot::CursorControl::available(view_.waveform().options())) enterCursors(now);
        else { beginScopeMenu(); openAnalyze(ui::ScopeActions::Display); } // Its first row.
        return;
    }
    holdKeys(keys, now);
    if (keys & Keypad::Relative) view_.scopeFooterPage(); // REL has no other Scope use; its hold is power.
    if (keys & Keypad::F1) cycleScopeTrace(plot::Focus::Scale);
    if (keys & Keypad::F2) cycleScopeTrace(plot::Focus::Position);
    setScopeFocus(focus_);
    const uint32_t arrows = keys & Arrows;
    if (!arrows) return;
    if (focus_ == plot::Focus::Zoom) { zoomKeys(arrows, now, fine); return; }
    if (focus_ == plot::Focus::Cursor) { moveCursor(arrows, now, fine); return; }
    if (focus_ == plot::Focus::Trigger && (arrows & (Keypad::Up | Keypad::Down))) {
        const int direction = axis(arrows, Keypad::Down, Keypad::Up);
        if (!direction) return;
        auto request = data_.scopeRequest();
        const auto bounds = triggerBounds(request);
        const auto before = request.trigger.comparatorLevel();
        const auto intent = request.trigger.comparatorUsesLevel2() ? LevelIntent::Follow : LevelIntent::Set;
        const int step = triggerStep(direction, fine);
        const bool invert = view_.waveform().options().channels[unsigned(request.trigger.channel)].invert;
        const int delta = invert ? -step : step;
        request.trigger.setComparatorLevel(bounds.clamp(bounds.clamp(before) + delta));
        if (request.trigger.comparatorLevel() == before) {
            if (fine) { // A fresh press at the limit sets the current level as the anchor, without refreshing the plot.
                if (intent == LevelIntent::Set) triggerFollow_.forget();
                pulseTriggerLimit(now);
            }
            return;
        }
        if (!applyEdited(request, now, intent)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishDataTransferFirst), now); return; }
        if (request.trigger.comparatorLevel() == (delta > 0 ? bounds.high : bounds.low)) pulseTriggerLimit(now);
        if (scopeAdjustmentsEnabled())
            scopeTriggerAdjustment(unsigned(request.trigger.channel), request.trigger.comparatorLevel(), now);
        return;
    }
    if (focus_ == plot::Focus::Trigger) { movePretrigger(arrows, now, fine); return; } // F2 keeps the pan (issue #123).
    if (focus_ == plot::Focus::Position) { moveTrace(arrows, now, fine); return; }
    scaleKeys(arrows, now, repeated);
}
// F1: Up/Down the selected channel's V/div, Left/Right the time/div, one standard step each, in RUN
// and HOLD alike. A held record cannot be re-acquired: they stage the next capture (no relay
// switches, no new arm; RUN applies them) and the record is shown at them (followNextCapture,
// issues #7, #93). Map the V/div and time/div arrows here, including raw keys replayed after Auto Setup.
// Pace held scale arrows to about two steps per second (issue #280).
// The held FFT uses the original Left/Right keys to zoom its bins.
void ApplicationController::scaleKeys(uint32_t keys, uint32_t now, uint32_t repeated) {
    const bool held = data_.scopeHeld();
#if defined(OPENOSC_LITE)
    keys = scaleRepeat_.filter(keys & ~repeated, keys & repeated, now);
#else
    const bool heldFft = held && view_.waveform().options().mode == plot::Mode::Spectrum;
    const uint32_t fftZoom = heldFft ? keys & (Keypad::Left | Keypad::Right) : 0;
    const uint32_t scale = keys & ~fftZoom;
    keys = fftZoom | scaleRepeat_.filter(scale & ~repeated, scale & repeated, now);
#endif
    if (!keys) return;
    uint32_t steps = scaleSteps(keys, prefs_.scope.keys.invertScale);
    if (mathSelected_ && (steps & (Keypad::Up | Keypad::Down))) {
        auto &waveform = view_.waveform();
        auto options = waveform.options();
        if (stepMathScale(options.mathView, waveform.model(), axis(steps, Keypad::Down, Keypad::Up))) {
            if (held) beginHeldView();
            waveform.configure(options);
            if (!held) queuePlotSave(now);
            dataRefresh_ = true;
            if (scopeAdjustmentsEnabled()) scopeMathScaleAdjustment(options.mathView, now);
        }
        steps &= ~uint32_t(Keypad::Up | Keypad::Down);
        if (!steps) return;
    }
#if !defined(OPENOSC_LITE)
    if (fftZoom) {
        beginHeldView();
        auto view = view_.waveform().options();
        view.zoomOut = 1; // Zooming FFT bins uses its own 1x base.
        if (fftZoom & Keypad::Right) view.zoom = std::min<uint16_t>(plot::Options::MaximumZoom, view.zoom * 2);
        if ((fftZoom & Keypad::Left) && view.zoom > 1) view.zoom /= 2;
        view_.waveform().configure(view);
        steps &= ~uint32_t(Keypad::Left | Keypad::Right);
    }
#endif
    auto request = data_.scopeRequest();
    auto &range = request.frontend.range[selectedChannel_];
    const auto previousRange = range;
    const auto previousTimebase = request.timebaseNs;
    // Ranges ascend with V/div; the factory's Up is the next range. The keys step 1-2-5 unless all
    // steps are chosen (#649); from 40 mV or 2.5 V they move on to the neighbouring 1-2-5 range.
    const bool every = prefs_.scope.keys.allScaleSteps;
    if (steps & Keypad::Up) range = scope::VoltageRanges::step(range, 1, every);
    if (steps & Keypad::Down) range = scope::VoltageRanges::step(range, -1, every);
    stepTimebase(request, steps);
    plot::XyMode::constrain(view_.waveform().options(), request);
    if (held && request.same(data_.scopeRequest())) return; // At a limit: nothing to stage.
    const unsigned source = unsigned(request.trigger.channel);
    const auto limits = request.frontend.range[source] == data_.scopeRequest().frontend.range[source]
        ? scope::TriggerLevel::Bounds{} : triggerBounds(request);
    if (!applyFollowing(request, now, held ? ScopeApply::StageIfHeld : ScopeApply::Configure, LevelIntent::Follow, limits)) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishDataTransferFirst), now);
        return;
    }
    if (held) followNextCapture(view_.waveform().model().metadata());
    if (!scopeAdjustmentsEnabled()) return;
    const auto &active = data_.scopeRequest();
    const auto activeRange = active.frontend.range[selectedChannel_];
    if (activeRange != previousRange) {
        const double scale = scope::VoltageRanges::millivolts(activeRange) / 1000.0 *
                             active.probeNumerator[selectedChannel_] / active.probeDenominator[selectedChannel_];
        scopeAdjustment(tr(TextId::ScalePerDivision), scale,
                        scope::ProbeAttenuation::unit(active.probeKind[selectedChannel_]), now, "/div", selectedChannel_);
    } else if (active.timebaseNs != previousTimebase) {
        scopeAdjustment(tr(TextId::TimePerDivision), active.timebaseNs / 1e9, "s", now, "/div");
    }
}
void ApplicationController::finishAutoStep(uint32_t now) {
    const uint32_t keys = autoStep_;
    autoStep_ = 0; // Once, whatever it does.
    if (keys && uiReady_ && !remote_ && state_.mode == MeasurementMode::Oscilloscope && !autoBusy())
        scaleKeys(keys, now, 0); // The first scale step after restoring the capture.
}
bool ApplicationController::scopeScreen() const {
    return uiReady_ && !remote_ && !recoveryPending_ && shutdown_ == Shutdown::None && state_.mode == MeasurementMode::Oscilloscope &&
#if defined(OPENOSC_LITE)
           panel_ == Panel::None && !state_.settingsOpen && !shots_.busy();
#else
           panel_ == Panel::None && !state_.settingsOpen && !shots_.busy() && !decoderScreen() && !bodeRestoring();
#endif
}
// AUTO (issue #96). Quick: a tap starts Auto Setup, a 2 s hold enters Zoom & Pan. Classic: a tap
// resets the pan, a 2 s hold starts Auto Setup. A stroke that began during Auto Setup only cancels
// it (Cancel: its release before the hold, the countdown hidden); its hold, or its release once the
// setup has ended, gives nothing, never Zoom & Pan or a new setup.
void ApplicationController::scopeAutoKeys(const KeyEvents &events, uint32_t now) {
    using Action = ScopeAutoKey::Action;
    const auto action = autoKey_.events(events, now, scopeScreen(), autoBusy());
    if (action == Action::None) return;
    const bool quick = prefs_.scope.keys.automatic == ScopeKeys::Auto::Quick;
    if (action == Action::Cancel || autoBusy()) {
        if (action != Action::Hold) cancelAuto(now); // An idle stroke's hold while a setup runs: nothing.
    } else if (action == Action::Tap) {
        if (quick) startAuto(now);
        else resetPan(now);
    } else if (quick) enterZoom(now);
    else startAuto(now);
    dataRefresh_ = true;
}
int ApplicationController::scopeAutoCountdown(uint32_t now, bool powerHeld) {
    if (powerHeld || !scopeScreen()) autoKey_.cancel(); // REL takes the stroke; a panel or another screen ends it.
    return autoBusy() ? -1 : autoKey_.percent(now); // During Auto Setup a hold does nothing.
}
const char *ApplicationController::scopeAutoHint() const {
    return prefs_.scope.keys.automatic == ScopeKeys::Auto::Quick ? tr(TextId::MsgHoldForZoomAndPan) : tr(TextId::MsgHoldForAutoSetup);
}
bool ApplicationController::scopeHoldKeys(uint32_t holds, uint32_t now) {
    holds &= Keypad::F1 | Keypad::F2 | Keypad::F3 | Keypad::F4;
    if (!holds || !scopeScreen()) return false;
    if (autoBusy() || data_.zeroBusy()) return true; // Taken: the stroke is spent, nothing happens.
    followShownChannel();
    syncCursorFocus();
    const auto key = holds & Keypad::F1 ? ScopeKeys::F1 : holds & Keypad::F2 ? ScopeKeys::F2 :
                     holds & Keypad::F3 ? ScopeKeys::F3 : ScopeKeys::F4;
    const auto destination = prefs_.scope.keys.destination(key);
#if OPENOSC_PLUGINS
    if (destination == ScopeKeys::Shortcut::Plugin && PluginDisplay::instance().key(unsigned(key) + 1)) return true;
#endif
    runShortcut(destination, now);
    dataRefresh_ = true;
    return true;
}
// CHANNEL on the page and row of an editor row (ui::ChannelEditor::Row).
void ApplicationController::openChannel(unsigned row) {
    channelEditor_.begin(data_.scopeRequest(), view_.waveform().options(), selectedChannel_);
    channelEditor_.channelView(view_.channelView());
    const auto page = ui::ChannelMenu::pageOf(row);
    scopePage_ = uint8_t(page);
    probeShortcut_ = false; // The Probe shortcut's list ends on the Probe row, as a MENU on it.
    const auto menu = channelMenu(page);
    const unsigned index = menu.index(row);
    openPanel(Panel::Channel, menu, index < menu.count() ? index : 0);
}
void ApplicationController::openProbe(uint32_t now) {
    openChannel(ui::ChannelEditor::Probe);
    auto menu = channelMenu(ui::ChannelMenu::Page::Root);
    fieldKeys(Keypad::Menu, menu, now); // Its choices open: Up/Down, MENU takes one, F4 keeps the ratio.
}
void ApplicationController::runShortcut(ScopeKeys::Shortcut destination, uint32_t now) {
    using Shortcut = ScopeKeys::Shortcut;
    beginScopeMenu(); // Back from any editor opened by a shortcut returns to the waveform.
#if defined(OPENOSC_LITE)
    switch (destination) { // The holds are fixed (ScopeKeys::Defaults).
    case Shortcut::Probe:
        if (mathSelected_) openMath();
        else openProbe(now);
        return;
    case Shortcut::Home: resetView(true, now); return;
    case Shortcut::Midpoint: triggerMidpoint(now, true); return; // Level and pretrigger to 50% (#123).
    case Shortcut::Cursors: openDisplaySection(plot::Controls::Group::Cursors); return; // Back: the Cursor card.
    default: return;
    }
#else
    switch (destination) {
    case Shortcut::Probe: case Shortcut::Coupling:
        if (mathSelected_) openMath();
        else if (destination == Shortcut::Coupling) toggleScopeCoupling(now);
        else openProbe(now);
        return;
    case Shortcut::Home: case Shortcut::ZoomPan: resetView(destination == Shortcut::Home, now); return;
    case Shortcut::Midpoint: triggerMidpoint(now, true); return; // Level and pretrigger to 50% (#123).
    case Shortcut::Measurements: openMeasurements(); return;
    case Shortcut::Acquisition: case Shortcut::RecordMemory:
        openAcquisition(destination == Shortcut::RecordMemory ? ui::AcquisitionEditor::Memory : ui::AcquisitionEditor::Timebase);
        return;
    case Shortcut::Recorder: openRecorder(now); return; // As HOLD + MODE, with the same refusals.
    case Shortcut::Decoder: openDecoder(0); return; // On Protocol, as from Analyze.
    case Shortcut::Interleave: // Settings > Device > Performance, where the board has that control.
        state_.settingsOpen = true;
        settingsMenu_.open(ui::SettingsPage::Performance, ui::SettingsAction::Interleave);
        navigator_.reset(settingsMenu_.selected());
        showSettings();
        return;
    case Shortcut::Cursors: // Cursor settings: Analyze > Display > Cursor settings, its section only (Back: the Cursor card).
        openDisplaySection(plot::Controls::Group::Cursors);
        return;
#if OPENOSC_PLUGINS
    case Shortcut::Plugin: openPlugins(now); return; // None that takes keys runs: the card says why.
#endif
    case Shortcut::Count: return;
    }
#endif
}
// An explicit reset: Home view centres both zero lines too (as Analyze > Center channels);
// both reset the zoom to 1x and the pan to the trigger reference at the time/div in force. In HOLD it
// is also the view RUN returns to, unlike exploring the record.
bool ApplicationController::resetView(bool home, uint32_t now) {
    const bool held = data_.scopeHeld();
    if (held) beginHeldView();
    if (home && !centerChannels(now)) return false;
    if (home) {
        auto options = view_.waveform().options();
        options.mathView = {};
        view_.waveform().configure(options);
        if (heldViewActive_) heldView_.mathView = {};
    }
    homeZoom(now);
    view_.notify(Tooltip::Done, home ? tr(TextId::ResetHomeView) : tr(TextId::MsgZoomAndPanReset), now);
    dataRefresh_ = true;
    return true;
}
void ApplicationController::homeZoom(uint32_t now, bool keepZoom) {
    auto options = view_.waveform().options();
    bool changed = plot::ViewZoom::reset(options, keepZoom);
    if (changed) view_.waveform().configure(options);
    if (heldViewActive_) {
        changed |= plot::ViewZoom::reset(heldView_, keepZoom);
        // A successful Auto Setup takes the displayed zoom into RUN, including from a held record.
        if (keepZoom && (heldView_.zoom != options.zoom || heldView_.zoomOut != options.zoomOut)) {
            heldView_.zoom = options.zoom;
            heldView_.zoomOut = options.zoomOut;
            changed = true;
        }
    }
    if (changed) queuePlotSave(now);
    dataRefresh_ = true;
}
void ApplicationController::enterZoom(uint32_t now) {
    const auto &model = view_.waveform().model();
    if (!plot::ViewZoom::available(view_.waveform().options(), model)) {
        view_.notify(Tooltip::Unavailable, model.hasFrame() && model.metadata().rolling ? tr(TextId::MsgZoomAndPanNotInRoll) : tr(TextId::MsgZoomAndPanNeedsAYT), now);
        return;
    }
    if (focus_ != plot::Focus::Zoom) zoomReturn_ = focus_;
    setScopeFocus(plot::Focus::Zoom);
}
void ApplicationController::leaveZoom() {
    setScopeFocus(zoomReturn_ == plot::Focus::Zoom ? plot::Focus::Scale : zoomReturn_);
    syncCursorFocus(); // A cursor line that is no longer drawn: Scale.
}
void ApplicationController::syncZoomFocus() {
    if (focus_ == plot::Focus::Zoom && !plot::ViewZoom::available(view_.waveform().options(), view_.waveform().model())) leaveZoom();
}
// Up/Down zoom, Left/Right pan (Settings > Display > Pan direction): the view only. In HOLD they
// explore the retained record (RUN returns the view from before HOLD); in RUN the view is kept.
void ApplicationController::zoomKeys(uint32_t arrows, uint32_t now, bool fine) {
    const int vertical = axis(arrows, Keypad::Down, Keypad::Up);
    if (!vertical) { moveTrace(arrows, now, fine); return; }
    const auto &model = view_.waveform().model();
    if (!viewFollows()) { if (fine) view_.notify(Tooltip::Unavailable, tr(TextId::MsgNoRecordToZoom), now); return; } // As moveTrace.
    auto options = view_.waveform().options();
    const auto step = plot::ViewZoom::step(options, vertical, model);
    if (step == plot::ViewZoom::Step::Unavailable) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgZoomAndPanNeedsAYT), now); return; }
    if (step == plot::ViewZoom::Step::Limit) { view_.notify(Tooltip::Unavailable, vertical > 0 ? tr(TextId::MsgMaximumZoom) : tr(TextId::MsgMinimumZoom), now); return; }
    const bool held = data_.scopeHeld();
    if (held) beginHeldView(); // Before the change: what RUN returns to.
    view_.waveform().configure(options);
    if (!held) queuePlotSave(now);
    dataRefresh_ = true;
}
} // namespace openosc
