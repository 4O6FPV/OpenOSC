#include "openosc/application/controller.hpp"
#include "openosc/acquisition/timebases.hpp"
#include "openosc/decode/plugin_source.hpp"
#include "openosc/decode/protocols/uart.hpp"
#include "openosc/decode/table_history.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/platform/input.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

// The protocol decoder on the Scope (docs/SCOPE_PROTOCOL_DECODERS_PLAN.md §4.4): its settings
// panel, the keys of its own screens (Split, Decoder only) and what the view shows of the job.
// The settings in force are the job's: the saved ones (prefs_), or while a plugin decodes (Protocol::Plugin) a
// copy of them with its own view. That copy never reaches prefs_: any other choice, or the plugin's end, has the
// saved settings back.
namespace openosc {
namespace {
// The live RS-485 Table's rows of earlier records (GitHub #477), in the decoder's ITCM workspace (NOLOAD,
// built on first use): the controller, the DTCM stack and the full SRAM4 of the ZT703S keep their size.
static_assert(sizeof(decoding::TableHistory) <= 400);
alignas(decoding::TableHistory) uint8_t historyStorage[sizeof(decoding::TableHistory)] __attribute__((section(".decode_workspace"), used));
decoding::TableHistory &tableHistory() {
    static bool initialized = false;
    if (!initialized) { new (historyStorage) decoding::TableHistory(); initialized = true; }
    return *reinterpret_cast<decoding::TableHistory *>(historyStorage);
}
} // namespace
bool ApplicationController::decoderScreen() const {
    const auto &settings = decoder_.settings();
    return uiReady_ && state_.mode == MeasurementMode::Oscilloscope && !state_.settingsOpen && panel_ == Panel::None &&
           settings.enabled && settings.view != decoding::View::Annotations;
}
// UART autobaud (plan §6.3), a hint only. MENU on Detect baud in HOLD: the held record is searched in
// the job's bounded slices (decoding waits). A confirmed rate (one clean rate, >= 3 correct characters,
// at most one bad per eight) is shown as "rate? MENU" and applied only by that next MENU, and only
// while the settings are those it was found with; anything else is said, never applied. The rate goes
// to the protocol's own setting (Settings::characterBaud: CRSF's in its steps, else UART's), and is
// offered as that setting keeps it; one outside the setting's range is never offered.
uint32_t ApplicationController::baudHintRate() const {
    using decoding::Protocols;
    const auto &search = decoder_.baudSearch();
    if (search.state != decoding::DecodeJob::BaudSearch::State::Done || !search.hint.confirmed ||
        search.settingsHash != decoder_.settings().hash()) return 0;
    const auto protocol = decoder_.settings().protocol;
    const uint32_t rate = Protocols::characterBaud(protocol, search.hint.baud);
    return Protocols::characterBaudValid(protocol, rate) ? rate : 0;
}
void ApplicationController::baudAction(uint32_t now) {
    const auto &search = decoder_.baudSearch();
    if (const uint32_t rate = baudHintRate()) {
        auto settings = prefs_.scope.decoder;
        settings.characterBaud(rate);
        const unsigned valid = search.hint.valid, invalid = search.hint.invalid;
        applyDecoder(settings, now);
        decoder_.forgetBaudSearch(); // Never applied twice, also when the rate equals the one in force.
        char text[128];
        const char *mode = decoding::Protocols::name(settings.protocol);
        i18n::format<TextId::DecodeBaudApplied>(text, sizeof text, mode, i18n::Integer(long(settings.characterBaud())), i18n::Integer(long(valid)),
                                                i18n::Integer(long(invalid)));
        view_.notify(Tooltip::Done, text, now);
        return;
    }
    if (decoder_.running()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgDetectBaudDecoderBusy), now); return; }
    scope::FrameLease held;
    if (!data_.scopeHeld() || !data_.acquireScope(held)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgDetectBaudNeedsHoldTheRecordTo), now); return; }
    auto why = decoding::DecodeStatus::Unsupported;
    if (decoder_.searchBaud(held, &why)) { baudSearchWatched_ = true; return; }
    // The source problem in the words the decoder's table uses for it, so the fix is named.
    TextId reason = TextId::Count;
    switch (why) {
    case decoding::DecodeStatus::ChannelOff: reason = TextId::DecodeChannelOff; break;
    case decoding::DecodeStatus::Coupling: reason = TextId::DecodeCoupling; break;
    case decoding::DecodeStatus::ProbeTypes: reason = TextId::DecodeProbeTypes; break;
    case decoding::DecodeStatus::NoScale: reason = TextId::DecodeNoScale; break;
    case decoding::DecodeStatus::OutOfRange: reason = TextId::DecodeThresholdOutside; break;
    default: break;
    }
    if (reason == TextId::Count) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgDetectBaudCheckTheSourceAndScale), now); return; }
    char text[160];
    i18n::format<TextId::MsgDetectBaudCannotMeasure>(text, sizeof text, tr(reason));
    view_.notify(Tooltip::Unavailable, text, now);
}
// Once a search the user started ends (the next Scope display pass): no sure rate is explained with what to
// change, since the row itself has room only for "no sure rate". A stale or cancelled one is not.
void ApplicationController::baudSearchOutcome(uint32_t now) {
    using State = decoding::DecodeJob::BaudSearch::State;
    using Miss = decoding::DecodeJob::BaudSearch::Miss;
    const auto &search = decoder_.baudSearch();
    if (!baudSearchWatched_ || search.state == State::Running) return;
    baudSearchWatched_ = false;
    if (search.state != State::Done || search.miss == Miss::None || search.settingsHash != decoder_.settings().hash()) return;
    char text[160];
    switch (search.miss) {
    case Miss::Threshold: i18n::format<TextId::MsgDetectBaudCannotMeasure>(text, sizeof text, tr(TextId::DecodeThresholdOutside)); break;
    case Miss::FewEdges: i18n::copy(text, sizeof text, TextId::MsgDetectBaudFewEdges); break;
    case Miss::BitsTooShort: i18n::copy(text, sizeof text, TextId::MsgDetectBaudBitsTooShort); break;
    case Miss::TwoRates: i18n::copy(text, sizeof text, TextId::MsgDetectBaudTwoRates); break;
    default: i18n::copy(text, sizeof text, TextId::MsgDetectBaudNoCleanRate); break;
    }
    view_.notify(Tooltip::Unavailable, text, now);
}
void ApplicationController::baudHintText(char *out, size_t capacity) const {
    using State = decoding::DecodeJob::BaudSearch::State;
    const auto &search = decoder_.baudSearch();
    switch (search.state) {
    case State::Running: i18n::format<TextId::DecodeMeasuringPercent>(out, capacity, i18n::Integer(long(decoder_.searchPercent()))); return;
    case State::Cancelled: i18n::copy(out, capacity, TextId::DecodeCancelled); return;
    case State::Done:
        if (const uint32_t rate = baudHintRate()) { std::snprintf(out, capacity, "%lu? MENU", static_cast<unsigned long>(rate)); return; }
        if (search.settingsHash == decoder_.settings().hash()) { i18n::copy(out, capacity, TextId::DecodeNoSureRate); return; }
        break;
    case State::Idle: break;
    }
    i18n::copy(out, capacity, data_.scopeHeld() ? TextId::DecodeMenuMeasure : TextId::DecodeHoldFirst);
}
// Save CSV's value: the published result it would save, else why there is none (its state's word).
void ApplicationController::decoderSummary() {
    const bool enabled = decoder_.settings().enabled;
    const auto *shown = enabled ? decoder_.results().published() : nullptr;
    char text[48];
    i18n::copy(text, sizeof text, TextId::DecodeNoResult);
    if (shown && shown->status == decoding::DecodeStatus::Done)
        i18n::format<TextId::DecodeEventsRecord>(text, sizeof text, i18n::Integer(long(shown->count())), i18n::Integer(long(shown->key().sequence)));
    else if (shown) i18n::format<TextId::DecodeNoneStatus>(text, sizeof text, decoding::TableText::statusWord(shown->status, false));
    else if (enabled && decoder_.running()) i18n::copy(text, sizeof text, TextId::DecodeDecoding);
    decoderEditor_.result(text);
    baudHintText(text, sizeof text);
    decoderEditor_.baudHint(text);
    decoderEditor_.probes(data_.scopeRequest().probeKind);
}
void ApplicationController::openDecoder(unsigned row) { openDecoderPage(ui::DecoderProperties::Page::Main, row); }
void ApplicationController::openDecoderPage(ui::DecoderProperties::Page page, unsigned row) {
    decoderEditor_ = ui::DecoderProperties(decoder_.settings(), page);
    decoderSummary();
    openPanel(Panel::Decoder, decoderEditor_, row < decoderEditor_.count() ? row : 0);
}
bool ApplicationController::decoderPageBack() {
    using Page = ui::DecoderProperties::Page;
    if (panel_ != Panel::Decoder || decoderEditor_.page() == Page::Main) return false;
    const auto opener = ui::DecoderProperties::opener(decoderEditor_.page());
    openDecoderPage(Page::Main, ui::DecoderProperties(decoder_.settings()).index(opener));
    return true;
}
void ApplicationController::applyDecoder(const decoding::Settings &settings, uint32_t now) {
    const bool started = settings.enabled && !decoder_.settings().enabled;
    if (settings.protocol == decoding::Protocol::Plugin) {
        if (!settings.enabled) { // Off: the decoder's own, saved as from any protocol. That one is kept.
            auto off = prefs_.scope.decoder;
            off.enabled = 0;
            applyDecoder(off, now);
            return;
        }
        if (!decoding::PluginSource::name() || settings == decoder_.settings()) return;
        decoder_.configure(settings);
        data_.attachBackground(&decoder_);
    } else {
        const bool saved = settings == prefs_.scope.decoder;
        if (!settings.valid() || (saved && !decoder_.fromPlugin())) return;
        prefs_.scope.decoder = settings;
        configureDecoder(); // Another protocol, source or threshold: the old result is gone.
        if (!saved) changed(now);
    }
    if (started) decoderRow_ = 0;
    dataRefresh_ = true;
}
// DECode: settings (GitHub #217), the same path as a committed field. An open decoder panel is rebuilt
// from the settings in force, on the same row where it still has it: a list or number edit in progress
// there is dropped (the host's change wins, as SYST:POW:TIM's over Settings). A plugin that decodes gives way
// to the settings set here, the saved ones too: so its end is handled (showDecoder).
bool ApplicationController::remoteDecoder(const decoding::Settings &settings, uint32_t now) {
    if (!settings.valid()) return false;
    if (settings == prefs_.scope.decoder && !decoder_.fromPlugin()) return true;
    applyDecoder(settings, now);
    if (panel_ != Panel::Decoder) return true;
    const auto row = decoderEditor_.row(navigator_.row());
    decoderEditor_ = ui::DecoderProperties(prefs_.scope.decoder, decoderEditor_.page());
    if (!decoderEditor_.count()) decoderEditor_ = ui::DecoderProperties(prefs_.scope.decoder); // Its page went (DCF77 carrier: no thresholds).
    decoderSummary();
    const unsigned index = decoderEditor_.index(row);
    navigator_.reset(index < decoderEditor_.count() ? index : 0);
    view_.properties(decoderEditor_, navigator_);
    return true;
}
// Out of line: its buffers stay out of panelKeys' frame (on the deepest run() chain, test_stack_budget).
__attribute__((noinline)) void ApplicationController::decoderPanelKeys(uint32_t keys, uint32_t now) {
    const auto key = fieldKeys(keys, decoderEditor_, now);
    if (key == FieldKey::Open) { // Protocol settings or Thresholds: their page from its first row.
        openDecoderPage(ui::DecoderProperties::opens(decoderEditor_.row(navigator_.row())), 0);
        return;
    }
    if (key == FieldKey::Action) { // Save CSV: the result its value named. Detect baud: search, or apply.
        const auto row = decoderEditor_.row(navigator_.row());
        if (row == ui::DecoderProperties::Row::SaveCsv) saveDecoderCsv(now);
        if (row == ui::DecoderProperties::Row::DetectBaud) baudAction(now);
    } else if (key == FieldKey::Committed) applyDecoder(decoderEditor_.settings(), now);
    else return;
    // The editor stays (its LIN ID cursor too) unless the settings in force differ from it: a refused
    // field, or the rate Detect baud applied, which the Baud row shows and the next field keeps.
    if (decoderEditor_.settings() != decoder_.settings()) decoderEditor_ = ui::DecoderProperties(decoder_.settings(), decoderEditor_.page());
    decoderSummary();
    view_.properties(decoderEditor_, navigator_);
}
// For sparse traffic, qualify the idle pulse at its trailing edge (the first START). Leave time
// before the trigger to establish the UART phase and after it for a burst and a trailing idle gap.
[[gnu::noinline]] void ApplicationController::rs485BurstCapture(uint32_t now) {
    const auto &settings = decoder_.settings();
    if (settings.protocol != decoding::Protocol::Rs485 || settings.view != decoding::View::Table ||
        data_.scopeHeld() || decoderDetail_) return;
    auto request = data_.scopeRequest();
    auto &trigger = request.trigger;
    const unsigned sources = settings.sources();
    for (unsigned channel = 0; channel < 2; ++channel) {
        if (!(sources & (1u << channel))) continue;
        if (!request.frontend.enabled[channel]) {
            view_.notify(Tooltip::Unavailable, tr(TextId::DecodeChannelOff), now);
            return;
        }
        if (request.frontend.coupling[channel] != scope::Coupling::Dc) {
            view_.notify(Tooltip::Unavailable, tr(TextId::DecodeCoupling), now);
            return;
        }
    }
    if (!settings.oneProbeType(request.probeKind[0], request.probeKind[1])) {
        view_.notify(Tooltip::Unavailable, tr(TextId::DecodeProbeTypes), now);
        return;
    }
    if (settings.rs485.source == decoding::Rs485Source::Receiver) {
        const auto source = settings.channel;
        const auto input = data_.scopeChannelFor(request, source);
        if (!input.calibrated || !(input.voltsPerCode > 0)) {
            view_.notify(Tooltip::Unavailable, tr(TextId::DecodeNoScale), now);
            return;
        }
        const double voltsPerCode = input.voltsPerCode * input.probeNumerator / input.probeDenominator;
        const double code = settings.thresholdMv[source] / (1000 * voltsPerCode) + input.zeroCode;
        if (!(code >= -128 && code <= 127)) {
            view_.notify(Tooltip::Unavailable, tr(TextId::MsgAutoCannotApplyAcquisition), now);
            return;
        }
        trigger.channel = scope::Channel(source);
        trigger.level = int16_t(std::lround(code));
    }
    const auto &uart = settings.uart;
    using decoding::protocols::CharacterFormat;
    using decoding::protocols::Parity;
    constexpr unsigned idleBits = decoding::protocols::UartOptions{}.groupIdleBits;
    const CharacterFormat format{uart.dataBits, Parity(uart.parity), uart.stopHalfBits, bool(uart.msbFirst)};
    // Nine divisions follow the 10% pretrigger. Size them for 32 characters and the decoder's idle gap.
    const uint64_t after = (32 * format.milliBits() + 1000 * idleBits) * 1000000ULL;
    const uint64_t nsPerDiv = (after + 9 * uart.baud - 1) / (9 * uart.baud);
    request.timebaseNs = scope::Timebases::nearest(double(nsPerDiv));
    if (request.timebaseNs < nsPerDiv) request.timebaseNs = scope::Timebases::step(request.timebaseNs, 1);
    const bool negativeLine = settings.rs485.source == decoding::Rs485Source::Difference && trigger.channel == scope::Channel::Ch2;
    const bool idleLow = bool(settings.rs485.inverted) != negativeLine;
    trigger.edge = idleLow ? scope::Edge::Falling : scope::Edge::Rising;
    trigger.type = scope::TriggerType::Width;
    trigger.mode = scope::TriggerMode::Normal;
    trigger.condition = scope::TriggerCondition::Greater;
    trigger.minimumNs = uint32_t((uint64_t(idleBits) * 1000000000 + uart.baud - 1) / uart.baud);
    trigger.position = 100;
    if (!applyEdited(request, now, LevelIntent::Set)) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgAutoCannotApplyAcquisition), now);
        return;
    }
    if (scopeAdjustmentsEnabled()) scopeAdjustment(tr(TextId::TimePerDivision), request.timebaseNs / 1e9, "s", now, "/div");
}

