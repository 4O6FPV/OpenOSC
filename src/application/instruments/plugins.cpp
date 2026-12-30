#if OPENOSC_PLUGINS
#include "openosc/application/controller.hpp"
#include "openosc/application/plugin_capture.hpp"
#include "openosc/board/current.hpp"
#if defined(__arm__) && OPENOSC_BOARD == 703
#include "openosc/companion/link.hpp"
#endif
#include "openosc/i18n/text.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/platform/clocks.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/platform/input_service.hpp"
#include "openosc/plugin/abi.h"
#include "openosc/decode/plugin_source.hpp"
#include "openosc/decode/protocols/types.hpp"
#include "openosc/plugin/extension.hpp"
#include "openosc/plugin/session.hpp"
#include "openosc/settings/instrument_state.hpp"
#include "openosc/ui/components/plugin_view.hpp"
#include "openosc/ui/editors/plugin_properties.hpp"
#include "openosc/ui/scope/format.hpp"
#include "lvgl.h"
#include <algorithm>
#include <cstdio>
#include <new>

// Settings > Plugins (docs/PLUGINS.md): one card over plugin::Session. A file is read when it is chosen and
// runs after a local Enable or a matching startup choice confirmed on the instrument. The session works a slice a
// pass (servicePlugins) and gets copies: the measurement, the capture and the generator never wait for it,
// and a waveform goes to the generator only from here, with its output off. A Scope plugin of ABI 0.2 may ask
// for HOLD, a log line or a file with a result: done here, for a user who allowed it on the instrument itself,
// as long as its picture stays on the screen.
namespace openosc {
using ui::PluginProperties;
namespace {
constexpr uint32_t PumpMs = 3; // A pass for the picture on the screen: more calls of the module, one ends it late.
// While its actions are allowed: so often at most, as each is a write to the flash, and so many in all.
constexpr uint32_t FileGapMs = 5000, LogGapMs = 1000;
constexpr unsigned FileLimit = 20, LogLimit = 2000;
struct Quota {
    uint32_t at = 0;
    uint16_t made = 0;
    bool tried = false;
    bool open(uint32_t now, uint32_t gap, unsigned limit) {
        if (made >= limit || (tried && now - at < gap)) return false;
        at = now;
        return tried = true;
    }
};
} // namespace

struct ApplicationController::PluginScreen {
    enum class Page : uint8_t { Card, Question, Picture };
    explicit PluginScreen(plugin::Session &session) : card(session) {}
    PluginProperties card;
    ui::PluginView picture;
    ui::PluginFrame frame;
    // The texts on show: a question's notice, the card of the setting the picture's arrows move.
    char text[112] = "", label[16] = "", value[16] = "", made[24] = "";
    Quota files, lines;                   // Since its actions were allowed.
    uint32_t revision = 0, paintedAt = 0; // Of the session as drawn.
    uint32_t shownAt = 0;                 // When this page came up: an earlier key was meant for another.
    unsigned editing = 0;                 // The row of a setting being edited (0: none).
    unsigned setting = 0;                 // The picture's.
    Page page = Page::Card;
    PluginQuestion asked = PluginQuestion::Enable;
    bool stale = false; // Draw again, whatever the session says.
    bool asking() const { return page == Page::Question; }
    ui::Confirmation question() const {
        switch (asked) {
        case PluginQuestion::Replace: return {tr(TextId::PluginReplaceTitle), tr(TextId::MsgLoad), text};
        case PluginQuestion::Allow: return {"Allow actions?", "Allow", text}; // English, as the rights it names.
        case PluginQuestion::StartAtBoot: return {tr(TextId::PluginStartAtBoot), tr(TextId::PluginEnable), text};
        case PluginQuestion::ReplaceStartup: return {tr(TextId::PluginReplaceStartup), tr(TextId::PluginEnable), text};
        case PluginQuestion::ClearStartup: return {tr(TextId::PluginClearStartup), tr(TextId::PluginDisable), text};
        default: return {tr(TextId::PluginEnableTitle), tr(TextId::PluginEnable), text};
        }
    }
    unsigned row() const { return card.parameterRow(setting); }
};

bool ApplicationController::pluginOnMeter() const {
    const auto &session = plugin::Session::instance();
    return session.active() && session.manifest()->meter();
}
bool ApplicationController::pluginStream() const {
    return pluginPicture() && plugins_->frame.streaming;
}
bool ApplicationController::pluginReadsScope() const {
    const auto &session = plugin::Session::instance();
    return plugins_ && panel_ == Panel::Plugins && session.active() && session.manifest()->scope() &&
           (!session.manifest()->stream() || pluginStream());
}
bool ApplicationController::pluginPicture() const {
    return plugins_ && panel_ == Panel::Plugins && plugins_->page == PluginScreen::Page::Picture;
}
bool ApplicationController::pluginRecordDone() const {
    return pluginReadsScope() && plugin::Session::instance().record() == data_.scopeFrameSequence();
}
uint32_t ApplicationController::pluginRevision() const {
    return pluginOnMeter() ? plugin::Session::instance().revision() : 0;
}
void ApplicationController::pluginReading(ui::MeterContext &context) {
    pluginShown_ = pluginRevision();
    if (!pluginOnMeter()) return;
    const auto &session = plugin::Session::instance();
    if (session.manifest()->face()) {
        context.pluginFace = session.pixels();
        context.pluginFaceRevision = session.revision();
        return;
    }
    if (session.manifest()->indicator()) {
        const double value = session.value();
        if (session.hasValue() && meterSelecting() == dmm::Function::Unknown &&
            value >= OSC_INDICATOR_OFF && value <= OSC_INDICATOR_TOP && value == uint8_t(value))
            context.pluginIndicator = uint8_t(value);
        return;
    }
    if (session.extension() && session.readouts()) PluginProperties::readout(session, 0, pluginValue_, sizeof pluginValue_);
    else PluginProperties::result(session, pluginValue_, sizeof pluginValue_);
    if (meterSelecting() != dmm::Function::Unknown) utf8::copy(pluginValue_, sizeof pluginValue_, "--"); // As the reading.
    context.plugin = session.manifest()->name;
    context.pluginValue = pluginValue_;
    context.pluginStatus = session.status();
    if (auto *e = session.extension(); e && e->has(OSC_PORT_CUES)) {
        const auto &cues = e->cues();
        const auto *rule = cues.active();
        if (!rule || context.qcActive || context.voltageWarning || meterSelecting() != dmm::Function::Unknown) {
            if (!session.readouts()) context.plugin = nullptr;
            return;
        }
        if (cues.captioned()) context.pluginValue = rule->caption;
        else if (!session.readouts()) context.plugin = nullptr;
        if (cues.lit() && rule->rgb) {
            context.pluginBand = rule->rgb;
            context.pluginIndicator = rule->flags & OSC_RULE_BODY ? OSC_INDICATOR_WHITE : OSC_INDICATOR_TOP;
        }
    }
}

void ApplicationController::openPlugins(uint32_t now) {
    auto &session = plugin::Session::instance();
#ifdef OPENOSC_GD32H737
    if (!display_.pluginBuffer()) {
        if (shots_.busy() || imageReader_.busy() || imageShowing_ || screenLease_.busy(now)) {
            view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishScreenshotFirst), now);
            return;
        }
        screenLease_.revoke();
        session.attach(display_.borrowForPlugin());
    }
