#include "openosc/application/controller.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/platform/input.hpp"
#include <cstdio>
#include <new>
#include <type_traits>

// GEN > Waveform > AWG file (both boards, GitHub #175, docs/AWG.md): the /openosc/AWG list (its folders
// too, GitHub #666: MENU opens one, "../" goes up), and the chosen
// CSV read a slice a main-loop pass into the generator's stage (the waveform in force stays until the
// whole file is validated), then committed. Up/Down select (the selected file's waveform beside the
// list once it rests, AwgPreview), MENU (or Right, F1) loads, F4 back to WAVEFORM; MODE leaves as
// anywhere (the browser and an unfinished load go, serviceAwgFiles).
namespace openosc {
// Keep the prompt in the browser, with its validated stage. Cancel and F4 return to the same
// file. No separate confirmation panel can outlive the stage or re-open the wrong menu.
class ApplicationController::AwgBrowser final : public AwgFiles {
public:
    using AwgFiles::AwgFiles;
    AwgPreview preview;
    using Table = generator::ArbitraryBanks::Table;
    static_assert(sizeof(Table) == sizeof(AwgPreview::Codes));
    // One table from the LVGL heap, when first needed: the preview's codes between loads, or (ZT703S,
    // both banks taken) the stage's scratch during one, so never both at once.
    Table *spare = nullptr;
    ~AwgBrowser() { if (spare) lv_free(spare); } // After abortArbitrary (closeAwgFiles): no stage holds it.
    Table *memory() {
        if (!spare) spare = static_cast<Table *>(lv_malloc(sizeof(Table)));
        return spare;
    }
    // Only while the browser holds no stage: the list alone, no load reading and no question open.
    void lendPreview() { if (memory()) preview.lend(*spare); }
    Table *scratch() {
        if (!memory()) return nullptr;
        preview.release(*this); // Its picture goes; it reads again after the load.
        return spare;
    }
    struct Choice final : ui::PropertyList {
        const char *title() const override { return tr(live ? TextId::AwgSwitchLive : suggested ? TextId::SampleRateTitle : TextId::AwgFile); }
        const char *notice() const override { return file; }
        unsigned count() const override { return suggested ? 3 : 2; }
        ui::PropertyKind kind(unsigned) const override { return ui::PropertyKind::Action; }
        void name(unsigned row, char *out, size_t size) const override {
            if (row == 2) i18n::format<TextId::AwgUseRate>(out, size, i18n::Integer(long(suggested)));
            else std::snprintf(out, size, "%s", tr(!row ? TextId::Cancel : suggested ? TextId::AwgKeepRate : TextId::ShapeArbitrary));
        }
        const char *file = nullptr;
        uint32_t suggested = 0;
        bool live = false;
    } choice;
};

void ApplicationController::beginGeneratorEditor(ui::GeneratorEditor::Page page) {
    const auto &output = data_.generator();
    const auto snapshot = output.snapshot();
    generatorEditor_.begin(output.settings(), page, snapshot.timerHz);
    const bool file = snapshot.arbitrarySource == generator::ArbitrarySource::File;
    // The file's own name in the row: its folders are in the list (GitHub #666).
    generatorEditor_.arbitrary({snapshot.arbitrarySamples, snapshot.arbitraryPoints, snapshot.arbitraryRevision,
                                file ? generator::AwgFilename::leaf(preferences_.awgFile()) : ""});
}
void ApplicationController::openAwgFiles(uint32_t now) {
    if (!awgFiles_) {
        void *memory = lv_malloc(sizeof(AwgBrowser));
        if (!memory) { view_.notify(Tooltip::Critical, tr(TextId::MsgNotEnoughMemoryForTheFileList), now); return; }
        awgFiles_ = new (memory) AwgBrowser(fs_);
    }
    panel_ = Panel::AwgFiles;
    if (!awgFiles_->refresh()) view_.notify(Tooltip::Critical, awgFiles_->error(), now);
    showAwgFiles();
    refreshSoftKeys();
}
void ApplicationController::closeAwgFiles(bool toPanel) {
    if (awgFiles_) {
        view_.dismissNotice(ApplicationView::Notice::AwgLoading);
        data_.generator().abortArbitrary(awgFiles_); // An unfinished load: the waveform in force stays.
        awgFiles_->~AwgBrowser();                       // Closes its file.
        lv_free(awgFiles_);
        awgFiles_ = nullptr;
    }
    if (!toPanel) return;
    using Editor = ui::GeneratorEditor;
    openGeneratorPage(Editor::Page::Wave, Editor::Row::File);
}
void ApplicationController::showAwgFiles() {
    if (!awgFiles_ || !uiReady_) return;
    auto page = awgFiles_->list();
    awgFiles_->preview.describe(page, *awgFiles_);
    view_.awgFiles(page);
}
void ApplicationController::awgFileKeys(uint32_t keys, uint32_t now) {
    if (!keys || !awgFiles_) return;
    auto &choice = awgFiles_->choice;
    if (choice.file) {
        using Outcome = ui::PropertyNavigator::Outcome;
        const auto outcome = navigator_.keys(keys, choice);
        if (outcome == Outcome::Back || (outcome == Outcome::Activate && !navigator_.row())) {
            data_.generator().abortArbitrary(awgFiles_);
            choice.file = nullptr;
            showAwgFiles();
            refreshSoftKeys();
        } else if (outcome == Outcome::Activate) {
            finishAwgFile(navigator_.row() == 2 ? choice.suggested : data_.generator().settings().arbitrarySamplesPerSecond, now);
        } else view_.properties(choice, navigator_);
        return;
    }
    if (keys & Keypad::F4) { closeAwgFiles(true); return; } // Also cancels a load in progress.
    if (awgFiles_->reading()) return;
    if (keys & (Keypad::Up | Keypad::Down)) {
        if (!awgFiles_->move(keys & Keypad::Down ? 1 : -1) && awgFiles_->error()) view_.notify(Tooltip::Critical, awgFiles_->error(), now);
        showAwgFiles();
        refreshSoftKeys(); // Load on a file, Open on a folder.
        return;
    }
    if (!(keys & (Keypad::Menu | Keypad::Right | Keypad::F1)) || !awgFiles_->count()) return;
    if (awgFiles_->directory()) { // Into a folder, or up from "../" (GitHub #666).
        if (!awgFiles_->enter() && awgFiles_->error()) view_.notify(Tooltip::Critical, awgFiles_->error(), now);
        showAwgFiles();
    } else loadAwgFile(now);
    refreshSoftKeys();
}
bool ApplicationController::arbitraryStaged(generator::ArbitraryBanks::Stage stage, uint32_t now) {
    using Stage = generator::ArbitraryBanks::Stage;
    if (stage == Stage::Ready) return true;
    view_.notify(Tooltip::Unavailable, tr(stage == Stage::Busy ? TextId::MsgAwgMemoryInUseOverUsb
                                          : stage == Stage::Conflict ? TextId::MsgTurnTheOutputOffOrSelectAwg
                                                                     : TextId::MsgNoAwgOnThisGenerator), now);
    return false;
}
void ApplicationController::loadAwgFile(uint32_t now) {
    auto &output = data_.generator();
    if (data_.zeroBusy() || bodeOwns()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgGeneratorInUse), now); return; }
    auto stage = output.beginArbitrary(awgFiles_);
