#include "openosc/application/controller.hpp"

namespace openosc {
#if !defined(OPENOSC_LITE)
// The saved looks to the view: block orders and Scope colours. Each is a no-op when the view
// already has it, and none reaches the capture, HOLD or the measurements.
void ApplicationController::applyLooks() {
    view_.scopeArrangement(prefs_.scope.arrangement);
    view_.generatorArrangement(prefs_.generatorArrangement);
    view_.meterArrangement(prefs_.meter.digitalArrangement, prefs_.meter.analogArrangement);
    view_.scopeAppearance(prefs_.scope.appearance);
}
#endif
const Theme &ApplicationController::activeTheme() const {
#if !defined(OPENOSC_LITE)
    if (themePreview_) return *themePreview_; // The theme list shows the framed one.
#endif
    return prefs_.useBuiltinTheme() ? Theme::builtin() : themes_.theme();
}
void ApplicationController::buildView(const plot::Options *plot) {
#if !defined(OPENOSC_LITE)
    releaseKeptTrend(); // The GUI heap whole for the new view.
    const auto filters = view_.waveform().filters(); // A rebuild keeps them, as it keeps `plot`.
#endif
    view_.build(activeTheme());
#if OPENOSC_PLUGINS
    rebuiltPlugins();
#endif
    const auto &saved = prefs_.theme == Preferences::ThemeMode::BuiltinDefaults ? Theme::builtin() : themes_.theme();
    view_.waveform().configure(plot ? *plot : saved.plot);
#if defined(OPENOSC_LITE)
    view_.scopeAppearance(prefs_.scope.appearance);
#else
    view_.waveform().filters(plot ? filters : saved.filters);
    applyLooks();
#endif
    dataRefresh_ = counterStale_ = true;
}
// A rebuild while the view is up (a theme, a language, missing fonts). Open Settings is redrawn by its
// caller (showSettings). From the measurement screen, activate it again after the rebuild restores
// its shell (GitHub #333, #336).
void ApplicationController::rebuildView() {
    const auto plot = view_.waveform().options();
    buildView(&plot);
    if (!state_.settingsOpen && panel_ == Panel::None) view_.measurement(state_);
}
#if !defined(OPENOSC_LITE)
// One LAYOUT list's keys: a committed position is saved and restyles the screen (applyLooks); the
// other rows already show the shifted order. True on Back (the caller opens the parent panel).
template<class Block> bool ApplicationController::layoutKeys(uint32_t keys, ui::ArrangementProperties<Block> &editor,
                                                             BlockOrder<Block> &field, uint32_t now) {
    if (!keys) return false;
    using Outcome = ui::PropertyNavigator::Outcome;
    const auto outcome = navigator_.keys(keys, editor);
    if (outcome == Outcome::Back) return true;
    if (outcome == Outcome::Changed) keepLayout(editor.order(), field, now);
    view_.properties(editor, navigator_);
    return false;
}
void ApplicationController::scopeLayoutKeys(uint32_t keys, uint32_t now) {
    if (layoutKeys(keys, scopeLayout_, prefs_.scope.arrangement, now)) backPanel(); // Display on its row, or Settings.
}
void ApplicationController::openGeneratorLayout(bool fromSettings) {
    generatorLayoutFromSettings_ = fromSettings;
    state_.settingsOpen = false;
    generatorLayout_ = ui::ArrangementProperties<GeneratorBlock>(TextId::GeneratorLayoutTitle, prefs_.generatorArrangement);
    openPanel(Panel::GeneratorLayout, generatorLayout_);
}
void ApplicationController::generatorLayoutKeys(uint32_t keys, uint32_t now) {
    if (!layoutKeys(keys, generatorLayout_, prefs_.generatorArrangement, now)) return;
    if (generatorLayoutFromSettings_) { returnToSettings(); return; } // Back to its row in Settings > Display > Appearance.
    using Editor = ui::GeneratorEditor; // Back to its row in PARAMETERS.
    openGeneratorPage(Editor::Page::Parameters, Editor::Row::Layout);
}
// The DMM's LAYOUT edits the order of the face shown when it opened (digital or analog).
void ApplicationController::openMeterLayout() {
    meterLayoutAnalog_ = prefs_.meter.analog();
    if (meterLayoutAnalog_) {
        analogLayout_ = ui::ArrangementProperties<AnalogBlock>(TextId::AnalogLayoutTitle, prefs_.meter.analogArrangement);
        openPanel(Panel::MeterLayout, analogLayout_);
    } else {
        digitalLayout_ = ui::ArrangementProperties<DigitalBlock>(TextId::DigitalLayoutTitle, prefs_.meter.digitalArrangement);
        openPanel(Panel::MeterLayout, digitalLayout_);
    }
}
void ApplicationController::meterLayoutKeys(uint32_t keys, uint32_t now) {
    const bool back = meterLayoutAnalog_ ? layoutKeys(keys, analogLayout_, prefs_.meter.analogArrangement, now)
                                         : layoutKeys(keys, digitalLayout_, prefs_.meter.digitalArrangement, now);
    if (!back) return;
    openMeterMenu(ui::MeterMenu::Page::Appearance, ui::MeterProperties::Layout); // Back to its row in Appearance.
}
// COLORS: a committed scheme, colour source, R/G/B edit (MENU) or reset is saved and repaints the
// Scope (view only); Element only selects what the rows below edit; F4 leaves a field unchanged.
void ApplicationController::scopeColorsKeys(uint32_t keys, uint32_t now) {
    if (!keys) return;
    using Outcome = ui::PropertyNavigator::Outcome;
    const auto outcome = navigator_.keys(keys, colorsEditor_);
    if (outcome == Outcome::Back) { backPanel(); return; } // Display on its row, or Settings.
    if (outcome == Outcome::Activate) { // A reset may drop the R/G/B rows: the action keeps its selection at its new index.
        const auto action = colorsEditor_.at(navigator_.row());
        if (action == ui::ScopeAppearanceProperties::SaveTheme) {
            saveThemeColors(now);
            view_.properties(colorsEditor_, navigator_);
            return;
        }
        colorsEditor_.reset(action);
        navigator_.reset(colorsEditor_.index(action));
    }
    if (outcome == Outcome::Changed || outcome == Outcome::Activate) applyScopeColors(colorsEditor_.appearance(), now);
    view_.properties(colorsEditor_, navigator_);
}
// The Scope colours (COLORS' keys, ANAL:COL): a different appearance saved and repainted (view only).
void ApplicationController::applyScopeColors(const ScopeAppearance &appearance, uint32_t now) {
    if (appearance == prefs_.scope.appearance) return;
    prefs_.scope.appearance = appearance;
    changed(now); applyLooks();
}
#endif
} // namespace openosc