#endif
    if (!plugins_) {
        void *memory = lv_malloc(sizeof(PluginScreen));
        if (!memory) { view_.notify(Tooltip::Critical, tr(TextId::MsgNotEnoughMemoryForTheFileList), now); return; }
        plugins_ = new (memory) PluginScreen(session);
    }
    state_.settingsOpen = false;
    if (fs_.mounted()) plugins_->card.loadPresets();
    session.browse(fs_);
    showPluginCard(0);
}
void ApplicationController::closePluginPicture() {
    auto &p = *plugins_;
    p.picture.close();
    if (!p.frame.streaming) return;
    plugin::Session::instance().stream(data_, nullptr);
    p.frame.stream = {};
    p.frame.streaming = false;
    view_.waveform().lendHistory(false);
    view_.streamOverview(nullptr);
    dataRefresh_ = true;
}
void ApplicationController::closePlugins() {
    if (!plugins_) return;
    if (plugins_->editing) plugins_->card.cancelEdit(plugins_->editing, 0); // As F4: an edit not finished is not kept.
    plugin::Session::instance().arm(false);
    closePluginPicture();
    plugin::Session::instance().closeBrowser();
    plugins_->~PluginScreen(); // The picture's object too.
    lv_free(plugins_);
    plugins_ = nullptr;
}
void ApplicationController::stopPlugins() {
    closePlugins();
    plugin::Session::instance().disable(); // Its open file as well: the volume may go now.
    stopPluginControl(Board::milliseconds());
    pluginRunning_ = false;
    // A host's change of the Scope had stored the capture chosen for the plugin too. The settings saved now are the
    // user's; the capture itself follows if the shutdown is given up (servicePluginCapture).
    if (!pluginCapture_) return;
    InstrumentState::capture(pluginCapture_->restored(data_.scopeRequest()), prefs_);
    changed(Board::milliseconds());
}
void ApplicationController::rebuiltPlugins() {
    if (!plugins_) return;
    plugins_->picture.forget();
    plugins_->stale = true;
}

