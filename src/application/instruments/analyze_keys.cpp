#include "openosc/application/controller.hpp"
#include "openosc/application/menu_rows.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/ui/editors/scope_actions.hpp"
#include "openosc/ui/editors/measurement_editor.hpp"
#include "openosc/ui/scope/display_properties.hpp"

namespace openosc {
namespace {
using Actions = ui::ScopeActions;
using AnalyzePage = ui::AnalyzeMenu::Page;
using ChannelPage = ui::ChannelMenu::Page;
using Group = plot::Controls::Group;
// Display on a trail: its list (0), or a group's page (1 + the group), opened alone (+ Alone).
constexpr uint8_t DisplayAlone = 0x80;
}
// The Scope menus (GitHub #201 menu map). Channel, Trigger and Analyze open from the waveform with
// nothing under them; a panel one of them opens (Measure, Cursors, Display, a counter) remembers it
// for Back (scopeTrail_), and a page within a panel returns to the row it was opened from.
void ApplicationController::beginScopeMenu() {
    scopeDepth_ = 0;
    scopePage_ = 0;
    scopeFromSettings_ = false;
    probeShortcut_ = false;
}
ui::ChannelMenu ApplicationController::channelMenu(ui::ChannelMenu::Page page) {
    return ui::ChannelMenu(channelEditor_, page, &navigator_, data_.scopeHeld());
}
void ApplicationController::pushScopeReturn() {
    if (scopeDepth_ == ScopeTrailDepth) { // The oldest goes: Back then ends on the waveform one level early.
        for (unsigned i = 1; i < ScopeTrailDepth; ++i) scopeTrail_[i - 1] = scopeTrail_[i];
        --scopeDepth_;
    }
    uint8_t page = scopePage_;
    if (panel_ == Panel::Trigger) page = uint8_t(triggerEditor_.page());
    else if (panel_ == Panel::Display)
        page = plotControls_.listing ? 0 : uint8_t((1 + unsigned(plotControls_.group)) | (sectionDirect_ ? DisplayAlone : 0));
    scopeTrail_[scopeDepth_++] = {uint8_t(panel_), page, uint8_t(navigator_.row())};
    scopePage_ = 0; // The panel opened next starts on its own first page.
}
bool ApplicationController::popScopeReturn() {
    if (!scopeDepth_) return false;
    const auto back = scopeTrail_[--scopeDepth_];
    const auto panel = Panel(back.panel);
    scopePage_ = back.page;
    switch (panel) {
    case Panel::Channel: channelEditor_.begin(data_.scopeRequest(), view_.waveform().options(), channelEditor_.channel()); break;
    case Panel::Trigger:
        beginTriggerEditor();
        triggerEditor_.page(ui::TriggerEditor::Page(back.page));
        scopePage_ = 0;
        break;
    case Panel::Measurements: measurementEditor_.begin(prefs_.scope.measurements, view_.channelView()); break; // Its channel stays.
    case Panel::Acquisition:
        acquisitionEditor_.begin(data_.scopeRequest(), view_.waveform().options(), selectedChannel_);
        acquisitionEditor_.snapshot(view_.waveform().model().metadata());
        break;
    case Panel::Display:
        preparePlotControls();
        plotControls_.listing = !back.page;
        if (back.page) plotControls_.group = Group((back.page & ~DisplayAlone) - 1);
        sectionDirect_ = back.page & DisplayAlone;
        scopePage_ = 0;
        break;
    case Panel::Analyze: break; // Keep the saved page when returning from the waveform browser.
    default: scopePage_ = 0; break;
    }
    panel_ = panel;
    navigator_.reset(back.row);
    showScopeMenu();
    return true;
}
bool ApplicationController::showScopeMenu() {
    switch (panel_) {
    case Panel::Analyze: {
        Actions actions(view_.waveform().options());
        view_.properties(ui::AnalyzeMenu(actions, AnalyzePage(scopePage_)), navigator_);
        return true;
    }
    case Panel::Channel: view_.properties(channelMenu(ChannelPage(scopePage_)), navigator_); return true;
    case Panel::Trigger: view_.properties(triggerEditor_, navigator_); return true;
    case Panel::Measurements: view_.properties(ui::MeasurementsMenu(measurementEditor_), navigator_); return true;
    case Panel::Acquisition: // Interleave CH1 as in force (Settings, SYST:INTerleave or a refusal may have changed it).
        acquisitionEditor_.interleave(prefs_.scope.interleave);
        view_.properties(ui::AcquisitionMenu(acquisitionEditor_), navigator_);
        return true;
    case Panel::Display: view_.properties(ui::DisplayProperties(plotControls_), navigator_); return true;
    default: return false;
    }
}
// Back in the Scope menus: a page to the row of its parent that opened it, a panel to the one it was
// opened from, the first level to Settings when Settings opened it, else the waveform.
bool ApplicationController::scopeMenuBack() {
    switch (panel_) {
    case Panel::Display:
        if (!plotControls_.listing && !sectionDirect_) { // A page: back to the list, on its row.
            plotControls_.listing = true;
            navigator_.reset(ui::DisplayProperties::entry(plotControls_.group));
            showScopeMenu();
            return true;
        }
        break;
    case Panel::Channel:
        if (scopePage_) {
            const unsigned entry = ChannelPage(scopePage_) == ChannelPage::Trace ? ui::ChannelMenu::TracePage : ui::ChannelMenu::DigitalPage;
            scopePage_ = 0;
            navigator_.reset(ui::ChannelMenu(channelEditor_, ChannelPage::Root).index(entry));
            showScopeMenu();
            return true;
        }
        break;
    case Panel::Trigger:
        if (triggerEditor_.page() != ui::TriggerEditor::Page::Root) {
            const auto field = triggerEditor_.page() == ui::TriggerEditor::Page::Timing ? ui::TriggerEditor::Timing : ui::TriggerEditor::Video;
            triggerEditor_.page(ui::TriggerEditor::Page::Root);
            navigator_.reset(triggerEditor_.row(field));
            showScopeMenu();
            return true;
        }
        break;
    case Panel::Analyze:
        if (scopePage_) {
            const unsigned row = ui::AnalyzeMenu::parent(AnalyzePage(scopePage_));
            scopePage_ = 0;
            navigator_.reset(row);
            showScopeMenu();
            return true;
        }
        break;
    case Panel::Measurements: case Panel::Acquisition: case Panel::Decoder: case Panel::ScopeLayout: case Panel::ScopeColors: break;
    default: return false;
    }
    if (popScopeReturn()) return true;
    if (scopeFromSettings_) { scopeFromSettings_ = false; returnToSettings(); return true; }
    // The F4 hold's cursor settings (the section alone, nothing under it): the Cursor card on return.
    const bool cursorShortcut = panel_ == Panel::Display && sectionDirect_ && plotControls_.group == Group::Cursors;
    closePanel();
    if (cursorShortcut) focusCursors();
    return true;
}
bool ApplicationController::atScopeMenuRoot() const {
    if (state_.settingsOpen || navigator_.mode() != ui::PropertyNavigator::Mode::Browse) return false;
    if (panel_ == Panel::Trigger) return triggerEditor_.page() == ui::TriggerEditor::Page::Root;
    return (panel_ == Panel::Analyze || panel_ == Panel::Channel) && !scopePage_;
}
void ApplicationController::reopenScopeRoot(unsigned panel, unsigned row) {
    const auto shown = Panel(panel);
    if (shown != Panel::Analyze && shown != Panel::Channel && shown != Panel::Trigger) { closePanel(); return; }
    beginScopeMenu();
    if (shown == Panel::Channel) {
        channelEditor_.begin(data_.scopeRequest(), view_.waveform().options(), selectedChannel_);
        channelEditor_.channelView(view_.channelView()); // Swap CH1/CH2 may have changed in Settings.
    }
    if (shown == Panel::Trigger) beginTriggerEditor();
    panel_ = shown;
    navigator_.reset(row);
    showScopeMenu();
}
void ApplicationController::openScopeWaveforms(ScopeWaveforms page) {
    beginScopeMenu();
    state_.settingsOpen = false;
    openScopeLooks(page == ScopeWaveforms::Colors);
    scopeFromSettings_ = true;
}
void ApplicationController::openScopeLooks(bool colors) {
    if (colors) {
        colorsEditor_ = ui::ScopeAppearanceProperties(activeTheme(), prefs_.scope.appearance, colorsEditor_.element());
        openPanel(Panel::ScopeColors, colorsEditor_);
    } else {
        scopeLayout_ = ui::ArrangementProperties<ScopeBlock>(TextId::ScopeLayoutTitle, prefs_.scope.arrangement);
        openPanel(Panel::ScopeLayout, scopeLayout_);
    }
}
void ApplicationController::preparePlotControls() {
    for (unsigned c = 0; c < 2; ++c) plotControls_.enabled[c] = channelShown(c);
    plotControls_.view = view_.channelView(); // Swap CH1/CH2: the rows name inputs as the plot does.
    plotControls_.options = view_.waveform().options();
    plotControls_.channel = selectedChannel_;
}
void ApplicationController::openDisplaySection(Group group, unsigned row) {
    preparePlotControls();
    if (group == Group::Cursors) plotControls_.options.cursors.channel = selectedChannel_;
    plotControls_.group = group; plotControls_.listing = false;
    sectionDirect_ = true;
    openPanel(Panel::Display, ui::DisplayProperties(plotControls_), row < plot::Controls::Count ? plotControls_.index(row) : 0);
}
void ApplicationController::beginTriggerEditor() {
    const auto &request = data_.scopeRequest();
    triggerEditor_.begin(request.trigger);
    triggerEditor_.channelView(view_.channelView());
    triggerEditor_.sources(request.frontend.enabled[0], request.frontend.enabled[1]);
    triggerEditor_.calibration(data_.scopeMetadata());
    triggerEditor_.page(ui::TriggerEditor::Page::Root);
    markTriggerEditor();
}
void ApplicationController::openMeasurements() {
    measurementEditor_.begin(prefs_.scope.measurements, view_.channelView());
    measurementEditor_.slot(view_.channelView().slot(selectedChannel_)); // The selected channel's readings first.
    openPanel(Panel::Measurements, ui::MeasurementsMenu(measurementEditor_));
}
void ApplicationController::openAcquisition(unsigned row) {
    acquisitionEditor_.begin(data_.scopeRequest(), view_.waveform().options(), selectedChannel_);
    acquisitionEditor_.snapshot(view_.waveform().model().metadata());
    acquisitionEditor_.interleave(prefs_.scope.interleave);
    const ui::AcquisitionMenu menu(acquisitionEditor_);
    openPanel(Panel::Acquisition, menu, menu.index(row));
}
// The lists' free keys (GitHub #201 menu map), browsing only: F1 Measure in Channel, Trigger and
// Analyze; F2 the Channel's Probe choices, Trigger's Level 50%, Analyze's and Display's cursor
// settings. F3 is Settings' (atScopeMenuRoot), F4 Back.
bool ApplicationController::scopeMenuKeys(uint32_t keys, uint32_t now) {
    if (!(keys & (Keypad::F1 | Keypad::F2)) || navigator_.mode() != ui::PropertyNavigator::Mode::Browse || state_.settingsOpen) return false;
    const bool display = panel_ == Panel::Display && plotControls_.listing;
    const bool menu = panel_ == Panel::Channel || panel_ == Panel::Trigger || panel_ == Panel::Analyze;
    if (!menu && !display) return false;
    if (keys & Keypad::F1) {
        if (!menu) return false;
        pushScopeReturn();
        openMeasurements();
        return true;
    }
    switch (panel_) {
    case Panel::Channel: { // The Probe row's choices (F4 keeps the ratio); their end returns to this row.
        probeReturn_ = {uint8_t(panel_), scopePage_, uint8_t(navigator_.row())};
        scopePage_ = 0;
        auto list = channelMenu(ChannelPage::Root);
        navigator_.reset(list.index(ui::ChannelEditor::Probe));
        fieldKeys(Keypad::Menu, list, now);
        probeShortcut_ = navigator_.mode() == ui::PropertyNavigator::Mode::Choice;
        if (!probeShortcut_) { scopePage_ = probeReturn_.page; navigator_.reset(probeReturn_.row); showScopeMenu(); }
        return true;
    }
    case Panel::Trigger: // As the Trigger 50% row: the level at the newest record's midpoint.
        triggerMidpoint(now);
        triggerEditor_.begin(data_.scopeRequest().trigger);
        markTriggerEditor();
        showScopeMenu();
        return true;
    default:
        pushScopeReturn();
        openDisplaySection(Group::Cursors);
        return true;
    }
}
void ApplicationController::scopeSoftKeys(ui::SoftKeys &keys) const {
    if (navigator_.mode() != ui::PropertyNavigator::Mode::Browse) return;
    const bool menu = panel_ == Panel::Channel || panel_ == Panel::Trigger || panel_ == Panel::Analyze;
    if (menu) keys.keys[0] = {TextId::ScopeKeyMeasure, "", true};
    if (panel_ == Panel::Channel) keys.keys[1] = {TextId::Probe, "", true};
    else if (panel_ == Panel::Trigger) keys.keys[1] = {TextId::ScopeKeyLevel50, "", true};
    else if (panel_ == Panel::Analyze || (panel_ == Panel::Display && plotControls_.listing)) keys.keys[1] = {TextId::AnalyzeCursors, "", true};
}
// A host's write to the open Scope menu (CHAN<n>:CONT, ACQ:CONT, MEAS:CONT): its edit in progress
// ends first, on the row the menu shows.
void ApplicationController::cancelScopeEdit(unsigned panel) {
    if (unsigned(panel_) != panel || navigator_.mode() == ui::PropertyNavigator::Mode::Browse) return;
    switch (panel_) {
    case Panel::Channel: { ui::ChannelMenu list(channelEditor_, ChannelPage(scopePage_)); navigator_.cancel(list); break; }
    case Panel::Acquisition: { ui::AcquisitionMenu list(acquisitionEditor_); navigator_.cancel(list); break; }
    case Panel::Measurements: { ui::MeasurementsMenu list(measurementEditor_); navigator_.cancel(list); break; }
    default: break;
    }
}
void ApplicationController::openAnalyze(unsigned action) {
    AnalyzePage page;
    unsigned row;
    ui::AnalyzeMenu::locate(action, page, row);
    scopePage_ = uint8_t(page);
    Actions actions(view_.waveform().options());
    openPanel(Panel::Analyze, ui::AnalyzeMenu(actions, page), row);
}
void ApplicationController::analyzeKeys(uint32_t keys, uint32_t now) {
    if (!keys) return;
    using Outcome = ui::PropertyNavigator::Outcome;
    if (scopeMenuKeys(keys, now)) return; // F1 Measure, F2 Cursors.
    const auto &shown = view_.waveform().options();
    Actions actions(shown);
    ui::AnalyzeMenu menu(actions, AnalyzePage(scopePage_));
    const auto outcome = navigator_.keys(keys, menu);
    if (outcome == Outcome::Back) { backPanel(); return; }
    if (outcome == Outcome::Changed) { // The cursor lines, taken at once.
        auto cursors = shown.cursors;
        cursors.time = actions.cursors().time; cursors.voltage = actions.cursors().voltage;
        view_.waveform().cursorLines(cursors); queuePlotSave(now);
        syncCursorFocus();
        if (cursors.time || cursors.voltage) {
            if (shown.mode == plot::Mode::XY || shown.mode == plot::Mode::Waterfall) view_.notify(Tooltip::Unavailable, tr(TextId::MsgCursorsNeedAYTOrFft), now);
            else enterCursors(now); // The menu stays; the arrows move the cursors once it closes.
        }
        showScopeMenu();
        return;
    }
    if (outcome != Outcome::Activate && outcome != Outcome::Open) { view_.properties(menu, navigator_); return; }
    const unsigned action = menu.map(navigator_.row());
    if (const auto page = ui::AnalyzeMenu::opens(action); page != AnalyzePage::Count) { // A page from its first row.
        scopePage_ = uint8_t(page);
        navigator_.reset();
        showScopeMenu();
        return;
    }
    switch (action) {
    case Actions::Spectrum:
        preparePlotControls();
        plotControls_.channel=plotControls_.enabled[selectedChannel_] ? selectedChannel_ : selectedChannel_^1;
        plotControls_.open(plot::Controls::FftSource);
        // FFT and Y-T+FFT already show the spectrum: its fields are edited in that view, which and its
        // FFT source stay as they are, and nothing is applied (GitHub #17); in FFT the panel's channel
        // is its source, in Y-T+FFT the selected one. Y-T and X-Y become FFT at once, on the selected
        // channel; its fields follow.
        if (plotControls_.options.spectrumOnly()) plotControls_.channel=plotControls_.options.spectrum.channel;
        else if (plotControls_.options.mode!=plot::Mode::SpectrumOverlay) {
            plotControls_.options.mode=plot::Mode::Spectrum;
            plotControls_.options.spectrum.channel=plotControls_.channel;
            plotControls_.options.cursors.channel=plotControls_.channel;
            if (!applyDisplay(plot::Controls::Count, now)) return;
        }
        sectionDirect_ = true; // Back returns to Analyze.
        pushScopeReturn();
        openPanel(Panel::Display, ui::DisplayProperties(plotControls_), plotControls_.index(plot::Controls::FftSource)); return;
    case Actions::Measurements: pushScopeReturn(); openMeasurements(); return;
    case Actions::Display:
        preparePlotControls();
        plotControls_.options.cursors.channel = selectedChannel_;
        plotControls_.listing = true; sectionDirect_ = false;
        pushScopeReturn();
        openPanel(Panel::Display, ui::DisplayProperties(plotControls_)); return;
    case Actions::Acquisition: pushScopeReturn(); openAcquisition(ui::AcquisitionEditor::Timebase); return;
    case Actions::Decoder: pushScopeReturn(); openDecoder(0); return; // Protocol: Off until chosen.
    case Actions::Bode: openBode(now); return; // Its own panel (its Back: openAnalyze), or a notice why not.
    case Actions::Waveforms: // Files & USB's list of saved waveforms; its Back returns here (leaveCaptures).
        pushScopeReturn();
        openCaptures(now);
        if (panel_ != Panel::Captures) popScopeReturn(); // Refused (said): the page stays, on its row.
        return;
    default:
        if (analyzeAction(action, now)) closePanel();
        return;
    }
}
// ANALYZE's action rows, from its keys and ANAL:ACT: false when refused (said) or not an action.
bool ApplicationController::analyzeAction(unsigned row, uint32_t now, const MenuRequest *remote) {
    switch (row) {
    case Actions::CenterChannels: return centerChannels(now, remote);
    case Actions::ResetPan: resetPan(now); return true;
    case Actions::TriggerMidpoint: return triggerMidpoint(now, false, remote);
    case Actions::CenterTrigger: return centerTrigger(now, remote);
    case Actions::ResetZoom: return resetView(now); // As the F2 hold: Home view or Reset zoom & pan.
    case Actions::ArmSingle: {
        auto request = data_.scopeRequest(); request.trigger.mode = scope::TriggerMode::Single;
        if (remote) remote->releaseCapture(); // Arming starts another capture in either trigger mode.
        if (!applyScope(request, now, ScopeApply::Resume)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgCannotArmSingleCapture), now); return false; }
        return true;
    }
    case Actions::SaveCsvGz:
    case Actions::SaveRawGz: {
        // Streaming gzip: no uncompressed size is reserved first (ScopeRecorder::beginGzip).
        using Format = ScopeRecorder::Format;
        if (!data_.recordScope(row == Actions::SaveCsvGz ? Format::CsvGz : Format::RawGz)) {
            view_.notify(Tooltip::Critical, tr(TextId::MsgCannotStartWaveformSave), now); return false;
        }
        view_.notify(Tooltip::Progress, tr(TextId::MsgSavingWaveform), now);
        recordWatched_ = true;
        return true;
    }
    default: return false;
    }
}
// Both channels' zero lines to the middle of the plot: Analyze -> Center channels and the F2 hold,
// as on the factory firmware: both analog zeros to the middle (80) and both digital positions to
// 500. HOLD (issue #501): both are staged for the next capture, and the view RUN returns to takes
// 500. The record on show is not re-captured and its metadata never change, so its digital
// positions centre its own analog zeros (Axis::base); a finished Single is not armed by it. Zeros
// already at the middle stage nothing (GitHub #545), so a save in progress does not refuse it.
bool ApplicationController::centerChannels(uint32_t now, const MenuRequest *remote) {
    auto options=view_.waveform().options();
    const bool held=data_.scopeHeld();
    auto request=data_.scopeRequest();
    request.frontend.position[0]=request.frontend.position[1]=80;
    const bool same=request.same(data_.scopeRequest());
    if (remote && !held && !same) remote->releaseCapture();
    // HOLD with the zeros already staged or in force: nothing to stage, RUN stays a plain resume.
    if (!(held ? same || applyFollowing(request,now,ScopeApply::StageIfHeld) : applyEdited(request,now))) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishDataTransferFirst),now); return false;
    }
    if (held) {
        beginHeldView();
        const auto &model=view_.waveform().model();
        for (unsigned c=0; c<2; ++c) {
            options.channels[c].positionPermille=int16_t(1000-(model.hasFrame() ? plot::Axis::base(model.metadata().channels[c]) : 500));
            heldView_.channels[c].positionPermille=500; // Zoom, gain and pan still return.
        }
    } else options.channels[0].positionPermille=options.channels[1].positionPermille=500;
    view_.waveform().configure(options); queuePlotSave(now);
    return true;
}
// MEASUREMENTS: Channel selects the readings the rows edit (nothing to apply); a committed reading,
// basis or short window is in force and saved; Frequency counter opens Display's counter group alone.
void ApplicationController::measurementKeys(uint32_t keys, uint32_t now) {
    ui::MeasurementsMenu menu(measurementEditor_);
    const auto key = fieldKeys(keys, menu, now);
    if (key == FieldKey::Open) {
        pushScopeReturn();
        openDisplaySection(Group::Counter);
        return;
    }
    if (key != FieldKey::Committed) return;
    if (navigator_.row() != ui::MeasurementsMenu::ChannelRow) applyMeasurements(measurementEditor_.selection(), now);
    showScopeMenu();
}
// The readouts' selection (Measurements' keys, MEAS:CONT): in force and saved.
void ApplicationController::applyMeasurements(const scope::ReadoutSelection &selection, uint32_t now) {
    prefs_.scope.measurements = state_.scope.measurements = selection;
    changed(now); dataRefresh_ = true;
}
} // namespace openosc
