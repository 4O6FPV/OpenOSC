#include "openosc/application/controller.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/scope/trigger_phase.hpp"
#include "lvgl.h"
#include <cstdio>
#include <new>

namespace openosc {
namespace {
bool timeView(plot::Mode mode) { return mode == plot::Mode::Time || mode == plot::Mode::SpectrumOverlay; }
} // namespace

// Keep the unscaled table while this panel is open. Level and polarity edits in RUN must
// transform the previewed waveform even after the capture buffer has been reused.

struct ApplicationController::CloneWorkspace {
    struct Confirm final : ui::PropertyList {
        const char *title() const override { return tr(TextId::AwgSwitchLive); }
        unsigned count() const override { return 2; }
        ui::PropertyKind kind(unsigned) const override { return ui::PropertyKind::Action; }
        TextId nameId(unsigned row) const override { return row ? TextId::CloneSend : TextId::Cancel; }
    } confirm;
    bool confirming = false;
    ui::CloneDraft draft;
    uint16_t fullRange[generator::ArbitraryLimits::MaximumPoints];
    void updateLevels() {
        if (draft.result.ok())
            scope::WaveformClone::scale(fullRange, draft.codes, draft.result.points, draft.request.levelPercent, draft.request.invert);
        ++draft.revision;
        sentRevision = 0;
    }
    ui::WaveformCloneProperties list{&draft};
    uint32_t sentRevision = 0;   // The generator's table revision once this panel's waveform went to it.
#if OPENOSC_BOARD == 703
    generator::ArbitraryBanks::Table *scratch = nullptr; // A third bank while a built shape plays (as the AWG loader).
#endif
};
void ApplicationController::openClone(uint32_t now) {
    if (!timeView(view_.waveform().options().mode)) {
        view_.notify(Tooltip::Unavailable, tr(TextId::CloneTimeView), now);
        return;
    }
    if (!clone_) {
        void *memory = lv_malloc(sizeof(CloneWorkspace));
        if (!memory) { view_.notify(Tooltip::Critical, tr(TextId::MsgNotLoadedWaveformMemoryOrRateUnavailable), now); return; }
        clone_ = new (memory) CloneWorkspace;
        clone_->draft.request.channel = uint8_t(selectedChannel_ & 1);
    }
    pushScopeReturn();
    computeClone();
    openPanel(Panel::Clone, clone_->list, ui::WaveformCloneProperties::Part);
}
void ApplicationController::closeClone() {
    if (!clone_) return;
    data_.generator().abortArbitrary(clone_);
#if OPENOSC_BOARD == 703
    if (clone_->scratch) lv_free(clone_->scratch);
#endif
    clone_->~CloneWorkspace();
    lv_free(clone_);
    clone_ = nullptr;
}
void ApplicationController::serviceClone() {
    if (clone_ && panel_ != Panel::Clone) closeClone(); // Back, MODE, a remote menu, any other path.
}
// The record on show (else the newest), the part the settings choose, the generator's limits at its clock.
void ApplicationController::computeClone(bool newest) {
    auto &d = clone_->draft;
    const auto &widget = view_.waveform();
    const auto &model = widget.model();
    const auto &options = widget.options();
    auto v = model.viewport();
    scope::FrameLease lease;
    const bool rolling = model.hasFrame() && model.metadata().rolling;
    const bool shown = !newest && model.hasFrame() && data_.acquireShownScope(lease, model.metadata());
    bool held = shown;
    if (!shown && !rolling && data_.acquireScopeWait(lease)) {
        const auto &frame = lease.view();
        held = v.calculate(frame.metadata(), options, v.width, v.height, plot::TriggerPhase::before(frame, options));
    }
    d.cursors = options.cursors.time;
    if (!d.cursors && d.request.section == scope::CloneRequest::Section::Cursors) d.request.section = scope::CloneRequest::Section::Screen;
    for (unsigned c = 0; c < 2; ++c) d.channelNumber[c] = uint8_t(view_.channelView().number(c));
    const double first = double(v.startQ16) / 65536, span = double(v.spanQ16) / 65536;
    if (d.request.section == scope::CloneRequest::Section::Cursors) {
        d.request.first = first + span * options.cursors.xA / 1000;
        d.request.last = first + span * options.cursors.xB / 1000;
    } else { d.request.first = first; d.request.last = first + span; }
    using Limits = generator::ArbitraryLimits;
    d.request.minimumPoints = Limits::MinimumPoints;
    d.request.maximumPoints = Limits::MaximumPoints;
    const auto timerHz = data_.generator().snapshot().timerHz;
    d.request.maximumRate = Limits::maximumSamplesPerSecond(timerHz);
    d.request.sampleClock = OPENOSC_BOARD == 706 ? generator::ModuleArbitraryLimits::ClockHz : timerHz;
    auto request = d.request;
    request.levelPercent = 100;
    request.invert = false;
    d.result = held && v.spanQ16 ? scope::WaveformClone::make(lease.view(), request, clone_->fullRange) : scope::CloneResult{};
    if (rolling) d.result.status = scope::CloneResult::Status::Rolling;
    clone_->updateLevels();
    d.preview = data_.generator().settings();
    d.preview.continuous();
    d.preview.shape = generator::Shape::Arbitrary;
    if (d.result.ok()) d.preview.arbitrarySamplesPerSecond = d.result.rate;
}
void ApplicationController::cloneKeys(uint32_t keys, uint32_t now) {
    if (!keys || !clone_) return;
    if (!timeView(view_.waveform().options().mode)) { // A host may have switched to FFT, Eye or XY.
        backPanel();
        view_.notify(Tooltip::Unavailable, tr(TextId::CloneTimeView), now);
        return;
    }
    using Rows = ui::WaveformCloneProperties;
    auto &list = clone_->list;
    if (clone_->confirming) {
        using Outcome = ui::PropertyNavigator::Outcome;
        const auto outcome = navigator_.keys(keys, clone_->confirm);
        if (outcome != Outcome::Back && outcome != Outcome::Activate) {
            view_.properties(clone_->confirm, navigator_);
            return;
        }
        const bool send = outcome == Outcome::Activate && navigator_.row() == 1;
        clone_->confirming = false;
        openPanel(Panel::Clone, list, Rows::Send);
        if (send) sendClone(now);
        return;
    }
    const auto key = fieldKeys(keys, list, now);
    const auto row = navigator_.row();
    if (key == FieldKey::Committed) {
        if (row == Rows::Level || row == Rows::Invert) clone_->updateLevels();
        else computeClone();
        view_.properties(list, navigator_);
    } else if (key == FieldKey::Action) {
        if (row == Rows::Send) {
            if (clone_->draft.result.ok() && data_.generator().enabled()) {
                clone_->confirming = true;
                openPanel(Panel::Clone, clone_->confirm); // Cancel is selected by default.
            } else sendClone(now);
        } else if (row == Rows::Save) saveClone(now);
        else if (row == Rows::Refresh) {
            computeClone(true);
            view_.properties(list, navigator_);
        }
    }
}
// Stage exactly the previewed codes. Keep the current output state and select the table and
// rate together. The waveform is volatile until this revision has been saved as an AWG file.
void ApplicationController::sendClone(uint32_t now) {
    const auto &r = clone_->draft.result;
    char text[160];
    if (!r.ok()) {
        ui::WaveformCloneProperties::describe(r, clone_->draft.channelNumber[clone_->draft.request.channel & 1], text, sizeof text);
        view_.notify(Tooltip::Unavailable, text, now);
        return;
    }
    if (bodeOwns() || data_.zeroBusy()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgNotLoadedWaveformMemoryOrRateUnavailable), now); return; }
    auto &output = data_.generator();
    const auto timerHz = output.snapshot().timerHz;