#if OPENOSC_BOARD == 703
    if (stage == generator::ArbitraryBanks::Stage::Conflict) { // Built-in DAC signal playing and an earlier AWG table loaded.
        if (auto *scratch = awgFiles_->scratch()) stage = output.beginArbitrary(awgFiles_, scratch);
    }
#endif
    if (!arbitraryStaged(stage, now)) return;
    if (!awgFiles_->open()) { output.abortArbitrary(awgFiles_); view_.notify(Tooltip::Critical, awgFiles_->error(), now); return; }
    char text[128];
    i18n::format<TextId::AwgLoading>(text, sizeof text, awgFiles_->path());
    view_.notify(Tooltip::Progress, text, now, ApplicationView::Notice::AwgLoading);
}
void ApplicationController::serviceAwgFiles(uint32_t now) {
    if (!awgFiles_) return;
    if (panel_ != Panel::AwgFiles) { closeAwgFiles(false); return; } // MODE, Remote, a shutdown, any other path.
    if (!awgFiles_->reading()) { // The list alone: the selected file's preview, a slice a pass.
        if (awgFiles_->choice.file) return; // Its stage holds the scratch (ZT703S).
        awgFiles_->lendPreview();
        if (awgFiles_->preview.service(*awgFiles_, now)) showAwgFiles();
        return;
    }
    auto &output = data_.generator();
    generator::OutputStage<std::remove_reference_t<decltype(output)>> stage(output, awgFiles_);
    const auto step = awgFiles_->read(stage);
    if (step == AwgFiles::Step::More) return;
    view_.dismissNotice(ApplicationView::Notice::AwgLoading);
    if (step == AwgFiles::Step::Failed) {
        output.abortArbitrary(awgFiles_);
        view_.notify(Tooltip::Critical, awgFiles_->error(), now);
        refreshSoftKeys();
        return;
    }
    auto &choice = awgFiles_->choice;
    const uint32_t current = output.settings().arbitrarySamplesPerSecond;
    const uint32_t rate = AwgFiles::suggestedRate(awgFiles_->name());
    choice.suggested = rate != current && generator::ArbitraryLimits::rate(rate, output.snapshot().timerHz) ? rate : 0;
    choice.live = output.enabled();
    if (choice.suggested || choice.live) {
        choice.file = awgFiles_->path(); // Unchanged while the question is open (no move).
        openPanel(Panel::AwgFiles, choice);
        refreshSoftKeys();
        return;
    }
    finishAwgFile(current, now);
}
void ApplicationController::finishAwgFile(uint32_t rate, uint32_t now) {
    auto &output = data_.generator();
    const unsigned points = awgFiles_->points();
    // SCPI, the clock or the output may have changed while the question was open.
    auto &choice = awgFiles_->choice;
    if (choice.live != output.enabled()) {
        // A host changed ON/OFF. Require a new decision with Cancel selected.
        choice.live = output.enabled();
        openPanel(Panel::AwgFiles, choice);
        return;
    }
    if (data_.zeroBusy() || bodeOwns() ||
        !generator::ArbitraryLimits::rate(rate, output.snapshot().timerHz) ||
        !commitArbitrary(awgFiles_, points, generator::ArbitrarySource::File, now, rate)) {
        output.abortArbitrary(awgFiles_);
        awgFiles_->choice.file = nullptr;
        showAwgFiles();
        view_.notify(Tooltip::Critical, tr(TextId::MsgNotLoadedWaveformMemoryOrRateUnavailable), now);
        refreshSoftKeys();
        return;
    }
    preferences_.awgFile(awgFiles_->path()); // From /openosc/AWG, checked in the list to fit.
    char text[128];
    i18n::format<TextId::AwgLoaded>(text, sizeof text, preferences_.awgFile(), i18n::Integer(long(points)));
    view_.notify(Tooltip::Done, text, now);
    closeAwgFiles(true);
}
ui::SoftKeys ApplicationController::awgSoftKeys() const {
    if (awgFiles_ && awgFiles_->choice.file) return ui::SoftKeys::cancel("");
    ui::SoftKeys keys;
    keys.keys[3] = {TextId::Back, TextId::MsgWaveform, true};
    if (awgFiles_ && awgFiles_->count() && !awgFiles_->reading())
        keys.keys[0] = {awgFiles_->directory() ? TextId::MsgOpen : TextId::MsgLoad, "MENU", true};
    return keys;
}
} // namespace openosc
