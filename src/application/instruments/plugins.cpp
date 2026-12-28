#if OPENOSC_PLUGINS
#include "openosc/application/controller.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/platform/input_service.hpp"
#include "openosc/plugin/abi.h"
#include "openosc/plugin/session.hpp"
#include "openosc/ui/components/plugin_view.hpp"
#include "openosc/ui/editors/plugin_properties.hpp"
#include "openosc/ui/scope/format.hpp"
#include "lvgl.h"
#include <algorithm>
#include <cstdio>
#include <new>

// Settings > Plugins (docs/PLUGINS.md): one card over plugin::Session. A file is read when it is chosen and
// runs only after Enable, answered by a key pressed on the instrument itself. The session works a slice a
// pass (servicePlugins) and gets copies: the measurement, the capture and the generator never wait for it,
// and a waveform goes to the generator only from here, with its output off.
namespace openosc {
using ui::PluginProperties;

struct ApplicationController::PluginScreen {
    enum class Page : uint8_t { Card, Enable, Replace, Picture };
    explicit PluginScreen(plugin::Session &session) : card(session) {}
    PluginProperties card;
    ui::PluginView picture;
    ui::PluginFrame frame;
    // The texts on show: a question's notice, the card of the setting the picture's arrows move.
    char text[80] = "", label[16] = "", value[16] = "";
    uint32_t revision = 0, paintedAt = 0; // Of the session as drawn.
    uint32_t shownAt = 0;                 // When this page came up: an earlier key was meant for another.
    unsigned editing = 0;                 // The row of a setting being edited (0: none).
    unsigned setting = 0;                 // The picture's.
    Page page = Page::Card;
    bool stale = false; // Draw again, whatever the session says.
    bool asking() const { return page == Page::Enable || page == Page::Replace; }
    ui::Confirmation question() const {
        return page == Page::Replace ? ui::Confirmation(tr(TextId::PluginReplaceTitle), tr(TextId::MsgLoad), text)
                                     : ui::Confirmation(tr(TextId::PluginEnableTitle), tr(TextId::PluginEnable), text);
    }
    unsigned row() const { return PluginProperties::FirstParameter + setting; }
};

bool ApplicationController::pluginOnMeter() const {
    const auto &session = plugin::Session::instance();
    return session.active() && session.manifest()->kind == OSC_KIND_SCALAR;
}
bool ApplicationController::pluginReadsScope() const {
    const auto &session = plugin::Session::instance();
    return plugins_ && panel_ == Panel::Plugins && session.active() && session.manifest()->kind == OSC_KIND_BLOCK &&
           session.manifest()->source != OSC_SOURCE_AWG;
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
    PluginProperties::result(session, pluginValue_, sizeof pluginValue_);
    if (meterSelecting() != dmm::Function::Unknown) utf8::copy(pluginValue_, sizeof pluginValue_, "--"); // As the reading.
    context.plugin = session.manifest()->name;
    context.pluginValue = pluginValue_;
    context.pluginStatus = session.status();
}

void ApplicationController::openPlugins(uint32_t now) {
    auto &session = plugin::Session::instance();
    if (!plugins_) {
        void *memory = lv_malloc(sizeof(PluginScreen));
        if (!memory) { view_.notify(Tooltip::Critical, tr(TextId::MsgNotEnoughMemoryForTheFileList), now); return; }
        plugins_ = new (memory) PluginScreen(session);
    }
    state_.settingsOpen = false;
    session.browse(fs_);
    showPluginCard(0);
}
void ApplicationController::closePlugins() {
    if (!plugins_) return;
    if (plugins_->editing) plugins_->card.cancelEdit(plugins_->editing, 0); // As F4: an edit not finished is not kept.
    plugin::Session::instance().closeBrowser();
    plugins_->~PluginScreen(); // The picture's object too.
    lv_free(plugins_);
    plugins_ = nullptr;
}
void ApplicationController::stopPlugins() {
    closePlugins();
    plugin::Session::instance().disable(); // Its open file as well: the volume may go now.
    pluginRunning_ = false;
}
void ApplicationController::rebuiltPlugins() {
    if (!plugins_) return;
    plugins_->picture.forget();
    plugins_->stale = true;
}

// A DMM plugin follows every reading shown. The others work for their panel alone: elsewhere the Scope has
// the whole CPU. A calibration, Auto Setup, a sweep and the Recorder have it anywhere.
void ApplicationController::servicePlugins(uint32_t now) {
    if (shutdownSequence_.active() || recoveryPending_) return;
    auto &session = plugin::Session::instance();
    const bool busy = data_.zeroBusy() || autoBusy() || bodeOwns() || recorder_ || data_.interleaveMeasurement().active();
    if (!busy && (plugins_ || session.reading() || (state_.mode == MeasurementMode::Multimeter && pluginOnMeter()))) session.service(data_, now);
    const bool running = session.active();
    if (pluginRunning_ && !running && *session.error()) { // It stopped by itself.
        if (plugins_ && plugins_->page == PluginScreen::Page::Picture) showPluginCard(PluginProperties::EnableRow);
        if (uiReady_) view_.notify(Tooltip::Critical, session.error(), now);
    }
    pluginRunning_ = running;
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

void ApplicationController::showPluginCard(unsigned row) {
    auto &p = *plugins_;
    p.page = PluginScreen::Page::Card;
    p.picture.close();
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
    frame.name = manifest.name;
    frame.count = std::min(session.readouts(), ui::PluginFrame::Readouts);
    for (unsigned i = 0; i < frame.count; ++i) {
        utf8::copy(frame.readouts[i].label, sizeof frame.readouts[i].label, session.readoutLabel(i));
        PluginProperties::readout(session, i, frame.readouts[i].value, sizeof frame.readouts[i].value);
    }
    frame.status = session.status();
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
        if (session.active()) { askPlugin(true); return; }
        session.select(p.card.wanted());
    } else if (outcome == Outcome::Activate && item == Item::Enable) {
        if (!session.active()) { askPlugin(false); return; }
        session.disable();
    } else if (outcome == Outcome::Activate && item == Item::Show) { showPluginResult(now); return; }
    showPlugins();
}
// Enable names what will run; Replace, the file to read instead of the plugin that runs. Cancel comes first.
void ApplicationController::askPlugin(bool replace) {
    auto &p = *plugins_;
    const auto &session = plugin::Session::instance();
    if (replace) utf8::copy(p.text, sizeof p.text, session.filename(p.card.wanted()));
    else if (const auto *m = session.manifest()) std::snprintf(p.text, sizeof p.text, "%s r%lu, %s", m->name, static_cast<unsigned long>(m->revision), m->id);
    else return;
    p.page = replace ? PluginScreen::Page::Replace : PluginScreen::Page::Enable;
    navigator_.reset();
    showPlugins();
    p.shownAt = p.paintedAt;
}
void ApplicationController::pluginQuestionKeys(uint32_t keys, uint32_t now) {
    using Outcome = ui::PropertyNavigator::Outcome;
    auto &p = *plugins_;
    auto &session = plugin::Session::instance();
    const bool replace = p.page == PluginScreen::Page::Replace;
    auto question = p.question();
    const auto outcome = navigator_.keys(keys, question);
    const bool answered = outcome == Outcome::Activate && navigator_.row();
    if (!answered) {
        if (outcome == Outcome::Back || outcome == Outcome::Activate) showPluginCard(replace ? 0 : PluginProperties::EnableRow);
        else showPlugins();
        return;
    }
    if (replace) {
        session.select(p.card.wanted());
        showPluginCard(0);
        return;
    }
    if (!pluginKeyHere(now)) return;
    const bool enabled = session.enable();
    pluginRunning_ = enabled;
    showPluginCard(enabled ? PluginProperties::ShowRow : PluginProperties::EnableRow);
    if (!enabled) view_.notify(Tooltip::Critical, session.error(), now);
}
// SYST:KEY presses keys too: code from a file starts, and its waveform goes to the generator, only for a
// person at the instrument.
bool ApplicationController::pluginKeyHere(uint32_t now) {
    if (InputService::physicalSince(plugins_->shownAt)) return true;
    view_.notify(Tooltip::Unavailable, tr(TextId::PluginPressKey), now);
    return false;
}
// Where the result is: the DMM screen, the picture, the generator. Asks to enable the plugin first.
void ApplicationController::showPluginResult(uint32_t now) {
    const auto &session = plugin::Session::instance();
    if (!session.active()) { askPlugin(false); return; }
    const auto &manifest = *session.manifest();
    if (manifest.kind == OSC_KIND_BLOCK && manifest.source == OSC_SOURCE_AWG) { sendPluginWaveform(now); return; }
    const bool meter = manifest.kind == OSC_KIND_SCALAR;
    const auto mode = meter ? MeasurementMode::Multimeter : MeasurementMode::Oscilloscope;
    if (selectMode(mode, now) != ModeChange::Selected) {
        view_.notify(Tooltip::Critical, tr(TextId::MsgCannotSwitchMeasurementHardware), now);
        return;
    }
    if (meter) {
        closePlugins();
        closePanel();
        return;
    }
    panel_ = Panel::Plugins; // A mode change had left it.
    plugins_->page = PluginScreen::Page::Picture;
    plugins_->setting = 0;
    navigator_.reset(PluginProperties::ShowRow);
    showPlugins();
}
void ApplicationController::pluginPictureKeys(uint32_t keys, uint32_t now) {
    auto &p = *plugins_;
    const unsigned settings = plugin::Session::instance().manifest()->paramCount;
    if (holdKeys(keys, now)) return;
    if ((keys & Keypad::Menu) || ((keys & Keypad::F4) && !p.frame.whole)) {
        showPluginCard(PluginProperties::ShowRow);
        return;
    }
    if (keys & (Keypad::F2 | Keypad::F4)) p.frame.whole = !p.frame.whole; // F4: one step back.
    else if ((keys & Keypad::F1) && settings) p.setting = (p.setting + 1) % settings;
    else if (p.setting < settings) { // As in an edit: Left and Right one step, Up and Down a coarse one.
        const int fine = (keys & Keypad::Right ? 1 : 0) - (keys & Keypad::Left ? 1 : 0);
        const int coarse = (keys & Keypad::Up ? 1 : 0) - (keys & Keypad::Down ? 1 : 0);
        p.card.adjust(p.row(), fine + coarse * p.card.coarseStep(p.row()));
    }
    showPlugins();
}
// The checked table into the Arbitrary memory and selected, as Clone waveform does, at the generator's
// sample rate in force. The output is off and stays so: turning it on is the user's own step.
void ApplicationController::sendPluginWaveform(uint32_t now) {
    const auto &session = plugin::Session::instance();
    auto &output = data_.generator();
    if (!pluginKeyHere(now)) return;
    if (output.enabled()) { view_.notify(Tooltip::Unavailable, tr(TextId::PluginOutputOff), now); return; }
    if (bodeOwns() || data_.zeroBusy() || !output.offConfirmed()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgGeneratorInUse), now); return; }
    const unsigned points = session.awgCount();
    if (!points) { view_.notify(Tooltip::Unavailable, *session.status() ? session.status() : tr(TextId::NoDataValue), now); return; }
    if (!arbitraryStaged(output.beginArbitrary(plugins_), now)) return;
    const uint32_t rate = output.settings().arbitrarySamplesPerSecond;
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