// Extensions follow their inputs outside the plugin page. Leave the CPU to calibration, Auto Setup,
// sweeps and the Recorder. The main loop always regains control between short slices.
void ApplicationController::servicePlugins(uint32_t now) {
    if (shutdownSequence_.active() || recoveryPending_) return;
    releasePluginHold();
    auto &session = plugin::Session::instance();
    const bool starting = session.starting();
    const bool busy = data_.zeroBusy() || autoBusy() || bodeOwns() || recorder_ || data_.interleaveMeasurement().active();
    if (auto *e = session.extension()) {
        if (e->has(OSC_PORT_INSTRUMENT)) {
            auto &gen = data_.generator();
            const auto mode = state_.mode == MeasurementMode::Multimeter ? OSC_MODE_METER :
                              state_.mode == MeasurementMode::Generator ? OSC_MODE_GENERATOR : OSC_MODE_SCOPE;
            e->instrument(mode, (gen.enabled() ? unsigned(OSC_GEN_ENABLED) : 0U) |
                                 (gen.onConfirmed() ? unsigned(OSC_GEN_CONFIRMED) : 0U), gen.settings().frequencyHz.value());
        }
        if (e->has(OSC_PORT_CUES)) {
            const bool visible = !busy && panel_ == Panel::None && state_.mode == MeasurementMode::Multimeter && !state_.settingsOpen &&
                                 meterSelecting() == dmm::Function::Unknown && !qc_.enabled;
            if (e->observe(data_, now, visible)) dataRefresh_ = true;
#if defined(__arm__) && OPENOSC_BOARD == 703
            companion::BuzzerNote note;
            auto &link = companion::link();
            if (visible && !prefs_.meter.diodeTones && link.buzzerStatus().available && e->cues().note(now, note))
                link.playBuzzer(&note, 1, false);
#endif
        }
    }
    if (busy) decoder_.pausePlugin(now);
    if (!busy && !pluginControl_) servicePluginCapture(now);
    else if (recorder_ && pluginCapture_ && pluginCapture_->due(now)) returnPluginClock(now); // It can run for hours.
    if (!busy && session.extension() && session.extension()->has(OSC_PORT_FFT) && uiReady_ &&
        state_.mode == MeasurementMode::Oscilloscope && !state_.settingsOpen) {
        const auto &model = view_.waveform().model();
        if (model.spectrumCurrent() && model.options().spectrum.channel + 1 == session.channel())
            session.extension()->spectrum(model.spectrumMagnitudes(), model.spectrum().bins,
                                          model.spectrum().binHz, model.spectrumRevision());
    }
    if (!busy && (plugins_ || session.extension() || session.reading() || (state_.mode == MeasurementMode::Multimeter && pluginOnMeter()))) {
        const uint32_t started = Board::milliseconds();
        const uint32_t budget = pluginPicture() ? PumpMs : session.extension() ? 1U : 0U;
        do session.service(data_, now);
        while (budget && session.working() && Board::milliseconds() - started < budget);
        applyPluginActions(now);
        if (pluginStream() && pluginRecordDone()) data_.skipScopeDisplayFrame();
    }
    servicePluginControl(now, true);
    const bool running = session.active();
    if ((pluginRunning_ || (starting && !session.starting())) && !running && *session.error()) {
        if (plugins_ && plugins_->page == PluginScreen::Page::Picture) showPluginCard(PluginProperties::EnableRow);
        if (uiReady_) view_.notify(Tooltip::Critical, session.error(), now);
    }
    pluginRunning_ = running;
    if (decoder_.fromPlugin() && !decoding::PluginSource::name()) remoteDecoder(prefs_.scope.decoder, now);
    if (!plugins_ || panel_ != Panel::Plugins) return;
    const auto &p = *plugins_;
    if (!p.stale) {
        // A question waits for its answer alone. The rows and the picture follow the session, not faster than they can be read.
        const uint32_t gap = p.page == PluginScreen::Page::Picture ? 33 : 100;
        if (p.asking() || p.revision == session.revision() || now - p.paintedAt < gap) return;
    }
    showPlugins();
    refreshSoftKeys();
}

