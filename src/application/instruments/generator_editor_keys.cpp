#include "openosc/application/controller.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/generator/capabilities.hpp"
#include "openosc/generator/frequency.hpp"
#include "openosc/platform/input.hpp"

namespace openosc {
#if defined(OPENOSC_LITE)
// The panel's draft of the generator in force (awg_keys.cpp adds the loaded AWG in FULL).
void ApplicationController::beginGeneratorEditor(ui::GeneratorEditor::Page page) {
    const auto &output = data_.generator();
    generatorEditor_.begin(output.settings(), page, output.snapshot().timerHz);
}
#endif
// A committed WAVEFORM/PARAMETERS/SWEEP / BURST field: shape, frequency, level, codes and amplitude as
// the editor normalised them, together; refused, the editor shows the generator in force. The output
// switch stays its own action. F1/F2/F3 go to the other panels (switchGeneratorPanel). MENU or Right
// opens AWG file (the file list), Sweep / Burst (its page, Back returns to its row) and Layout.
void ApplicationController::generatorEditorKeys(uint32_t keys, uint32_t now) {
    generatorPanelKeys(keys, now);
    refreshSoftKeys();
}
void ApplicationController::generatorPanelKeys(uint32_t keys, uint32_t now) {
    if (switchGeneratorPanel(keys, now)) return;
    const auto key = fieldKeys(keys, generatorEditor_, now);
#if !defined(OPENOSC_LITE)
    if (key == FieldKey::Open) {
        using Row = ui::GeneratorEditor::Row;
        switch (generatorEditor_.row(navigator_.row())) {
        case Row::Layout: openGeneratorLayout(false); return;
        case Row::File: openAwgFiles(now); return;
        case Row::Program: openGeneratorPage(ui::GeneratorEditor::Page::Program, Row::Sweep); return;
        default: return;
        }
    }
#endif
    if (key != FieldKey::Committed) return;
    if (!applyGenerator(generatorEditor_.settings(), now)) view_.notify(Tooltip::Unavailable, tr(TextId::MsgUnsupportedWaveformFrequencyDuty), now);
    beginGeneratorEditor(generatorEditor_.page());
    view_.properties(generatorEditor_, navigator_);
}
void ApplicationController::openGeneratorEditor(bool wave) {
    openGeneratorPage(wave ? ui::GeneratorEditor::Page::Wave : ui::GeneratorEditor::Page::Parameters, ui::GeneratorEditor::Row::Shape);
}
void ApplicationController::openGeneratorPage(ui::GeneratorEditor::Page page, ui::GeneratorEditor::Row row) {
    view_.focusParameter(page == ui::GeneratorEditor::Page::Wave ? 0 : 2);
    beginGeneratorEditor(page);
    openPanel(Panel::Generator, generatorEditor_, generatorEditor_.index(row));
    refreshSoftKeys();
}
bool ApplicationController::generatorPageBack() {
    using Editor = ui::GeneratorEditor;
    if (panel_ != Panel::Generator || generatorEditor_.page() != Editor::Page::Program) return false;
    openGeneratorPage(Editor::Page::Parameters, Editor::Row::Program);
    return true;
}
void ApplicationController::openFrequencyEditor() {
    const auto &settings = data_.generator().settings();
    view_.focusParameter(1);
    using Tuning = generator::Tuning;
    frequencyEditor_.begin(Tuning::value(settings), Tuning::maximum(settings, data_.generator().snapshot().timerHz), Tuning::minimum(settings),
                           settings.arbitrary());
    panel_ = Panel::Frequency;
    view_.frequencyEditor(frequencyEditor_);
    refreshSoftKeys();
}
// The field in progress is applied as on leaving it (MENU): a number's draft, the option a list
// shows, the frequency being edited. Refused, nothing changes, the draft stays on show and the panel
// stays open with a notice: nothing is dropped or applied silently.
bool ApplicationController::finishGeneratorField(uint32_t now) {
    if (panel_ == Panel::Frequency) {
        auto settings = data_.generator().settings();
        const auto before = settings;
        generator::Tuning::set(settings, frequencyEditor_.value());
        if (settings.same(before)) return true;
        if (applyGenerator(settings, now)) return true;
        view_.notify(Tooltip::Unavailable, settings.arbitrary() ? tr(TextId::MsgNotAppliedUnsupportedSampleRate) : tr(TextId::MsgNotAppliedUnsupportedOutputFrequency), now);
        view_.frequencyEditor(frequencyEditor_);
        return false;
    }
    // The field still open is finished on copies: only an accepted result changes anything. Refused,
    // the panel keeps its list, its open field (Choice cursor or Number draft, F4 still cancels it)
    // and draft exactly as they were, so the same switch can be tried again.
    auto editor = generatorEditor_;
    auto navigator = navigator_;
    if (navigator.mode() != ui::PropertyNavigator::Mode::Browse &&
        navigator.keys(Keypad::Menu, editor) == ui::PropertyNavigator::Outcome::Refused) {
        view_.notify(Tooltip::Unavailable, editor.notice() ? editor.notice() : tr(TextId::MsgNotApplied), now);
        return false;
    }
    if (editor.settings().same(data_.generator().settings()) || applyGenerator(editor.settings(), now)) return true;
    view_.notify(Tooltip::Unavailable, tr(TextId::MsgNotAppliedUnsupportedWaveformFrequencyDuty), now);
    return false;
}
bool ApplicationController::switchGeneratorPanel(uint32_t keys, uint32_t now) {
    // In FREQUENCY, F2 is its unit key (Hz/kHz/MHz): only F1 and F3 leave it.
    const uint32_t switches = keys & (Keypad::F1 | Keypad::F3 | (panel_ == Panel::Frequency ? 0U : uint32_t(Keypad::F2)));
    if (!switches) return false;
    const bool frequency = switches & Keypad::F2, wave = !frequency && (switches & Keypad::F1);
    const auto page = wave ? ui::GeneratorEditor::Page::Wave : ui::GeneratorEditor::Page::Parameters; // SWEEP / BURST: F3 to PARAMETERS.
    const bool there = frequency ? panel_ == Panel::Frequency
                                 : panel_ == Panel::Generator && generatorEditor_.page() == page;
    if (there || !finishGeneratorField(now)) return true; // Already there, or refused: stays.
    if (frequency) openFrequencyEditor();
    else openGeneratorEditor(wave);
    return true;
}
} // namespace openosc
