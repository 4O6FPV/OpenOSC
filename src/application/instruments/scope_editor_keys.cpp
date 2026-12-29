#include "openosc/application/controller.hpp"
#include "openosc/application/menu_rows.hpp"
#include "openosc/i18n/text.hpp"

namespace openosc {
// CHANNEL (its first page, Trace, Digital adjustments) and ACQUISITION, as the keys show them
// (ui::ChannelMenu, ui::AcquisitionMenu): a committed field to the instrument, a page row opens its page.
void ApplicationController::scopeEditorKeys(uint32_t keys, uint32_t now) {
    if (!keys) return;
    if (panel_ == Panel::Acquisition) {
        ui::AcquisitionMenu menu(acquisitionEditor_);
        if (fieldKeys(keys, menu, now) != FieldKey::Committed) return;
        if (menu.map(navigator_.row()) != ui::AcquisitionEditor::Interleave) { commitScopeEditor(acquisitionEditor_, now); return; }
        selectInterleave(scope::InterleaveMode(acquisitionEditor_.interleave()), now); // Refused: says why.
        showScopeMenu(); // What is in force.
        return;
    }
#if !defined(OPENOSC_LITE)
    if (cutoffKeypadOpen_) { cutoffKeys(keys, now); return; } // Channel > Filter > Cutoff.
#endif
    if (scopeMenuKeys(keys, now)) return; // F1 Measure, F2 Probe.
    // F2 Probe's list (a host's write may have closed it already: then the Probe row stays).
    const bool probe = probeShortcut_ && navigator_.mode() == ui::PropertyNavigator::Mode::Choice;
    probeShortcut_ = probe;
    auto menu = channelMenu(ui::ChannelMenu::Page(scopePage_));
    // Only a tap while browsing cycles values. F2 and the Probe hold open the full list via fieldKeys.
    if (keys == Keypad::Menu && prefs_.scope.keys.channelMenuCycle && navigator_.mode() == ui::PropertyNavigator::Mode::Browse &&
        channelEditor_.cycle(menu.map(navigator_.row()))) {
        commitScopeEditor(channelEditor_, now);
        return;
    }
    const auto key = fieldKeys(keys, menu, now);
#if !defined(OPENOSC_LITE)
    if (key == FieldKey::Action && menu.map(navigator_.row()) == ui::ChannelEditor::Cutoff) { openCutoffKeypad(); return; }
#endif
    if (key == FieldKey::Open) { // Trace or Digital adjustments: its page from its first row.
        scopePage_ = uint8_t(ui::ChannelMenu::opens(menu.map(navigator_.row())));
        navigator_.reset();
        showScopeMenu();
    } else if (key == FieldKey::Committed) commitScopeEditor(channelEditor_, now);
    // Its ratio taken or kept (F4): the page and row F2 was pressed on.
    if (probe && panel_ == Panel::Channel && navigator_.mode() == ui::PropertyNavigator::Mode::Browse) {
        probeShortcut_ = false;
        scopePage_ = probeReturn_.page;
        navigator_.reset(probeReturn_.row);
        showScopeMenu();
    }
}
// A Channel/Acquisition editor's fields to the instrument (the panel's keys, CHAN<n>:CONT, ACQ:CONT):
// the edited request (a channel that is not the last one on, X-Y's two channels, a Single that resumes:
// applyEdited) and the view's visibility, inversion, brightness, density and digital gain and offset.
// Nothing restarts when only the edited channel (a selection) changed. False: refused (said), nothing changed.
bool ApplicationController::applyScopeEditor(const ui::ScopeEditor &editor, uint32_t now, const MenuRequest *remote) {
    const auto &before = view_.waveform().options();
    bool changedPlot = false;
    for (unsigned c = 0; c < 2; ++c) {
        const auto &a = before.channels[c], &b = editor.plot().channels[c];
        changedPlot |= a.invert != b.invert || a.brightness != b.brightness || a.grade != b.grade ||
                       a.gradeColor != b.gradeColor || a.densityDuration != b.densityDuration || a.visible != b.visible ||
                       a.gainPercent != b.gainPercent || a.positionPermille != b.positionPermille;
    }
    const bool changedRequest = !editor.request().same(data_.scopeRequest());
    if (remote && changedRequest && (!data_.scopeHeld() || data_.scopeSingleDone())) remote->releaseCapture();
    if (changedRequest && !applyEdited(editor.request(), now)) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishDataTransferFirst), now);
        return false;
    }
    if (changedPlot) { view_.waveform().configure(editor.plot()); queuePlotSave(now); }
    dataRefresh_ = true;
    return true;
}
#if !defined(OPENOSC_LITE)
// Channel > Filter > Cutoff: the keypad on the selected channel's cutoff in force.
void ApplicationController::openCutoffKeypad() {
    cutoffKeypad_.begin(channelEditor_.filter().cutoffHz());
    cutoffKeypadOpen_ = true;
    showCutoffKeypad();
}
void ApplicationController::showCutoffKeypad() {
    char title[64];
    i18n::format<TextId::ChannelFilterCutoffTitle>(title, sizeof title, i18n::Integer(long(view_.channelView().number(channelEditor_.channel()))));
    view_.cutoffKeypad(title, cutoffKeypad_);
}
// Enter takes the cutoff (out of range: said, the keypad stays); F4 leaves it as it was. Back on the Cutoff row.
void ApplicationController::cutoffKeys(uint32_t keys, uint32_t now) {
    using Outcome = ui::CutoffKeypad::Outcome;
    switch (cutoffKeypad_.keys(keys)) {
    case Outcome::Changed: showCutoffKeypad(); return;
    case Outcome::Invalid: view_.notify(Tooltip::Unavailable, tr(TextId::ChannelFilterRange), now); return;
    case Outcome::Back: cutoffKeypadOpen_ = false; showScopeMenu(); return;
    case Outcome::Done: {
        cutoffKeypadOpen_ = false;
        channelMenu(ui::ChannelMenu::Page(scopePage_)); // The editor's filters as in force.
        if (!channelEditor_.cutoff(cutoffKeypad_.hz())) { view_.notify(Tooltip::Unavailable, tr(TextId::ChannelFilterRange), now); showScopeMenu(); return; }
        commitScopeEditor(channelEditor_, now);
        return;
    }
    case Outcome::None: return;
    }
}
// A held record can still show an input already switched off for the next RUN.
void ApplicationController::toggleScopeCoupling(uint32_t now) {
    const auto &request = data_.scopeRequest();
    if (!request.frontend.enabled[selectedChannel_]) {
        char label[40];
        i18n::format<TextId::ChannelOff>(label, sizeof label, i18n::Integer(long(view_.channelView().number(selectedChannel_))));
        view_.notify(Tooltip::Unavailable, label, now);
        return;
    }
    channelEditor_.begin(request, view_.waveform().options(), selectedChannel_);
    channelEditor_.adjust(ui::ChannelEditor::Coupling, 1);
    if (applyScopeEditor(channelEditor_, now)) scopeCouplingAdjustment(selectedChannel_, now);
}
#endif
// A committed Channel/Acquisition field (applyScopeEditor). Refused, the editor shows the request in
// force again and the scale/position selection stays.
void ApplicationController::commitScopeEditor(ui::ScopeEditor &editor, uint32_t now) {
    const auto previousCoupling = data_.scopeRequest().frontend.coupling[editor.channel()];
    if (!applyScopeEditor(editor, now)) {
        editor.begin(data_.scopeRequest(), view_.waveform().options(), editor.channel());
        showScopeMenu();
        return;
    }
#if !defined(OPENOSC_LITE)
    // Channel > Filter: the panel's keys alone edit it, on the filters in force (channelMenu()). The editor's
    // copy is stale anywhere else: a coupling shortcut and CHAN<n>:CONT leave the filters as they are.
    if (&editor == &channelEditor_ && channelEditor_.filters() != view_.waveform().filters()) {
        view_.waveform().filters(channelEditor_.filters());
        queuePlotSave(now);
    }
#endif
    // The channel the panel edits is the scale/position channel too, as DISPLAY's Channel row: a
    // selection of the UI, no capture change. A channel switched off hands it to the one left on;
    // the FFT and cursor channels follow what is shown (data_display.cpp), the trigger source the editor.
    selectedChannel_ = data_.scopeRequest().frontend.enabled[editor.channel()] ? editor.channel() : editor.channel() ^ 1;
    editor.begin(data_.scopeRequest(), view_.waveform().options(), editor.channel()); // What was taken.
    showScopeMenu();
    const bool coupling = panel_ == Panel::Channel && channelMenu(ui::ChannelMenu::Page(scopePage_)).map(navigator_.row()) == ui::ChannelEditor::Coupling;
    if (prefs_.scopeAdjustmentPopups && coupling && editor.request().frontend.coupling[editor.channel()] != previousCoupling)
        scopeCouplingAdjustment(editor.channel(), now);
}
} // namespace openosc