// What the module asked for with its last result. HOLD and a waveform file are of the very record of that result:
// the newest one still, as the session ends a job whose record has gone. Nothing waits: a file while another is
// written, or too soon after it, is left out. Each file gets a name of its own.
void ApplicationController::applyPluginActions(uint32_t now) {
    using Format = ScopeRecorder::Format;
    constexpr uint32_t Files = OSC_ACTION_RAW | OSC_ACTION_CSV | OSC_ACTION_PNG;
    auto &session = plugin::Session::instance();
    const uint32_t actions = session.takeActions(); // In every pass: the session waits for it.
    if (!actions || !pluginPicture()) return;
    auto &p = *plugins_;
    const bool newest = !session.tick() && session.record() == data_.scopeFrameSequence();
    if ((actions & OSC_ACTION_HOLD) && newest && !data_.scopeHeld()) data_.holdScope(true);
    if ((actions & OSC_ACTION_LOG) && p.lines.open(now, LogGapMs, LogLimit) && logPluginResult(now)) ++p.lines.made;
    p.stale = true;
    // Logging can take time. Check the record again before asking the recorder to take it.
    if (!(actions & Files) || !newest || session.record() != data_.scopeFrameSequence() ||
        data_.scopeRecording() || !p.files.open(now, FileGapMs, FileLimit)) return;
    if (actions & OSC_ACTION_PNG) {
        ++p.files.made;
        showPlugins(); // The screen it is of: this result's.
        startScreenshot(now);
        return;
    }
    // The recorder takes a record in a pass to come, the next capture may start in this one: HOLD keeps the very
    // record until the recorder has it.
    const bool running = !data_.scopeHeld();
    if (running) data_.holdScope(true);
    pluginHold_ |= running;
    if (!data_.recordScope(actions & OSC_ACTION_RAW ? Format::RawGz : Format::CsvGz)) return;
    ++p.files.made;
    recordWatched_ = true; // Its end is told as of any other.
}
void ApplicationController::releasePluginHold() {
    if (!pluginHold_ || (data_.scopeRecording() && !data_.scopeRecorder().busy())) return;
    pluginHold_ = data_.scopeHeld() && !data_.runScope(); // Refused: in the next pass.
}
// The clock of a preset. A busy instrument is asked again. A change that failed gives the whole preset up, and
// the notice of any run mode change says why.
bool ApplicationController::borrowPluginClock(uint32_t now) {
    auto &c = *pluginCapture_;
    const uint32_t active = ClockControl::activeMode();
    if (active < RunModeCount && !PluginClock::slower(active)) return true;
    const auto result = active < RunModeCount ? switchRunMode(PluginClock::Profile, now)
                                              : RunModeSwitch::Result{RunModeSwitch::Outcome::Failed, active};
    if (result.outcome == RunModeSwitch::Outcome::Refused) return false;
    c.clock.took(active, result.active);
    runModeNotice(result, now);
    if (result.active == PluginClock::Profile) return true;
    c.told = true;
    plugins_->card.capture(PluginCapture::Preset::None);
    plugins_->stale = true;
    return false;
}
bool ApplicationController::returnPluginClock(uint32_t now) {
    auto &c = *pluginCapture_;
    if (!c.clock.borrowed()) return true;
    const auto result = switchRunMode(c.clock.target(), now);
    if (result.outcome == RunModeSwitch::Outcome::Refused) return false;
    if (uiReady_) runModeNotice(result, now);
    if (c.clock.returned(result)) return true;
    c.retryAt = now + PluginClock::FailedRetryMs;
    return false;
}
// The capture settings chosen on the card, in force while the plugin runs there on the Scope. Any way out puts
// the user's back, tried again while a save or a reader keeps the capture; in HOLD both wait for RUN. A borrowed
// clock goes back at once. The stored settings stay the user's throughout.
void ApplicationController::servicePluginCapture(uint32_t now) {
    using Preset = PluginCapture::Preset;
    const auto preset = pluginReadsScope() && state_.mode == MeasurementMode::Oscilloscope ? plugins_->card.capture() : Preset::None;
    const auto channel = uint8_t(plugin::Session::instance().channel() == OSC_SOURCE_SCOPE_CH2);
    if (!pluginCapture_) {
        if (preset == Preset::None) return;
        void *memory = lv_malloc(sizeof(PluginCapture));
        if (!memory) {
            plugins_->card.capture(Preset::None);
            plugins_->stale = true;
            view_.notify(Tooltip::Critical, tr(TextId::MsgNotEnoughMemoryForTheFileList), now);
            return;
        }
        pluginCapture_ = new (memory) PluginCapture;
        pluginCapture_->before = pluginCapture_->set = data_.scopeRequest();
        pluginCapture_->retryAt = now;
    }
    auto &c = *pluginCapture_;
    if (preset != Preset::None && preset == c.preset && channel == c.channel) return;
    if (!c.due(now)) return;
    const bool moved = preset == c.preset; // To the other channel.
    const uint32_t clocks = ClockControl::changes();
    const auto own = c.restored(data_.scopeRequest());
    const auto next = PluginCapture::with(preset, own, channel);
    bool applied = preset == Preset::None ? applyScope(next, now, ScopeApply::StageIfHeld) // Stored as well, should a host have changed it.
        : data_.scopeHeld() ? data_.stageScope(next) : data_.configureScope(next);
    if (applied) { c.before = own; c.set = next; c.preset = Preset::None; } // In force once all of it is.
    const bool off = PluginCapture::interleaveOff(preset);
    const bool interleave = board::Current::Features.interleaveControl() && (off || c.interleave);
    applied = applied && (!interleave || data_.selectInterleave(off ? scope::InterleaveMode::Off : scope::InterleaveMode(prefs_.scope.interleave)));
    if (applied) c.interleave = off;
    // The clock last: the change of the capture has just taken back the records its hosts were reading.
    const bool clock = !PluginCapture::clocked(preset) ? returnPluginClock(now) : moved || (applied && borrowPluginClock(now));
    if (!applied || !clock) {
        if (preset != Preset::None && !c.told) view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishDataTransferFirst), now);
        c.told = true;
        return;
    }
    dataRefresh_ = true;
    if (preset == Preset::None) {
        lv_free(pluginCapture_); // Nothing in it has a destructor to run.
        pluginCapture_ = nullptr;
        return;
    }
    c.preset = preset; c.channel = channel; c.told = false;
    if (ClockControl::changes() != clocks) return; // The clock's notice stays.
    char text[80];
    std::snprintf(text, sizeof text, "CH%u%s: 500 mV/div, %s", channel + 1U, PluginCapture::alone(preset) ? " alone, 1X" : "", PluginCapture::name(preset));
    view_.notify(Tooltip::Done, text, now);
}

