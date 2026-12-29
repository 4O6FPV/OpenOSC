#include "openosc/application/controller.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/generator/capabilities.hpp"
#include <cstdio>
#include "openosc/platform/input.hpp"
#include "openosc/ui/scope/trace_move.hpp"
#include "openosc/generator/frequency.hpp"
#include "openosc/ui/editors/scope_actions.hpp"

namespace openosc {
void ApplicationController::openPanel(Panel panel, const ui::PropertyList &list, unsigned row) {
    panel_ = panel;
    cutoffKeypadOpen_ = false;
    navigator_.reset(row);
    view_.properties(list, navigator_);
}
void ApplicationController::backPanel() {
#if defined(OPENOSC_LITE)
    if (generatorPageBack()) return; // A tool's nested page: back to its parent's row.
#else
    if (decoderPageBack() || generatorPageBack()) return; // A tool's nested page: back to its parent's row.
#endif
    if (scopeMenuBack()) return;
    closePanel();
}
// Back on the waveform from the cursor settings (GitHub #125): the Cursor card selected on the first line
// drawn (Time A, or Level A with Voltage only), so the arrows move it at once; the lines and channel are
// those the settings left. No line to move (both off, X-Y): the focus stays where it was, or leaves a
// Cursor card that has nothing to move (syncCursorFocus).
void ApplicationController::focusCursors() {
    const auto &options = view_.waveform().options();
    if (!plot::CursorControl::available(options)) { syncCursorFocus(); return; }
    cursors_.enter(options.cursors);
    setScopeFocus(plot::Focus::Cursor);
}
void ApplicationController::closePanel() {
    beginScopeMenu();
    panel_ = Panel::None;
    dataRefresh_ = true;
    view_.measurement(state_);
}
// One field at a time (PropertyNavigator): a Choice taken, a Toggle switched or a Number finished
// with MENU is Committed for the caller to apply, the panel staying open; a refused choice says why.
ApplicationController::FieldKey ApplicationController::fieldKeys(uint32_t keys, ui::PropertyList &list, uint32_t now) {
    if (!keys) return FieldKey::None;
    using Outcome = ui::PropertyNavigator::Outcome;
    const auto outcome = navigator_.keys(keys, list);
    if (outcome == Outcome::Refused && list.notice()) view_.notify(Tooltip::Unavailable, list.notice(), now);
    if (outcome == Outcome::Back) { backPanel(); return FieldKey::Closed; }
    if (outcome == Outcome::Changed) return FieldKey::Committed;
    if (outcome == Outcome::Activate) return FieldKey::Action;
    if (outcome == Outcome::Open) return FieldKey::Open;
    view_.properties(list, navigator_);
    return FieldKey::None;
}
// The trigger panel's committed field. Refused (a host holds the record), it shows the trigger in force.
// Its level (a step, 50 %) is set on purpose: the anchor of the following, also as the same code.
void ApplicationController::commitTrigger(uint32_t now, bool level) {
    auto request = data_.scopeRequest();
    const auto previousMode = request.trigger.mode;
    const auto previousEdge = request.trigger.edge;
    request.trigger = triggerEditor_.settings();
    // After a finished Single the Mode row starts the mode taken, also one F3 has already staged (#757).
    const bool starts = triggerEditor_.field(navigator_.row()) == ui::TriggerEditor::Mode && data_.scopeSingleDone() &&
                        request.trigger.mode != scope::TriggerMode::Single;
    if (!starts && request.same(data_.scopeRequest())) { if (level) triggerFollow_.forget(); } // Nothing to apply: set as it is.
    else if (!applyEdited(request, now, level ? LevelIntent::Set : LevelIntent::Follow)) view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishDataTransferFirst), now);
    const auto &active = data_.scopeRequest().trigger;
    triggerEditor_.begin(active);
    markTriggerEditor();
    view_.properties(triggerEditor_, navigator_);
    if (!prefs_.scopeAdjustmentPopups) return;
    const unsigned row = navigator_.row();
    const auto field = triggerEditor_.field(row);
    if ((field == ui::TriggerEditor::Mode && active.mode != previousMode) ||
        (field == ui::TriggerEditor::Slope && active.edge != previousEdge)) scopeTriggerChoiceAdjustment(row, now);
}
// Its own frame, never panelKeys' (the dispatcher under every panel key).
[[gnu::noinline]] void ApplicationController::triggerKeys(uint32_t keys, uint32_t now, bool fine) {
    auto request = data_.scopeRequest();
    request.trigger = triggerEditor_.settings();
    const auto bounds = triggerBounds(request);
    const bool editing = triggerEditor_.levelRow(navigator_.row()) && navigator_.mode() == ui::PropertyNavigator::Mode::Number;
    const int vertical = (keys & Keypad::Up ? 1 : 0) - (keys & Keypad::Down ? 1 : 0);
    triggerEditor_.levelEdit(bounds, editing && vertical ? std::abs(triggerStep(vertical, fine)) : 1);
    if (scopeMenuKeys(keys, now)) return; // F1 Measure, F2 Level 50%.
    const bool choosing = navigator_.mode() == ui::PropertyNavigator::Mode::Choice;
    const auto key = fieldKeys(keys, triggerEditor_, now);
    if (key == FieldKey::Open) { // Timing or Video: its page from its first row.
        triggerEditor_.page(ui::TriggerEditor::opens(triggerEditor_.field(navigator_.row())));
        navigator_.reset();
        view_.properties(triggerEditor_, navigator_);
        return;
    }
    if (key == FieldKey::Action) {
        const auto field = triggerEditor_.field(navigator_.row());
        if (field == ui::TriggerEditor::Center) centerTrigger(now);
        else if (field == ui::TriggerEditor::Rearm) analyzeAction(ui::ScopeActions::ArmSingle, now); // As Analyze's, the menu stays.
        else triggerMidpoint(now);
        triggerEditor_.begin(data_.scopeRequest().trigger);
        view_.properties(triggerEditor_, navigator_);
    } else if (key == FieldKey::Committed) {
        commitTrigger(now, triggerEditor_.keysLevel(navigator_.row()));
        return;
    } else if (key == FieldKey::None && choosing && keys == Keypad::Menu &&
               triggerEditor_.field(navigator_.row()) == ui::TriggerEditor::Mode) {
        commitTrigger(now, false); // The mode in force taken again: no change for the navigator.
        return;
    }
    // The draft, a new source or a committed level at either end: the Level row's mark follows.
    if (panel_ == Panel::Trigger && markTriggerEditor()) view_.properties(triggerEditor_, navigator_);
}
// Each short F3 (plan S01): the trigger focus and the next mode, Auto, Normal, Single, Auto; the source
// is in the Trigger menu. In RUN, Single arms one record (as Analyze's Arm Single). Held (HOLD or a
// finished Single), the change is staged for the next capture and the held record stays: only an
// explicit RUN (or Rearm Single) starts it. The level is not touched (LevelIntent::Follow, #26).
void ApplicationController::triggerModeStep(uint32_t now) {
    auto request = data_.scopeRequest();
    const auto previous = request.trigger.mode;
    request.trigger.mode = scope::TriggerMode((unsigned(previous) + 1) % 3);
    plot::XyMode::constrain(view_.waveform().options(), request);
    const ScopeApply mode = data_.scopeHeld() ? ScopeApply::StageIfHeld
                          : request.trigger.mode == scope::TriggerMode::Single ? ScopeApply::Resume : ScopeApply::Configure;
    if (!applyFollowing(request, now, mode)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishDataTransferFirst), now); return; }
    dataRefresh_ = true;
    const auto active = data_.scopeRequest().trigger.mode;
    if (active != previous && scopeAdjustmentsEnabled())
        scopeChoiceAdjustment(tr(TextId::CardTrigger), tr(ui::TriggerEditor::modeName(active)), now);
}
void ApplicationController::frequencyKeys(uint32_t keys, uint32_t now) {
    frequencyPanelKeys(keys, now);
    refreshSoftKeys(); // Unit on F2, Cancel on F4; closed: the screen's own cards.
}
void ApplicationController::frequencyPanelKeys(uint32_t keys, uint32_t now) {
    if (!keys) return;
    if (keys & Keypad::F4) { closePanel(); return; }
    if (switchGeneratorPanel(keys, now)) return; // F1 WAVEFORM, F3 PARAMETERS; F2 stays the unit key.
    if (keys & Keypad::Left) frequencyEditor_.move(-1);
    if (keys & Keypad::Right) frequencyEditor_.move(1);
    if (keys & Keypad::Up) frequencyEditor_.adjust(1);
    if (keys & Keypad::Down) frequencyEditor_.adjust(-1);
    if (keys & Keypad::F2) frequencyEditor_.nextUnit();
    if (keys & Keypad::Menu) {
        auto settings = data_.generator().settings();
        generator::Tuning::set(settings, frequencyEditor_.value());
        if (!applyGenerator(settings, now)) {
#if defined(OPENOSC_LITE)
            view_.notify(Tooltip::Unavailable, tr(TextId::MsgUnsupportedOutputFrequency), now);
#else
            view_.notify(Tooltip::Unavailable, settings.arbitrary() ? tr(TextId::MsgUnsupportedSampleRate) : tr(TextId::MsgUnsupportedOutputFrequency), now);
#endif
            return;
        }
        closePanel();
        return;
    }
    view_.frequencyEditor(frequencyEditor_);
}
} // namespace openosc