// Plan §4.4. F1 Protocol and F2 View open the panel on their row; F3 Jump; F4 Off leaves the decoder (the
// job stops and lets its record go, the settings and the last view stay saved), or Detail back to the table; MENU opens
// the selected event's Detail and closes it again; Up/Down choose an event (Detail: scroll), Left/Right
// a page (Detail: the event before or after); HOLD as on the Scope.
// Out of line: its buffers stay out of panelKeys' frame (on the deepest run() chain, test_stack_budget).
__attribute__((noinline)) void ApplicationController::decoderKeys(uint32_t keys, uint32_t now) {
    if (holdKeys(keys, now)) return;
    if (keys == Keypad::AutoRange) { rs485BurstCapture(now); return; }
    if (keys & Keypad::F1) { decoderDetail_ = false; openDecoder(ui::DecoderProperties(decoder_.settings()).index(ui::DecoderProperties::Row::Protocol)); return; }
    if (keys & Keypad::F2) { decoderDetail_ = false; openDecoder(ui::DecoderProperties(decoder_.settings()).index(ui::DecoderProperties::Row::View)); return; }
    if (keys & Keypad::F3) { jumpToEvent(now); return; }
    if (decoderDetail_ && (keys & (Keypad::F4 | Keypad::Menu))) { decoderDetail_ = false; return; } // Back to the table only.
    if (keys & Keypad::F4) {
        auto settings = decoder_.settings();
        settings.enabled = 0;
        applyDecoder(settings, now);
        return;
    }
    const auto *shown = decoderResult();
    const unsigned count = shown ? shown->count() : 0, page = view_.decodeTable().rows();
    if (!count) return;
    unsigned row = decoderRow_ < count ? decoderRow_ : count - 1;
    if (keys & Keypad::Menu) { decoderDetail_ = true; decoderLine_ = 0; return; }
    if (decoderDetail_) {
        if (keys & Keypad::Up) decoderLine_ = uint16_t(decoderLine_ ? decoderLine_ - 1 : 0);
        if (keys & Keypad::Down) {
            decoding::TableText::Line line; // Scrolled while a page more is there.
            if (decoding::TableText::detail(*shown, row, decoder_.settings(), decoderLine_ + page, line)) ++decoderLine_;
        }
        if (keys & (Keypad::Left | Keypad::Right)) {
            row = keys & Keypad::Left ? (row ? row - 1 : 0) : (row + 1 < count ? row + 1 : count - 1);
            decoderLine_ = 0;
        }
        decoderRow_ = uint16_t(row);
        return;
    }
    if (keys & Keypad::Up) row = row ? row - 1 : 0;
    if (keys & Keypad::Down) row = row + 1 < count ? row + 1 : count - 1;
    if (keys & Keypad::Left) row = row > page ? row - page : 0;
    if (keys & Keypad::Right) row = row + page < count ? row + page : count - 1;
    decoderRow_ = uint16_t(row);
}
// F3 Jump (plan §5.5): the trace at the selected event, only on the very record it was decoded from:
// held (HOLD) and with the result's full key. A new analog record is never taken for it: RAW UNAVAILABLE.
// Decoder only shows Split for it (the table stays).
void ApplicationController::jumpToEvent(uint32_t now) {
    const auto *shown = decoderResult();
    if (!shown || decoderRow_ >= shown->count()) return;
    scope::FrameLease held;
    if (!data_.scopeHeld() || !data_.acquireScope(held) || !decoder_.shows(held.view().metadata())) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgRawUnavailableJumpNeedsTheDecodedRecord), now);
        return;
    }
    const auto &m = held.view().metadata();
    const auto &e = shown->event(decoderRow_);
    auto options = view_.waveform().options();
    // The window without pan, then the pan (ppb of the record) that centres the event in it.
    plot::Viewport base;
    auto zero = options; zero.panPpb = 0;
    const auto &shownViewport = view_.waveform().model().viewport();
    const unsigned width = shownViewport.width > 1 ? shownViewport.width : unsigned(plot::PlotFrame::PlotWidth);
    if (m.samples < 2 || !base.calculate(m, zero, width, shownViewport.height ? shownViewport.height : 1)) return;
    const int64_t centre = (int64_t(e.first) + int64_t(e.last)) * 32768; // Q16 of the middle point.
    const int64_t shift = centre - int64_t(base.spanQ16 / 2) - base.startQ16;
    const double pan = std::round(double(shift) * plot::Options::PanFull / (double(m.samples - 1) * 65536));
    held.release();
    if (decoder_.settings().view == decoding::View::Table) {
        auto settings = decoder_.settings();
        settings.view = decoding::View::Split;
        applyDecoder(settings, now);
    }
    beginHeldView(); // HOLD exploration: RUN brings the view back.
    options.panPpb = int32_t(std::clamp<double>(pan, -plot::Options::PanFull, plot::Options::PanFull));
    view_.waveform().configure(options);
    decoderDetail_ = false;
    dataRefresh_ = true;
}
void ApplicationController::syncHostRecord(uint32_t now) {
    auto &hosts = data_.frameHosts();
    decoder_.hostDemand(hosts.demanding(now));
    if (const auto *shared = decoder_.hostRecord())
        if (!hosts.owed(shared->metadata().sequence, decoder_.hostSharedAt(), now)) decoder_.dropHostRecord();
}
void ApplicationController::configureDecoder() {
    decoder_.configure(prefs_.scope.decoder);
    data_.attachBackground(prefs_.scope.decoder.enabled ? &decoder_ : nullptr);
}
// Plan §5.3, RUN Complete and HOLD under a drawn trace: the trace follows the job. A new record goes
// to the job first and is shown when its result is published (handOver), so the trace, its
// annotations and the table are one record; records that come while one is read are not shown
// (counted as skipped). A record decoded before (HOLD), or one the job does not take (a status
// at once), is shown as it is. Off: the newest record, as always.
bool ApplicationController::scopeFrame(scope::FrameLease &frame) {
    if (!decoder_.settings().enabled) return data_.acquireScope(frame);
    decoder_.keepForDisplay(true);
    if (decoder_.handOver(frame)) return true;
    if (decoder_.running()) { noteSkipped(); return false; }
    if (!data_.acquireScope(frame)) return false;
    return !decoder_.offer(frame); // Taken: shown when read through.
}
void ApplicationController::feedDecoder() {
    if (pluginStream()) return;
    decoder_.keepForDisplay(false);
    if (decoder_.running()) { noteSkipped(); return; }
    scope::FrameLease frame;
    if (!data_.acquireScope(frame)) return;
    decoderOffered_ = frame.view().metadata().sequence;
    decoder_.offer(frame);
}
void ApplicationController::noteSkipped() {
    scope::FrameLease newer;
    if (data_.acquireScope(newer, false)) decoder_.offer(newer); // Counted once per record, never taken.
}
// Under a trace only the result of the record it shows; without one the newest result.
const decoding::ResultSet *ApplicationController::decoderResult() const {
    if (!view_.traceDrawn()) return decoder_.results().published();
    const auto &model = view_.waveform().model();
    return model.hasFrame() ? decoder_.shows(model.metadata()) : nullptr;
}
void ApplicationController::showDecoder(uint32_t now) {
    if (decoder_.fromPlugin()) {
        if (decoding::PluginSource::name()) decoder_.followPlugin(now);
        else remoteDecoder(prefs_.scope.decoder, now); // It stopped: an open panel shows it too.
    }
    const auto &settings = decoder_.settings();
    baudSearchOutcome(now);
    if (panel_ == Panel::Decoder && settings.enabled) { // The panel's live values (search progress, result).
        char hint[24];
        baudHintText(hint, sizeof hint);
        if (std::strcmp(hint, decoderEditor_.baudHint())) { decoderSummary(); view_.properties(decoderEditor_, navigator_); }
    }
    if (!settings.enabled) { // Off: the view is told once (F4, Protocol Off), then nothing a pass.
        if (view_.decoderShown()) { view_.decoder(false, settings.view); tableHistory().clear(); }
        decoderDetail_ = false;
        return;
    }
    view_.decoder(true, settings.view);
    const auto &results = decoder_.results();
    decoderRate_.update(results.revision(), results.published() != nullptr, now);
    const auto *shown = decoderResult();
    const unsigned count = shown ? shown->count() : 0;
    if (decoderRow_ >= count) decoderRow_ = uint16_t(count ? count - 1 : 0);
    if (!count) decoderDetail_ = false;
    decoding::TableText::Counters counters;
    counters.recordsPerSecondX10 = decoderRate_.perSecondX10();
    counters.age = decoderRate_.age(now, counters.ageMs);
    counters.skipped = decoder_.skipped();
    counters.exporting = decoder_.results().held(); // The decoder waits for an export (EXPORT).
    decoding::TableText::Line info;
    // Avoid flashing "DEC xx%" on the info line during fast continuous Roll/Run refreshes (< 300 ms).
    const auto *building = (shown && counters.age && counters.ageMs < 300) ? nullptr : decoder_.decoding();
    decoding::TableText::info(decoder_.settings(), shown, building, counters, info);
    // GitHub #477: the live RS-485 Table (RUN, no trace, no Roll) lists the rows of earlier records above the newest
    // result. HOLD and the traced views show the record's own result only, and resume without the result then on show.
    auto &history = tableHistory();
    const bool listed = settings.protocol == decoding::Protocol::Rs485 && !data_.scopeRequest().rolling();
    const bool live = listed && settings.view == decoding::View::Table && !view_.traceDrawn() && !data_.scopeHeld();
    if (!listed) history.clear();
    else if (!live) history.pause();
    else history.observe(results.published(), results.revision(), decoder_.settings().uart);
    ui::DecodeTable::Content table;
    table.set = shown; table.sets = &results; table.revision = results.revision(); table.selected = decoderRow_;
    table.history = live ? &history : nullptr; table.historyVersion = history.version();
    table.empty = tr(decoding::TableText::empty(shown, decoder_.running()));
    table.settings = &decoder_.settings(); table.detail = decoderDetail_; table.detailLine = decoderLine_;
    view_.decoderResults(table, info, view_.traceDrawn() ? shown : nullptr);
}
} // namespace openosc