void ApplicationController::showPluginCard(unsigned row) {
    auto &p = *plugins_;
    plugin::Session::instance().arm(false); // Allowed for the picture just left.
    closePluginPicture();
    p.page = PluginScreen::Page::Card;
    p.card.generator(data_.generator().settings());
    panel_ = Panel::Plugins;
    navigator_.reset(row);
    showPlugins();
    p.shownAt = p.paintedAt;
}
void ApplicationController::showPlugins() {
    auto &p = *plugins_;
    const auto &session = plugin::Session::instance();
    p.stale = false;
    p.revision = session.revision();
    p.paintedAt = Board::milliseconds();
    if (p.asking()) { view_.properties(p.question(), navigator_); return; }
    if (p.page == PluginScreen::Page::Card) {
        // The file was let go when it was read again after a run: its rows are gone, the notice says why.
        if (navigator_.row() >= p.card.count()) { navigator_.reset(); p.editing = 0; }
        view_.properties(p.card, navigator_);
        return;
    }
    if (!p.picture.shown()) { // Over the card: the trace below stays hidden, the keys' cards stay in reach.
        view_.properties(p.card, navigator_);
        p.picture.open(activeTheme());
    }
    const auto &manifest = *session.manifest();
    auto &frame = p.frame;
    frame.pixels = session.pixels();
    frame.stream = session.frame();
    if (frame.streaming) view_.streamOverview(&data_.scopeMetadata());
    frame.extension = nullptr;
    if (manifest.extension()) frame.extension = []() -> const plugin::Extension * { return plugin::Session::instance().extension(); };
    frame.name = manifest.name;
    frame.count = std::min(session.readouts(), ui::PluginFrame::Readouts);
    for (unsigned i = 0; i < frame.count; ++i) {
        utf8::copy(frame.readouts[i].label, sizeof frame.readouts[i].label, session.readoutLabel(i));
        PluginProperties::readout(session, i, frame.readouts[i].value, sizeof frame.readouts[i].value);
    }
    frame.status = session.status();
    frame.allowed = session.armed() ? p.made : nullptr;
    if (frame.allowed) {
        char *text = p.made;
        const unsigned rights = p.card.rights(), files = p.files.made, lines = p.lines.made;
        if (rights & OSC_FEATURE_SAVE) std::snprintf(text, sizeof p.made, rights & OSC_FEATURE_LOG ? "%u/%u log %u" : "%u/%u files", files, FileLimit, lines);
        else if (rights & OSC_FEATURE_LOG) std::snprintf(text, sizeof p.made, "log %u", lines);
        else p.card.rightsText(text, sizeof p.made);
    }
    if (p.setting < manifest.paramCount) {
        p.card.name(p.row(), p.label, sizeof p.label);
        p.card.value(p.row(), p.value, sizeof p.value);
        if (frame.whole && !*frame.status) { // Its card is covered.
            std::snprintf(p.text, sizeof p.text, "%s %s", p.label, p.value);
            frame.status = p.text;
        }
    }
    p.picture.show(frame);
}
ui::SoftKeys ApplicationController::pluginSoftKeys() const {
    using Keys = ui::SoftKeys;
    if (!plugins_) return Keys::list(false);
    const auto &p = *plugins_;
    if (p.asking()) return Keys::cancel("");
    if (p.page == PluginScreen::Page::Card) return Keys::list(navigator_.mode() != ui::PropertyNavigator::Mode::Browse);
    Keys keys = Keys::list(false);
    if (p.setting < plugin::Session::instance().manifest()->paramCount) keys.keys[0] = {p.label, p.value, true};
    keys.keys[1] = {p.frame.whole ? TextId::MsgFit : TextId::MsgFull, "", true};
    if (p.card.features(OSC_FEATURE_KEY)) keys.keys[2] = {"Key", "", true}; // The plugin says what it does.
    return keys;
}

