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
    if (scopeMenuKeys(keys, now)) return; // F1 Measure, F2 Probe.
    // F2 Probe's list (a host's write may have closed it already: then the Probe row stays).
    const bool probe = probeShortcut_ && navigator_.mode() == ui::PropertyNavigator::Mode::Choice;
    probeShortcut_ = probe;
    auto menu = channelMenu(ui::ChannelMenu::Page(scopePage_));
    const auto key = fieldKeys(keys, menu, now);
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
// A committed Channel/Acquisition field (applyScopeEditor). Refused, the editor shows the request in
// force again and the scale/position selection stays.
void ApplicationController::commitScopeEditor(ui::ScopeEditor &editor, uint32_t now) {
    const auto previousCoupling = data_.scopeRequest().frontend.coupling[editor.channel()];
    if (!applyScopeEditor(editor, now)) {
        editor.begin(data_.scopeRequest(), view_.waveform().options(), editor.channel());
        showScopeMenu();
        return;
    }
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
