#include "openosc/application/controller.hpp"
#include "openosc/application/plugin_display.hpp"
#include "openosc/application/theme_browser.hpp"
#include "openosc/ui/editors/theme_list.hpp"
#include <climits>
#include "openosc/i18n/text.hpp"
#include "openosc/decode/table_text.hpp"
#include "openosc/ui/scope/column_cache.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/platform/clocks.hpp"
#include "openosc/ui/fps_trials.hpp"
#if defined(__arm__)
#include "openosc/companion/link.hpp"
#endif
#include <cstdio>
#include <cstring>

namespace openosc {
namespace {
// While a selected function is awaited (boot, restore, SCPI), the chip's old reading is not shown.
const dmm::Result &visibleReading(const dmm::Result &reading, dmm::Function selecting) {
    static const dmm::Result none{};
    return selecting != dmm::Function::Unknown ? none : reading;
}
} // namespace
// The function a running selection awaits, unless a HOLD keeps a reading.
dmm::Function ApplicationController::meterSelecting() const {
    const auto &meter = data_.meter();
    return data_.dmmSelectionStatus() == DataStatus::Busy && !meter.holding() ? meter.awaited() : dmm::Function::Unknown;
}
bool ApplicationController::inactiveWirelessPage() const {
#if defined(__arm__)
    return panel_ == Panel::Companion && !companion::link().engaged();
#else
    return false;
#endif
}
// Full-rate capture restarts under a large redraw, or while a host enumerates, have coincided with
// USB33RDY dips and bus resets on the device (cause not established). A hidden trace needs no new
// frames, and such a record takes under a millisecond when one is asked for, so those restarts wait.
// A calibration consumes records behind its opaque page: a zero is never hidden; the interleave
// offset measurement neither, nor held by the settle window its own confirmation left. Both still
// wait while a host enumerates (bounded; a measurement past its deadline ends as Timeout).
void ApplicationController::pauseHiddenCapture(uint32_t now, bool enumerating) {
    const bool wirelessIdle = inactiveWirelessPage();
    const bool measuring = data_.interleaveMeasurement().active()
#if OPENOSC_BOARD == 703
        || (panel_ == Panel::InterleaveMatch && interleaveMatch_.step() == calibration::InterleaveMatchWizard::Step::Measuring)
#endif
        || panel_ == Panel::GainMatch // Live capture is the wizard's source.
#if !defined(OPENOSC_LITE)
        || (recorder_ && recorderLive() && state_.mode == MeasurementMode::Oscilloscope)
        || bodeRunning() // A sweep takes records behind its own plot.
#endif
        || pluginReadsScope()
        ;
    if (uiReady_ && view_.overlayActive() && !wirelessIdle && !data_.zeroBusy() && !measuring && !autoBusy() &&
        data_.scopeRequest().trigger.mode == scope::TriggerMode::Auto) hiddenAt_ = now;
    const bool settling = (!measuring && !wirelessIdle && uint32_t(now - hiddenAt_) < OverlaySettleMs) || enumerating;
    const bool pause = state_.mode == MeasurementMode::Oscilloscope ? settling : data_.parallel() && enumerating;
#if defined(OPENOSC_LITE)
    data_.pauseCapture(pause && data_.fullRateCapture(), now);
#else
    const bool readingFile = recorder_ && !recorderLive() && !data_.scopeRecording();
    data_.pauseCapture(readingFile || (pause && data_.fullRateCapture()), now);
#endif
}
// The level belongs to the next capture; its marker sits on the scale of the record on screen.
void ApplicationController::showTrigger(const scope::FrameMetadata *shown) {
    const auto &trigger = data_.scopeRequest().trigger;
    const unsigned source = unsigned(trigger.channel);
    const auto &settings = data_.scopeMetadata().channels[source];
    const auto threshold = trigger.comparatorLevel();
    view_.waveform().trigger(trigger.channel, shown ? scope::TriggerLevel::inFrame(threshold, settings, shown->channels[source]) : double(threshold));
    // Each refresh and frame: a new source, mode, invert or scale (also staged in HOLD) leaves the limit.
    view_.waveform().triggerLimit(triggerLimit(data_.scopeRequest()));
    view_.scopeTrigger(trigger, settings);
}
// One decision for F1-F4's captions, from what the key handlers act on: Remote locks every local
// key; rows (settings, panels, gain) go Back, or Cancel the field being edited; a confirmation and a
// calibration Cancel; the image list Deletes (when there is an image) and goes Back, the preview also
// changes its size (F2); the generator's panels keep their own keys. Nothing in front: the screen's.
void ApplicationController::refreshSoftKeys() {
#if !defined(OPENOSC_LITE)
    if (recorder_) return;
#endif
    if (!uiReady_) return;
    // The live screen owns its cards. Avoid building a default key set on every frame.
#if defined(OPENOSC_LITE)
    if (!remote_ && !state_.settingsOpen && panel_ == Panel::None) {
#else
    if (!remote_ && !state_.settingsOpen && panel_ == Panel::None && !decoderScreen()) {
#endif
        view_.softKeys(nullptr);
        return;
    }
    using Keys = ui::SoftKeys;
    const bool editing = navigator_.mode() != ui::PropertyNavigator::Mode::Browse;
    Keys keys;
    if (remote_) keys = Keys::locked();
    else if (state_.settingsOpen) keys = settingsSoftKeys();
    else if (panel_ == Panel::Confirmation) keys = Keys::cancel("");
    else if (panel_ == Panel::Zero) keys = editing ? Keys::list(true) : Keys::cancel(TextId::CalibrationKey);
    else if (panel_ == Panel::InterleaveMatch || panel_ == Panel::GainMatch) keys = Keys::cancel("");
#if !defined(OPENOSC_LITE)
    else if (panel_ == Panel::Bode && view_.bode().visible()) {
        // Run waits for a restore still unconfirmed (a ZT706S acknowledge): no sweep over it.
        keys.keys[0] = bodeRunning() ? ui::SoftKey{TextId::MsgStop, TextId::MsgSweep, true} : ui::SoftKey{TextId::MsgRun, TextId::MsgSweep, !bodeRestoring()};
        keys.keys[1] = {TextId::MsgSetup, "", !bodeRunning()};
        // F3 names the view it goes to: Results and Table back to the plot; the plot's graphs, then the table.
        const auto &shown = view_.bode().data();
        const TextId next = shown.results || shown.cursor.table ? TextId::BodePlot : shown.graphs == ui::BodeGraphs::Both ? TextId::BodeGain
            : shown.graphs == ui::BodeGraphs::Gain ? TextId::BodePhase : TextId::MsgTable;
        keys.keys[2] = ui::SoftKey{next, TextId::MsgView, true};
        keys.keys[3] = {TextId::MsgExit, TextId::MsgBode, true};
    }
#endif
    else if (panel_ == Panel::Images) keys = imageSoftKeys();
#if !defined(OPENOSC_LITE)
    else if (panel_ == Panel::Captures) keys = captureSoftKeys();
    else if (panel_ == Panel::Sessions) keys = sessionSoftKeys();
    else if (panel_ == Panel::QcFiles) keys = qcFilesSoftKeys();
    else if (panel_ == Panel::QcStatistics) keys = qcStatisticsSoftKeys();
    else if (panel_ == Panel::AwgFiles) keys = awgSoftKeys();
#endif
    else if (panel_ == Panel::Generator || panel_ == Panel::Frequency) {
        using Generator = ui::GeneratorKeys::Panel;
        ui::GeneratorKeys generator;
        if (panel_ == Panel::Frequency) generator = {Generator::Frequency, true, frequencyEditor_.unit()};
#if defined(OPENOSC_LITE)
        else generator = {generatorEditor_.wave() ? Generator::Wave : Generator::Params, editing, nullptr};
#else
        else generator = {generatorEditor_.wave() ? Generator::Wave : generatorEditor_.page() == ui::GeneratorEditor::Page::Program ? Generator::Program : Generator::Params, editing, nullptr};
#endif
        view_.softKeys(&view_.generatorKeys(generator));
        return;
#if defined(__arm__)
    } else if (panel_ == Panel::Companion && companionSoftKeys(keys)) {
#endif
#if OPENOSC_PLUGINS
    } else if (panel_ == Panel::Plugins) { keys = pluginSoftKeys();
#endif
#if !defined(OPENOSC_LITE)
    } else if (panel_ == Panel::Themes) { // F1 deletes the theme framed; F3 puts back the one in force, F4 keeps the one shown.
        keys = Keys::list(false);
        if (themeBrowser_ && !themeBrowser_->loading) {
            const ui::ThemeList list(themeBrowser_->catalog, UINT_MAX);
            if (list.theme(navigator_.row())) keys.keys[0] = {TextId::MsgDelete, "", true}; // Empty on Built-in, Reload.
            keys.keys[2] = {TextId::Cancel, "", true};
            keys.keys[3] = {TextId::ThemeKeep, "", true};
        }
#endif
    } else if (panel_ != Panel::None) keys = Keys::list(editing);
#if !defined(OPENOSC_LITE)
    else { // Decoder: Protocol, View, Jump (HOLD only), then Off or Detail back.
        static constexpr TextId views[] = {TextId::DecodeViewWave, TextId::DecodeViewSplit, TextId::MsgTable};
        const auto &d = decoder_.settings();
        keys.keys[0] = {TextId::MsgProtocol, ui::DecoderProperties::protocolName(d.protocol), true};
        keys.keys[1] = {TextId::MsgView, views[unsigned(d.view) < 3 ? unsigned(d.view) : 0], true};
        keys.keys[2] = {TextId::MsgJump, data_.scopeHeld() ? ui::TextRef("HOLD") : ui::TextRef(TextId::MsgHoldOnly), data_.scopeHeld()};
        keys.keys[3] = decoderDetail_ ? ui::SoftKey{TextId::Back, TextId::MsgTable, true} : ui::SoftKey{TextId::Off, TextId::AnalyzeDecoder, true};
    }
#endif
    if (!remote_ && !state_.settingsOpen) meterSoftKeys(keys); // DMM Measurement's first page: F1 Log, F2 Digits.
    if (!remote_ && !state_.settingsOpen) scopeSoftKeys(keys); // Channel, Trigger, Analyze: F1 Measure, F2 Probe, Level 50%, Cursors.
    if (!remote_ && !state_.settingsOpen && (atScopeMenuRoot() || atMeterMenuRoot())) keys.keys[2] = {TextId::SettingsPath, "", true}; // F3 Settings.
    view_.softKeys(&keys);
}
// As imageKeys: F4 always (Back to the list, or out of it); F2 only in the preview (Full 1:1 or Fit);
// F3 with an image, not while the list is being cleared.
ui::SoftKeys ApplicationController::imageSoftKeys() const {
    ui::SoftKeys keys;
    const bool viewing = imageShowing_ || imageReader_.busy(), idle = !images_.clearing();
    if (viewing && idle) keys.keys[1] = imageFullSize_ ? ui::SoftKey{TextId::MsgFit, "", true} : ui::SoftKey{TextId::MsgFull, "1:1", true};
    if (images_.count() && idle) keys.keys[2] = {TextId::MsgDelete, "", true};
    keys.keys[3] = {TextId::Back, "", true};
    return keys;
}
#if !defined(OPENOSC_LITE)
void ApplicationController::meterHoldWord(char *output, size_t capacity) const {
    const auto &meter = data_.meter();
    if (meter.held()) { if (capacity) output[0] = 0; return; } // The manual or the DMM's own HOLD: "HOLD".
    meter.holdCycle().indicator(data_.nowUs(), output, capacity);
}
#endif
// While the display waits on DMA2D (RenderIdle, no LVGL): the newest frame not yet shown, looked
// at without being taken, has its columns reduced into the ColumnCache the projection then uses.
void ApplicationController::prepareColumns() {
    if (!rendering_ || state_.mode != MeasurementMode::Oscilloscope || panel_ != Panel::None || state_.settingsOpen || !uiReady_ ||
        data_.scopeHeld() || !view_.traceDrawn()) return;
    const auto &model = view_.waveform().model();
#if !defined(OPENOSC_LITE)
    if (model.storage().persistence.phosphor() && model.phosphorMask()) return;
#endif
    if (!ahead_.valid()) {
        if (!data_.acquireScope(ahead_, false)) return;
    }
    if (model.hasFrame() && ahead_.view().metadata().sequence == model.metadata().sequence) {
        ahead_.release(); // Already shown: do not reduce it again or hold up publication of the next frame.
        return;
    }
    plot::applicationColumns().prepare(ahead_.view(), model.options(), model.viewport().width, model.viewport().height);
}
// Each entry to the Scope without a factory record asks once that the defaults be said; a notice already
// on show (a boot message, another action's) is never replaced: this one follows when it has gone.
void ApplicationController::nominalNotice(uint32_t now) {
    const bool scope = state_.mode == MeasurementMode::Oscilloscope;
    if (scope && !scopeShown_) nominalNoticeDue_ = data_.scopeNominal();
    if (!scope) nominalNoticeDue_ = false;
    scopeShown_ = scope;
    if (!nominalNoticeDue_ || !uiReady_ || view_.toastShowing()) return;
    view_.notify(Tooltip::Critical, tr(TextId::MsgFactoryCalibrationUnavailableDefaults), now);
    nominalNoticeDue_ = false;
}
// Bode (#72): the sweep's own service takes its records. Settings and these panels: no readouts, no
// decoder, no trace meanwhile.
bool ApplicationController::scopeDataPaused() const {
#if defined(OPENOSC_LITE)
    return state_.settingsOpen || panel_ == Panel::Images || panel_ == Panel::Zero ||
           panel_ == Panel::InterleaveMatch || panel_ == Panel::GainMatch;
#else
    return state_.settingsOpen || panel_ == Panel::Images || panel_ == Panel::Captures || panel_ == Panel::Sessions || panel_ == Panel::QcFiles ||
           panel_ == Panel::AwgFiles || panel_ == Panel::Zero || panel_ == Panel::InterleaveMatch ||
           panel_ == Panel::GainMatch || panel_ == Panel::Bode;
#endif
}
bool ApplicationController::liveTrace() const {
    if (state_.mode != MeasurementMode::Oscilloscope || panel_ != Panel::None || state_.settingsOpen || !view_.traceDrawn() ||
#if defined(OPENOSC_LITE)
        data_.scopeHeld() || data_.scopeRequest().rolling() || autoBusy() || data_.zeroBusy())
#else
        data_.scopeHeld() || data_.scopeRequest().rolling() || decoder_.settings().enabled || autoBusy() || data_.zeroBusy())
#endif
        return false;
    const auto &options = view_.waveform().options();
    return options.mode == plot::Mode::Time && !options.graded() && !options.persistenceMs;
}
void ApplicationController::displayData(uint32_t now) {
#if !defined(OPENOSC_LITE)
    if (recorder_) return;
#endif
    refreshSoftKeys();
    nominalNotice(now);
    const bool rolled = uint32_t(now-fpsAt_) >= 1000; // FPS over each second, whatever is shown.
    if (rolled) {
        const uint32_t flushes=display_.flushes();
        fps_ = (flushes-fpsFlushes_)*1000/uint32_t(now-fpsAt_);
        fpsFlushes_=flushes; fpsAt_=now;
    }
    if (prefs_.showFps == 2) { // The sample rate in Scope, redrawn when it changes (a time/div at once).
        const auto rate = data_.scopeMetadata().samplesPerSecond;
        const double shown = state_.mode == MeasurementMode::Oscilloscope && rate.valid() ? rate.value() : 0;
        if (shown != counterRate_ || counterStale_) {
            char text[20];
            const bool ok = shown > 0 && plot::Format::quantity(shown, "S/s", text, sizeof text, 3);
            view_.counter(ok, ok ? text : "");
            counterRate_ = shown; counterStale_ = false;
        }
    } else if (rolled || counterStale_) { view_.fps(prefs_.showFps != 0, fps_); counterStale_ = false; }
    view_.generatorActive(data_.generator().enabled());
    if (ClockControl::changes() != clockChanges_) { clockChanges_ = ClockControl::changes(); clockMode_ = ClockControl::activeMode(); }
    view_.clockProfile(prefs_.clockIndicator != 0, clockMode_); // Redraws only on a change of its own.
    // The DAC stream halves the capture's maximum rate: said once as it starts (output on, PWM to DAC,
    // a Dedicated square below 1 kHz, a startup restore); the Scope's GEN note keeps ", ADC max /2".
    const bool captureHalved = data_.generatorLoadsBus();
#if defined(OPENOSC_LITE)
    if (captureHalved && !captureHalvedNoticed_ && uiReady_)
#else
    if (captureHalved && !captureHalvedNoticed_ && uiReady_ && panel_ != Panel::Bode)
#endif
        view_.notify(Tooltip::Advisory, tr(TextId::MsgGenOnDacScopeMaxSampleRate), now);
    captureHalvedNoticed_ = captureHalved;
#if defined(OPENOSC_LITE)
    if (state_.mode == MeasurementMode::Oscilloscope) {
#else
    if (state_.mode == MeasurementMode::Oscilloscope && panel_ != Panel::Bode) {
#endif
        view_.scopeTriggerState(data_.scopeRequest().trigger.mode, data_.scopeWaiting());
        view_.scopeCounters(data_.scopeCounters());
        view_.scopeAutoSetup(autoBusy());
        view_.scopeCalibrating(data_.zeroBusy());
    }
    if (state_.mode == MeasurementMode::Multimeter && !state_.settingsOpen && panel_ == Panel::None &&
        uint32_t(now - meterBarAt_) >= 8) {
        meterBarAt_ = now;
        const auto &meter = data_.meter();
        view_.multimeterBar(visibleReading(meter.gaugeReading(), meterSelecting()), meter.status(data_.nowUs(), 2000000), &meter.relative(), now);
    }
    if (state_.mode != MeasurementMode::Oscilloscope) readouts_.reset(data_); // Left the Scope: nothing kept.
    // GD32 plain Y-T can offer a capture sooner when drawing keeps up.
    // Density and the other views keep their own cadence.
#ifdef OPENOSC_GD32H737
    const auto &shownOptions = view_.waveform().options();
    const bool plainTime = shownOptions.mode == plot::Mode::Time && !data_.scopeRequest().rolling();
    const unsigned scopeInterval = shownOptions.graded() ? 15
                                   : plainTime ? FpsTrials::scopeIntervalMs() : FpsTrials::ScopeMs;
#else
    const unsigned scopeInterval = view_.waveform().options().graded() ? 15 : FpsTrials::ScopeMs;
#endif
    const unsigned interval = panel_ != Panel::None ? 40 : state_.mode == MeasurementMode::Oscilloscope ? scopeInterval
                              : state_.mode == MeasurementMode::Multimeter ? 10 : 40;
    // The live trace takes a record accepted after the one it shows as soon as LVGL has drawn that
    // one (TracePacing). The interval still paces this pass while the view waits for a record.
    const bool following = FpsTrials::followsDrawing();
    const bool live = following && liveTrace();
    if (live) tracePacing_.follow(display_.presented(), display_.refreshOwed(), now);
    const bool early = live && tracePacing_.next(data_.scopeFrameSequence());
    if (uint32_t(now - dataAt_) < interval && !early) {
#if !defined(OPENOSC_LITE)
        // Without a trace the decoder is a Roll record's only reader. The store copies each Roll snapshot in
        // the background on the same 16 ms cadence and withdraws one nobody read, so a feed tied to the
        // refresh can miss every record (GitHub #549). An idle decoder takes each accepted record at once;
        // the table keeps the refresh interval.
        if (state_.mode == MeasurementMode::Oscilloscope && !scopeDataPaused() && !view_.traceDrawn() &&
            decoder_.settings().enabled && data_.scopeRequest().rolling() && !data_.scopeHeld() && !decoder_.running() &&
            data_.scopeFrameSequence() != decoderOffered_)
            feedDecoder();
#endif
        return;
    }
    if (scopeDataPaused()) {
        readouts_.suspend(data_); // Not serviced while this lasts: no background lease is kept.
        dataAt_ = now;
        if (state_.mode == MeasurementMode::Oscilloscope) {
#if defined(OPENOSC_LITE)
            view_.captureStatus(data_.status(), data_.scopeHeld());
#else
            if (panel_ != Panel::Bode) view_.captureStatus(data_.status(), data_.scopeHeld());
#endif
        } else if (state_.mode == MeasurementMode::Multimeter) {
            const auto &meter = data_.meter();
#if defined(OPENOSC_LITE)
            view_.multimeterStatus(visibleReading(meter.displayed(), meterSelecting()), meter.holding(), meter.status(data_.nowUs(), 2000000), meter.relative().active());
#else
            char word[sizeof lastMeterHoldWord_];
            meterHoldWord(word, sizeof word);
            view_.multimeterStatus(visibleReading(meter.displayed(), meterSelecting()), meter.holding(), meter.status(data_.nowUs(), 2000000), meter.relative().active(), word);
#endif
        } else view_.generatorStatus(data_.generator().snapshot());
        return;
    }
    if (state_.mode == MeasurementMode::Oscilloscope) {
        auto options=view_.waveform().options();
        // Auto trials briefly release HOLD. Keep its view until Auto succeeds or returns to it.
        if (!(heldViewActive_ && autoBusy())) {
            if (heldViewActive_ && data_.scopeHoldReleases()!=heldViewRelease_) {
                options.restoreHeldView(heldView_);
                view_.waveform().configure(options); heldViewActive_=false; dataRefresh_=true;
            }
            followNextCapture(view_.waveform().model().metadata()); // A timebase or channel change staged by keys, a menu or a host.
        }
        options=view_.waveform().options();
        // The next capture's settings do not change what a held record contains.
        if (options.showsSpectrum() && !channelShown(options.spectrum.channel) && channelShown(options.spectrum.channel ^ 1)) {
            options.spectrum.channel ^= 1;
            view_.waveform().configure(options);
        }
        if (options.cursors.voltage && !channelShown(options.cursors.channel) && channelShown(options.cursors.channel^1)) {
            auto cursors=options.cursors; cursors.channel^=1;
            view_.cursorLines(cursors); queuePlotSave(now);
        }
        followShownChannel();
        if (options.mode==plot::Mode::XY && (!channelShown(0) || !channelShown(1))) {
            options.mode=plot::Mode::Time; view_.waveform().configure(options);
            view_.notify(Tooltip::Advisory, tr(TextId::MsgXyNeedsCh1Ch2YTActive),now);
        }
        if (dataRefresh_) {
            auto next = data_.scopeMetadata();
            const auto &request = data_.scopeRequest();
            next.timebaseNs = request.timebaseNs; // The metadata keeps the running capture's until it restarts.
            const auto &model = view_.waveform().model();
            showTrigger(model.hasFrame() ? &model.metadata() : nullptr);
            view_.scopeContext(selectedChannel_,focus_,prefs_.panReverse != 0, mathSelected_);
            view_.scopeSettings(next,selectedChannel_);
            syncCursorFocus();
            syncZoomFocus(); // X-Y, FFT or Roll now: Back to the card Zoom & Pan came from.
        }
        {
            const auto &options = view_.waveform().options();
            char text[40];
            // A new clock profile or Scope entry (counterEpoch_) starts the mean again (S13). The profile as
            // read above on its last change (clockMode_), not an RCC read every pass.
            const auto counters = data_.scopeCounters();
            const unsigned source = options.counter.source ? options.counter.source - 1U : 0;
            const auto estimate = options.counter.estimate && view_.waveform().model().hasFrame()
                ? plot::CounterEstimate::of(counters.channels[source], readouts_.shown(), source) : plot::CounterEstimate::Value{};
            counterText_.update(counters, options.counter, text, sizeof text, clockMode_ | counterEpoch_ << 8, estimate);
            const bool room = options.mode == plot::Mode::Time; // X-Y and FFT label that corner.
            view_.waveform().counter(room ? text : "", view_.waveform().palette().channel(source));
        }
        if (!view_.traceDrawn()) { // A menu over the Scope, or Decoder only (plan §4.4).
            view_.scopeGenerator(data_.generator().snapshot(), captureHalved);
            // No projection and no readouts without a trace; the decoder still takes the record.
            readouts_.suspend(data_); dataAt_=now;
#if !defined(OPENOSC_LITE)
            if (!pluginStream() && decoder_.settings().enabled) feedDecoder();
            else
#endif
            if (panel_ == Panel::Companion && (inactiveWirelessPage() || data_.frameHosts().demanding(now))) {
                // The menu has no display reader. A single-slot capture can reuse the arena once the
                // host has taken its record, passed over it with RUN, or stopped asking for it.
                data_.skipScopeDisplayFrame();
            } else if (pluginRecordDone()) data_.skipScopeDisplayFrame(); // As the panel above: the next one, please.
#if !defined(OPENOSC_LITE)
            showDecoder(now);
#endif
            if (view_.overlayActive()) { // Its status pill stays on show: RUN or HOLD changed from the menu (#757).
                view_.captureStatus(data_.status(), data_.scopeHeld());
                return;
            }
            if (dataRefresh_ || lastScopeStatus_ != data_.status() || lastScopeHold_ != data_.scopeHeld()) {
                view_.captureStatus(data_.status(), data_.scopeHeld());
                lastScopeStatus_ = data_.status(); lastScopeHold_ = data_.scopeHeld();
            }
            dataRefresh_ = false;
            return;
        }
        scope::FrameLease frame;
        // Nothing newer to show while Normal or Single waits: a moved view projects its record again.
        const auto &shown = view_.waveform().model();
        // The live trace keeps a projection LVGL has not drawn yet: the next record is taken once
        // that frame is presented, so every record taken is shown. A changed view, HOLD or status
        // is projected at once.
        const bool keep = live && tracePacing_.pending() && !dataRefresh_ && !shown.needsFrame() &&
                          lastScopeHold_ == data_.scopeHeld() && lastScopeStatus_ == data_.status();
#if defined(OPENOSC_LITE)
        if (!keep && (data_.acquireScope(frame) || (shown.needsFrame() && shown.hasFrame() && data_.acquireShownScope(frame, shown.metadata())))) {
#else
        if (!keep && (scopeFrame(frame) || (shown.needsFrame() && shown.hasFrame() && data_.acquireShownScope(frame, shown.metadata())))) {
#endif
            const auto sequence = frame.view().metadata().sequence;
            if (dataRefresh_ || lastScopeSequence_ != sequence || lastScopeHold_ != data_.scopeHeld() ||
                lastScopeStatus_ != data_.status() || view_.waveform().needsFrame()) {
                dataAt_ = now;
                followNextCapture(frame.view().metadata());
                showTrigger(&frame.view().metadata());
                view_.capture(frame.view(), data_.scopeHeld(), selectedChannel_, data_.status());
                if (following) tracePacing_.projected(sequence, display_.presented(), now);
                if (live) display_.refreshSoon(); // Drawn when the back buffer is free.
                lastScopeSequence_ = sequence;
                lastScopeHold_ = data_.scopeHeld();
                lastScopeStatus_ = data_.status();
            } else if (data_.scopeHeld())
                dataAt_ = now;
        } else if (dataRefresh_ || lastScopeStatus_ != data_.status()) {
            view_.captureStatus(data_.status(), data_.scopeHeld());
            lastScopeStatus_ = data_.status();
        }
        // An edit can discard the raw record. Move its cached traces, and keep that
        // position if HOLD is waiting for the replacement. Staged settings are for the next RUN; without
        // a record HOLD has only them to show (GitHub #777).
        view_.previewScopeWindow();
        if (!data_.scopeHoldPending() || frame.valid()) {
            const bool own = (data_.scopeHeld() && shown.hasFrame()) || autoBusy() || data_.zeroBusy();
            view_.previewScopePositions(own ? nullptr : &data_.scopeMetadata(), &data_.scopeRequest().trigger);
        }
        // The delay and zoom factor depend on the record actually displayed, including the first frame.
        view_.scopeGenerator(data_.generator().snapshot(), captureHalved);
#if !defined(OPENOSC_LITE)
        showDecoder(now); // After the trace took its record: the annotations and the table are of it.
#endif
#if OPENOSC_PLUGINS
        // As are a plugin's curve, marks and numbers. An open list that names it follows its start and stop.
        if (PluginDisplay::instance().scope(view_, data_.scopeHeld(), now) && (panel_ == Panel::Measurements || panel_ == Panel::Display))
            showScopeMenu();
#endif
        // While the projection is kept the store may hold a newer record: no Record job starts on it.
        readouts_.service(data_, view_, plot::CounterEstimate::selection(state_.scope.measurements, view_.waveform().options().counter), now, !keep);
    } else if (state_.mode == MeasurementMode::Multimeter) {
        dataAt_ = now;
        const auto &meter = data_.meter();
        const auto status = meter.status(data_.nowUs(), 2000000);
#if !defined(OPENOSC_LITE)
        // The hold mode's word on the pill: its change is the capture's confirmation (WAIT -> HOLD,
        // A-WAIT -> A-HOLD, a new reading under A-HOLD), nothing over the reading or the keys, no
        // sound; a countdown second redraws only the pill.
        char word[sizeof lastMeterHoldWord_];
        meterHoldWord(word, sizeof word);
#endif
        const auto selecting = meterSelecting(); // Its sign over an empty reading.
        const auto &reading = visibleReading(meter.displayed(), selecting);
        const auto &gauge = visibleReading(meter.gaugeReading(), selecting);
#if !defined(OPENOSC_LITE)
        const double charge = meter.charge().coulombs(); // The charge remains live when the main digits are held.
#endif
        // The voltage on the probes now, whatever the digits hold (a HOLD, a selection under way).
        const bool warning = meterWarning_.update(prefs_.meter.voltageWarning, meter.latest());
#if defined(OPENOSC_LITE)
        if (dataRefresh_ || lastMeterSequence_ != reading.sequence || lastMeterGaugeSequence_ != gauge.sequence ||
            lastMeterSelecting_ != selecting || lastMeterHold_ != meter.holding() || lastMeterStatus_ != status || lastMeterWarning_ != warning) {
            const auto &settings = prefs_.meter;
            const ui::MeterContext context{&meter.statistics(), &meter.relative(), settings.display, bool(settings.statistics),
                                           settings.shownFace(), settings.shownPalette(), bool(settings.bar), selecting,
                                           settings.barUnit, settings.largeReading, warning, settings.voltageWarningColor};
#else
        const bool currentLoop = meter.currentLoop();
        if (dataRefresh_ || lastMeterSequence_ != reading.sequence || lastMeterGaugeSequence_ != gauge.sequence || lastMeterSelecting_ != selecting ||
            lastMeterHold_ != meter.holding() || lastMeterStatus_ != status || lastMeterCharge_ != charge || lastMeterWarning_ != warning ||
#if OPENOSC_PLUGINS
            pluginShown_ != pluginRevision() ||
#endif
            lastMeterCurrentLoop_ != currentLoop || lastQcVerdict_ != qcVerdict_ || lastQcChecks_ != qcPasses_ + qcFails_) {
            ui::MeterContext context{&meter.statistics(), &meter.history(), &meter.relative(), prefs_.meter.display,
                                          bool(prefs_.meter.statistics), prefs_.meter.shownFace(), prefs_.meter.shownPalette(),
                                          &prefs_.meter.shownAppearance(), word, bool(prefs_.meter.bar),
                                          data_.meterLogger().active() || data_.meterSession().recording(),
                                          selecting, &meter.charge(), prefs_.meter.barUnit, prefs_.meter.largeReading, meter.trendTime(data_.nowUs()),
                                          warning, prefs_.meter.voltageWarningColor, &gauge, currentLoop, prefs_.meter.currentLoop, prefs_.meter.f4, meter.trendArchive()};
            context.dbmOhms = prefs_.meter.dbm().ohms;
            context.qcActive = qc_.enabled;
            context.qcVerdict = qcVerdict_;
            if (qc_.directional && qcVerdict_ != dmm::QcVerdict::None) {
                double low, high;
                if (qc_.bounds(low, high))
                    context.qcLabel = qcVerdict_ == dmm::QcVerdict::Pass ? "OK" : tr(reading.primary.si < low ? TextId::LevelLow : TextId::LevelHigh);
            }
            if (qc_.enabled) { qcPrepare(reading); context.qcLimits = qcLimits_; context.qcCounts = qcCounts_; context.qcTag = qcTag_; }
#endif
#if OPENOSC_PLUGINS
            pluginReading(context);
            PluginDisplay::instance().meter(context, meter.holding() || status == DataStatus::Ok);
#endif
            view_.multimeter(reading, meter.holding(), status, context);
#if !defined(OPENOSC_LITE)
            lastQcVerdict_ = qcVerdict_; lastQcChecks_ = qcPasses_ + qcFails_;
#endif
            lastMeterSelecting_ = selecting;
            lastMeterSequence_ = reading.sequence;
            lastMeterGaugeSequence_ = gauge.sequence;
            lastMeterStatus_ = status;
            lastMeterHold_ = meter.holding();
#if !defined(OPENOSC_LITE)
            lastMeterCharge_ = charge;
#endif
            lastMeterWarning_ = warning;
#if defined(OPENOSC_LITE)
        }
#else
            lastMeterCurrentLoop_ = currentLoop;
        } else if (std::strcmp(word, lastMeterHoldWord_))
            view_.multimeterStatus(reading, meter.holding(), status, meter.relative().matches(reading), word);
        std::snprintf(lastMeterHoldWord_, sizeof lastMeterHoldWord_, "%s", word);
        showTemperatureLine(reading, status);
#endif
    } else {
        dataAt_ = now;
        const auto output = data_.generator().snapshot();
#if defined(OPENOSC_LITE)
        if (dataRefresh_ || output.enabled != lastGenerator_.enabled ||
#else
        // A running sweep moves the frequency shown (its plan's actualHz, refreshed about every 100 ms).
        const bool sweeping = output.enabled && output.requested.program.sweeping() &&
            (output.applied.actualHz.numerator != lastGenerator_.applied.actualHz.numerator ||
             output.applied.actualHz.denominator != lastGenerator_.applied.actualHz.denominator);
        if (dataRefresh_ || sweeping || output.enabled != lastGenerator_.enabled ||
#endif
            output.status != lastGenerator_.status) {
            view_.generator(output);
            lastGenerator_ = output;
        }
    }
    dataRefresh_ = false;
}
} // namespace openosc