void ApplicationController::pluginKeys(uint32_t keys, uint32_t now) {
    if (!keys) return;
    if (!plugins_) { closePanel(); return; } // A shutdown that was given up had closed it.
    if (plugins_->asking()) pluginQuestionKeys(keys, now);
    else if (plugins_->page == PluginScreen::Page::Picture) pluginPictureKeys(keys, now);
    else pluginCardKeys(keys, now);
}
void ApplicationController::pluginCardKeys(uint32_t keys, uint32_t now) {
    using Outcome = ui::PropertyNavigator::Outcome;
    using Item = PluginProperties::Item;
    auto &p = *plugins_;
    auto &session = plugin::Session::instance();
    if (pluginReadsScope() && holdKeys(keys, now)) return; // Its status may ask for it.
    const auto outcome = navigator_.keys(keys, p.card);
    p.editing = navigator_.mode() == ui::PropertyNavigator::Mode::Number ? navigator_.row() : 0;
    const auto item = p.card.item(navigator_.row());
    if (outcome == Outcome::Back) {
        closePlugins();
        returnToSettings();
        return;
    }
    if (outcome == Outcome::Changed && item == Item::File) {
        if (session.active()) { askPlugin(PluginQuestion::Replace); return; }
        selectPlugin();
    } else if (outcome == Outcome::Activate && item == Item::Enable) {
        if (!session.active()) { askPlugin(PluginQuestion::Enable); return; }
        session.disable();
    } else if (outcome == Outcome::Activate && item == Item::Allow) {
        askPlugin(session.active() ? PluginQuestion::Allow : PluginQuestion::Enable);
        return;
    } else if (outcome == Outcome::Activate && item == Item::Autostart) {
        if (*session.startupName() && (!session.active() || session.startsSelected())) askPlugin(PluginQuestion::ClearStartup);
        else if (!session.active()) view_.notify(Tooltip::Unavailable, tr(TextId::PluginEnableFirst), now);
        else askPlugin(*session.startupName() ? PluginQuestion::ReplaceStartup : PluginQuestion::StartAtBoot);
        return;
    } else if (outcome == Outcome::Activate && item == Item::Uart) {
        if (!pluginKeyHere(now)) return;
        const auto &preset = p.card.preset(navigator_.row());
        decoding::protocols::BitClock clock;
        const auto rate = data_.scopeMetadata().samplesPerSecond;
        if (state_.mode != MeasurementMode::Oscilloscope || !data_.scopeRequest().frontend.enabled[preset.channel] ||
            !data_.scopeEnabled() || !rate.valid()) {
            view_.notify(Tooltip::Unavailable, tr(TextId::NoData), now);
            return;
        }
        if (!decoding::protocols::BitClock::of(rate, preset.baud, clock)) {
            view_.notify(Tooltip::Unavailable, tr(TextId::MsgUnsupportedSampleRate), now);
            return;
        }
        auto settings = prefs_.scope.decoder;
        plugin::Presets::apply(preset, settings);
        if (!settings.valid()) { view_.notify(Tooltip::Unavailable, tr(TextId::NoData), now); return; }
        applyDecoder(settings, now);
        view_.notify(Tooltip::Done, preset.name, now);
    } else if (outcome == Outcome::Activate && (item == Item::Sound || item == Item::Shortcut)) {
        if (!pluginKeyHere(now)) return;
        if (auto *e = session.extension()) {
            if (item == Item::Sound) e->cues().allowSound(!e->cues().audible());
            else e->cycleMeterKey();
        } else view_.notify(Tooltip::Unavailable, tr(TextId::PluginEnableFirst), now);
    } else if (outcome == Outcome::Activate && item == Item::Save) {
        if (!pluginKeyHere(now)) return;
        if (session.saveProfile()) view_.notify(Tooltip::Done, tr(TextId::SettingsSaved), now);
        else view_.notify(Tooltip::Critical, "Cannot save plugin settings", now);
    } else if (outcome == Outcome::Activate && item == Item::Show) { showPluginResult(now); return; }
    showPlugins();
}
// The file chosen on the card. The capture chosen was for the plugin before it.
void ApplicationController::selectPlugin() {
    plugins_->card.capture(PluginCapture::Preset::None);
    plugin::Session::instance().select(plugins_->card.wanted());
}
// Enable names what will run; Replace, the file to read instead of the plugin that runs; Allow, what it may do
// and until when. Cancel comes first.
void ApplicationController::askPlugin(PluginQuestion question) {
    auto &p = *plugins_;
    const auto &session = plugin::Session::instance();
    const auto *m = session.manifest();
    if (question == PluginQuestion::Replace) utf8::copy(p.text, sizeof p.text, session.filename(p.card.wanted()));
    else if (question == PluginQuestion::ClearStartup) utf8::copy(p.text, sizeof p.text, session.startupName());
    else if (!m) return;
    else if (question == PluginQuestion::Allow) {
        char rights[48];
        p.card.rightsText(rights, sizeof rights);
        if (m->extension()) std::snprintf(p.text, sizeof p.text, "%s: %s (until exit)", m->name, rights);
        else std::snprintf(p.text, sizeof p.text, p.card.rights() & OSC_FEATURE_SAVE ? "%s: %s (up to %u), until you leave its picture" : "%s: %s, until you leave its picture",
                      m->name, rights, FileLimit);
    } else std::snprintf(p.text, sizeof p.text, "%s r%lu, %s", m->name, static_cast<unsigned long>(m->revision), m->id);
    p.page = PluginScreen::Page::Question;
    p.asked = question;
    navigator_.reset();
    showPlugins();
    p.shownAt = p.paintedAt;
}
void ApplicationController::pluginQuestionKeys(uint32_t keys, uint32_t now) {
    using Outcome = ui::PropertyNavigator::Outcome;
    auto &p = *plugins_;
    auto &session = plugin::Session::instance();
    const auto asked = p.asked;
    const bool startup = asked == PluginQuestion::StartAtBoot || asked == PluginQuestion::ReplaceStartup ||
                         asked == PluginQuestion::ClearStartup;
    auto question = p.question();
    const auto outcome = navigator_.keys(keys, question);
    const bool answered = outcome == Outcome::Activate && navigator_.row();
    if (!answered) {
        if (outcome == Outcome::Back || outcome == Outcome::Activate)
            showPluginCard(startup ? p.card.startupRow() : asked == PluginQuestion::Replace ? 0 :
                           asked == PluginQuestion::Allow ? PluginProperties::AllowRow : PluginProperties::EnableRow);
        else showPlugins();
        return;
    }
    if (asked == PluginQuestion::Replace) {
        selectPlugin();
        showPluginCard(0);
        return;
    }
    if (!pluginKeyHere(now)) return;
    if (startup) {
        const bool saved = session.setStartup(asked != PluginQuestion::ClearStartup);
        showPluginCard(p.card.startupRow());
        if (saved) view_.notify(Tooltip::Done, tr(TextId::SettingsSaved), now);
        else view_.notify(Tooltip::Critical, "Cannot save plugin startup", now);
        return;
    }
    if (asked == PluginQuestion::Allow) {
        if (session.active()) showPluginResult(now); // It may have stopped behind the question.
        if (!pluginPicture()) { showPluginCard(PluginProperties::AllowRow); return; }
        p.files = p.lines = {};
        session.arm(true);
        showPlugins();
        return;
    }
    const bool enabled = session.enable();
    pluginRunning_ = enabled;
    showPluginCard(enabled ? PluginProperties::ShowRow : PluginProperties::EnableRow);
    if (!enabled) view_.notify(Tooltip::Critical, session.error(), now);
}
// SYST:KEY presses keys too: code from a file starts, acts, and its waveform goes to the generator, only for a
// person at the instrument.
bool ApplicationController::pluginKeyHere(uint32_t now) {
    if (InputService::physicalSince(plugins_->shownAt)) return true;
    view_.notify(Tooltip::Unavailable, tr(TextId::PluginPressKey), now);
    return false;
}
// Where the result is: the DMM screen, the picture, the generator. Asks to enable the plugin first.
void ApplicationController::showPluginResult(uint32_t now) {
    const auto &session = plugin::Session::instance();
    if (!session.active()) { askPlugin(PluginQuestion::Enable); return; }
    const auto &manifest = *session.manifest();
    if (manifest.kind == OSC_KIND_BLOCK && manifest.source == OSC_SOURCE_AWG) { sendPluginWaveform(now); return; }
    const bool meter = manifest.meter() && !manifest.scope() && !manifest.controls();
    const bool picture = !meter || manifest.has(OSC_PORT_PANEL | OSC_PORT_KEY | OSC_PORT_LOG);
    const auto mode = meter ? MeasurementMode::Multimeter : MeasurementMode::Oscilloscope;
    if (selectMode(mode, now) != ModeChange::Selected) {
        view_.notify(Tooltip::Critical, tr(TextId::MsgCannotSwitchMeasurementHardware), now);
        return;
    }
    if (!picture) {
        closePlugins();
        closePanel();
        return;
    }
    panel_ = Panel::Plugins; // A mode change had left it.
    if (manifest.stream()) {
        static_assert(plugin::StreamFrame::HistoryBytes <= plot::Persistence::Capacity);
        auto *history = view_.waveform().lendHistory(true);
        if (!history) return;
        decoder_.revoke();
        plugin::Session::instance().stream(data_, history);
        plugins_->frame.streaming = true;
    }
    plugins_->page = PluginScreen::Page::Picture;
    plugins_->setting = 0;
    if (plugins_->card.features(OSC_FEATURE_REFERENCE)) setPluginReference();
    navigator_.reset(PluginProperties::ShowRow);
    showPlugins();
}
void ApplicationController::pluginPictureKeys(uint32_t keys, uint32_t now) {
    if (autoBusy()) {
        if (keys & (Keypad::F4 | Keypad::HoldSave)) cancelAuto(now, keys & Keypad::HoldSave);
        else if (keys & Keypad::Menu) showPluginCard(PluginProperties::ShowRow);
        return;
    }
    auto &p = *plugins_;
    const unsigned settings = plugin::Session::instance().manifest()->paramCount;
    if (holdKeys(keys, now)) return;
    if ((keys & Keypad::Menu) || ((keys & Keypad::F4) && !p.frame.whole)) {
        showPluginCard(PluginProperties::ShowRow);
        return;
    }
    if (keys & (Keypad::F2 | Keypad::F4)) p.frame.whole = !p.frame.whole; // F4: one step back.
    else if ((keys & Keypad::F3) && p.card.features(OSC_FEATURE_KEY)) plugin::Session::instance().key();
    else if ((keys & Keypad::F1) && settings) p.setting = (p.setting + 1) % settings;
    else if (p.setting < settings) { // As in an edit: Left and Right one step, Up and Down a coarse one.
        const int fine = (keys & Keypad::Right ? 1 : 0) - (keys & Keypad::Left ? 1 : 0);
        const int coarse = (keys & Keypad::Up ? 1 : 0) - (keys & Keypad::Down ? 1 : 0);
        p.card.adjust(p.row(), fine + coarse * p.card.coarseStep(p.row()));
    }
    showPlugins();
}
// The checked table into the Arbitrary memory and selected, as Clone waveform does, at the sample rate the
// plugin suggests, within this model's limits, else the one in force. The output is off and stays so: turning
// it on is the user's own step.
void ApplicationController::sendPluginWaveform(uint32_t now) {
    if (generator::PwmOnly) { view_.notify(Tooltip::Unavailable, tr(TextId::SettingsActionUnavailable), now); return; }
    const auto &session = plugin::Session::instance();
    auto &output = data_.generator();
    if (!pluginKeyHere(now)) return;
    if (output.enabled()) { view_.notify(Tooltip::Unavailable, tr(TextId::PluginOutputOff), now); return; }
    if (bodeOwns() || data_.zeroBusy() || !output.offConfirmed()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgGeneratorInUse), now); return; }
    const unsigned points = session.awgCount();
    if (!points) { view_.notify(Tooltip::Unavailable, *session.status() ? session.status() : tr(TextId::NoDataValue), now); return; }
    if (!arbitraryStaged(output.beginArbitrary(plugins_), now)) return;
    const uint32_t rate = session.awgRate() ? session.awgRate() : output.settings().arbitrarySamplesPerSecond;
    const auto *codes = session.awgCodes();
    bool staged = generator::ArbitraryLimits::rate(rate, output.snapshot().timerHz);
    for (unsigned k = 0; k < points && staged; ++k) staged = output.putArbitrary(plugins_, k, codes[k]);
    if (!staged || !commitArbitrary(plugins_, points, generator::ArbitrarySource::Remote, now, rate)) {
        output.abortArbitrary(plugins_);
        view_.notify(Tooltip::Critical, tr(TextId::MsgNotLoadedWaveformMemoryOrRateUnavailable), now);
        return;
    }
    char count[12], frequency[24], text[160];
    std::snprintf(count, sizeof count, "%u", points);
    plot::Format::quantity(double(rate) / points, "Hz", frequency, sizeof frequency, 4);
    i18n::format<TextId::CloneSentOff>(text, sizeof text, count, frequency);
    showPluginCard(PluginProperties::ShowRow);
    view_.notify(Tooltip::Done, text, now);
}
} // namespace openosc
#endif