#if OPENOSC_BOARD == 703
    if (clone_->draft.request.sampleClock != timerHz) {
        // A remote clock change invalidates the preview's divider. Refresh explicitly before sending.
        view_.notify(Tooltip::Unavailable, tr(TextId::CloneRefresh), now);
        return;
    }
#endif
    if (!generator::ArbitraryLimits::rate(r.rate, timerHz)) {
        view_.notify(Tooltip::Unavailable, tr(TextId::CloneTooFast), now);
        return;
    }
    auto stage = output.beginArbitrary(clone_);
#if OPENOSC_BOARD == 703
    if (stage == generator::ArbitraryBanks::Stage::Conflict) { // A built-in DAC signal plays and a waveform is loaded: lend a third bank.
        if (!clone_->scratch) clone_->scratch = static_cast<generator::ArbitraryBanks::Table *>(lv_malloc(sizeof(generator::ArbitraryBanks::Table)));
        if (clone_->scratch) stage = output.beginArbitrary(clone_, clone_->scratch);
    }
#endif
    if (!arbitraryStaged(stage, now)) return;
    const unsigned points = r.points;
    const uint32_t rate = r.rate;
    bool staged = true;
    for (unsigned k = 0; k < points && staged; ++k) staged = output.putArbitrary(clone_, k, clone_->draft.codes[k]);
    if (!staged || !commitArbitrary(clone_, points, generator::ArbitrarySource::Remote, now, rate)) {
        output.abortArbitrary(clone_);
        view_.notify(Tooltip::Critical, tr(TextId::MsgNotLoadedWaveformMemoryOrRateUnavailable), now);
        return;
    }
    clone_->sentRevision = output.snapshot().arbitraryRevision;
    char count[12], frequency[24];
    std::snprintf(count, sizeof count, "%u", points);
    plot::Format::quantity(r.repeatHz, "Hz", frequency, sizeof frequency, 4);
    if (output.enabled()) i18n::format<TextId::CloneSent>(text, sizeof text, count, frequency);
    else i18n::format<TextId::CloneSentOff>(text, sizeof text, count, frequency);
    view_.notify(Tooltip::Done, text, now);
}
// CLONEnnn_<rate>Sps.csv in /openosc/AWG, in the AWG loader's format (its name suggests the rate when loaded);
// the waveform just sent from this panel is then the generator's file, restored at the next start.
void ApplicationController::saveClone(uint32_t now) {
    auto &d = clone_->draft;
    char text[160];
    if (!d.result.ok()) {
        ui::WaveformCloneProperties::describe(d.result, d.channelNumber[d.request.channel & 1], text, sizeof text);
        view_.notify(Tooltip::Unavailable, text, now);
        return;
    }
    if (!fs_.mounted() || fs_.readOnly() || storage::ensureDirectory(storage::Layout::Awg) != FR_OK) {
        view_.notify(Tooltip::Critical, tr(TextId::CloneSaveFailed), now);
        return;
    }
    char name[generator::AwgFilename::Capacity], path[96];
    auto *file = static_cast<FIL *>(lv_malloc(sizeof(FIL)));
    FRESULT opened = FR_EXIST;
    for (unsigned id = 1; file && id <= 999 && opened == FR_EXIST; ++id) {
        std::snprintf(name, sizeof name, "CLONE%03u_%luSps.csv", id, static_cast<unsigned long>(d.result.rate));
        std::snprintf(path, sizeof path, "%s/%s", storage::Layout::Awg, name);
        opened = f_open(file, path, FA_WRITE | FA_CREATE_NEW);
    }
    bool ok = opened == FR_OK;
    if (ok) {
        char chunk[192];
        size_t used = size_t(std::snprintf(chunk, sizeof chunk, "# OpenOSC waveform clone: %u points at %lu S/s\r\ncode\r\n", d.result.points,
                                           static_cast<unsigned long>(d.result.rate)));
        for (unsigned k = 0; ok && k <= d.result.points; ++k) {
            if (k == d.result.points || used > sizeof chunk - 8) {
                UINT written = 0;
                ok = f_write(file, chunk, UINT(used), &written) == FR_OK && written == used;
                used = 0;
            }
            if (k < d.result.points) used += size_t(std::snprintf(chunk + used, sizeof chunk - used, "%u\r\n", unsigned(d.codes[k])));
        }
        ok = f_close(file) == FR_OK && ok;
        if (!ok) f_unlink(path);
    }
    if (file) lv_free(file);
    if (!ok) { view_.notify(Tooltip::Critical, tr(TextId::CloneSaveFailed), now); return; }
    auto &output = data_.generator();
    // An edit invalidates sentRevision. A host can also replace the table or change its rate.
    if (output.settings().arbitrarySamplesPerSecond == d.result.rate && output.savedArbitrary(clone_->sentRevision)) {
        preferences_.awgFile(name);
        changed(now);
    }
    i18n::format<TextId::CloneSaved>(text, sizeof text, name);
    view_.notify(Tooltip::Done, text, now);
}
} // namespace openosc
