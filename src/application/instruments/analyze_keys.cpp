#include "openosc/application/controller.hpp"
#include "openosc/application/menu_rows.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/ui/editors/scope_actions.hpp"
#include "openosc/ui/editors/measurement_editor.hpp"
#include "openosc/ui/scope/display_properties.hpp"
#include <algorithm>
#if defined(OPENOSC_LITE)
#include <cstdio>
#endif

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
#if !defined(OPENOSC_LITE)
    cutoffKeypadOpen_ = false;
#endif
}
ui::ChannelMenu ApplicationController::channelMenu(ui::ChannelMenu::Page page) {
#if !defined(OPENOSC_LITE)
    channelEditor_.filters(view_.waveform().filters()); // Channel > Filter as in force (a theme may have changed it).
#endif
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
    case Panel::Channel:
#if defined(OPENOSC_LITE)
        view_.properties(channelMenu(ChannelPage(scopePage_)), navigator_);
#else
        if (cutoffKeypadOpen_) showCutoffKeypad();
        else view_.properties(channelMenu(ChannelPage(scopePage_)), navigator_);
#endif
        return true;
    case Panel::Trigger: view_.properties(triggerEditor_, navigator_); return true;
    case Panel::Measurements: {
        const ui::MeasurementsMenu menu(measurementEditor_);
        if (navigator_.row() >= menu.count()) navigator_.reset(menu.count() - 1); // Its plugin has stopped.
        view_.properties(menu, navigator_);
        return true;
    }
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
#if defined(OPENOSC_LITE)
            const auto field = ui::TriggerEditor::Timing;
#else
            const auto field = triggerEditor_.page() == ui::TriggerEditor::Page::Timing ? ui::TriggerEditor::Timing : ui::TriggerEditor::Video;
#endif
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
    case Panel::Measurements: case Panel::Acquisition: case Panel::Decoder: case Panel::ScopeLayout: case Panel::ScopeColors: case Panel::Clone: break;
    default: return false;
    }
    if (popScopeReturn()) return true;
    if (scopeFromSettings_) { scopeFromSettings_ = false; returnToSettings(); return true; }
    // The cursor settings shortcut (the section alone, nothing under it): the Cursor card on return.
    const bool cursorShortcut = panel_ == Panel::Display && sectionDirect_ && plotControls_.group == Group::Cursors;
    closePanel();
    if (cursorShortcut) focusCursors();
    return true;
}
bool ApplicationController::atScopeMenuRoot() const {
#if defined(OPENOSC_LITE)
    if (state_.settingsOpen || navigator_.mode() != ui::PropertyNavigator::Mode::Browse) return false;
#else
    if (state_.settingsOpen || navigator_.mode() != ui::PropertyNavigator::Mode::Browse || cutoffKeypadOpen_) return false;
#endif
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
#if !defined(OPENOSC_LITE)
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
#endif
void ApplicationController::preparePlotControls() {
#if !defined(OPENOSC_LITE)
    plotControls_.filters = view_.waveform().filters();
#endif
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
#if !defined(OPENOSC_LITE)
    if (cutoffKeypadOpen_ && panel_ == Panel::Channel) { // The keypad: F1 Unit (the one in force), F2 Delete, F3 Enter, F4 Back.
        keys = ui::SoftKeys::list(false);
        keys.keys[0] = {TextId::MsgUnit, ui::CutoffKeypad::unitName(cutoffKeypad_.unit()), true};
        keys.keys[1] = {TextId::MsgDelete, "", true};
        keys.keys[2] = {TextId::KeypadEnter, "", true};
        return;
    }
#endif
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
        view_.cursorLines(cursors); queuePlotSave(now);
        syncCursorFocus();
        if (cursors.time || cursors.voltage) {
#if defined(OPENOSC_LITE)
            if (shown.mode == plot::Mode::XY) {
                char path[96];
                std::snprintf(path, sizeof path, "%s > %s > Y-T", tr(TextId::AnalyzeDisplay), tr(TextId::ControlsView));
                view_.notify(Tooltip::Unavailable, path, now);
            }
#else
            if (shown.mode == plot::Mode::XY || shown.mode == plot::Mode::Waterfall || shown.mode == plot::Mode::Eye) view_.notify(Tooltip::Unavailable, tr(TextId::MsgCursorsNeedAYTOrFft), now);
#endif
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
#if !defined(OPENOSC_LITE)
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
    case Actions::Clone: openClone(now); return;
    case Actions::Eye:
        preparePlotControls();
        // Another view becomes the eye diagram at once, on the selected channel, its clock and rate from
        // a UART or SPI decoder that is set up; in the eye its settings are edited as they are.
        if (plotControls_.options.mode != plot::Mode::Eye) {
            auto eye = plotControls_.options.eye();
            eye.channel = uint8_t(plotControls_.enabled[selectedChannel_] ? selectedChannel_ : selectedChannel_ ^ 1);
            eyeFromDecoder(eye);
            plotControls_.options.eye(eye);
            plotControls_.options.mode = plot::Mode::Eye;
            if (!applyDisplay(plot::Controls::Count, now)) return;
        }
        plotControls_.open(plot::Controls::EyeClockSource);
        sectionDirect_ = true; // Back returns to Analyze.
        pushScopeReturn();
        openPanel(Panel::Display, ui::DisplayProperties(plotControls_), plotControls_.index(plot::Controls::EyeClockSource)); return;
#endif
    case Actions::Measurements: pushScopeReturn(); openMeasurements(); return;
    case Actions::Display:
        preparePlotControls();
        plotControls_.options.cursors.channel = selectedChannel_;
        plotControls_.listing = true; sectionDirect_ = false;
        pushScopeReturn();
        openPanel(Panel::Display, ui::DisplayProperties(plotControls_)); return;
    case Actions::Acquisition: pushScopeReturn(); openAcquisition(ui::AcquisitionEditor::Timebase); return;
#if !defined(OPENOSC_LITE)
    case Actions::Decoder: pushScopeReturn(); openDecoder(0); return; // Protocol: Off until chosen.
    case Actions::Bode: openBode(now); return; // Its own panel (its Back: openAnalyze), or a notice why not.
#endif
    default:
        if (analyzeAction(action, now)) closePanel();
        return;
    }
}
#if !defined(OPENOSC_LITE)
// The eye diagram's clock from the decoder (Analyze > Eye diagram): a UART line's input, bit rate and frame
// (start, data, parity and stop bits); an SPI bus's data input and the clock edge it is sampled on (modes
// 0 and 3: rising, 1 and 2: falling). Any other decoder, or none, leaves the eye's own settings.
void ApplicationController::eyeFromDecoder(plot::EyeOptions &eye) const {
    const auto &d = decoder_.settings();
    if (!d.enabled) return;
    using P = decoding::Protocol;
    if ((d.protocol == P::Uart || d.protocol == P::Rs232) && !d.difference()) {
        eye.channel = d.channel & 1;
        eye.clock = plot::EyeClock::Uart;
        // The listed rate nearest the decoder's when within 3 % of it (a UART's tolerance); else Auto, which
        // measures the line (300 Bd, an unlisted rate).
        const uint32_t nearest = plot::EyeOptions::nearestRate(d.uart.baud);
        const uint32_t apart = nearest > d.uart.baud ? nearest - d.uart.baud : d.uart.baud - nearest;
        eye.bitRate = uint64_t(apart) * 100 <= uint64_t(d.uart.baud) * 3 ? nearest : 0;
        const unsigned bits = 1 + d.uart.dataBits + (d.uart.parity ? 1 : 0) + (d.uart.stopHalfBits >= 4 ? 2 : 1);
        eye.frameBits = uint8_t(std::clamp<unsigned>(bits, plot::EyeOptions::MinimumFrameBits, plot::EyeOptions::MaximumFrameBits));
    } else if (d.protocol == P::Spi) {
        eye.channel = uint8_t((d.spi.clockChannel & 1) ^ 1);
        eye.clock = d.spi.mode == 1 || d.spi.mode == 2 ? plot::EyeClock::Falling : plot::EyeClock::Rising;
        eye.bitRate = 0;
    }
}
#endif
// ANALYZE's action rows, from its keys and ANAL:ACT: false when refused (said) or not an action.
bool ApplicationController::analyzeAction(unsigned row, uint32_t now, const MenuRequest *remote) {
    switch (row) {
    case Actions::CenterChannels: return centerChannels(now, remote);
    case Actions::ResetPan: resetPan(now); return true;
    case Actions::TriggerMidpoint: return triggerMidpoint(now, false, remote);
    case Actions::CenterTrigger: return centerTrigger(now, remote);
    case Actions::ResetZoom:
        // Keep the original Home behaviour unless the user explicitly chose the zoom-only reset.
        return resetView(prefs_.scope.keys.destination(ScopeKeys::F2) != ScopeKeys::Shortcut::ZoomPan, now);
    case Actions::ArmSingle: {
        auto request = data_.scopeRequest(); request.trigger.mode = scope::TriggerMode::Single;
        if (remote) remote->releaseCapture(); // Arming starts another capture in either trigger mode.
        if (!applyScope(request, now, ScopeApply::Resume)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgCannotArmSingleCapture), now); return false; }
        return true;
    }
#if !defined(OPENOSC_LITE)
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
#endif
    default: return false;
    }
}
// Both channels' zero lines to the middle of the plot: Analyze -> Center channels and Home view,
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
// basis or short window is in force and saved; Frequency counter opens Display's counter group alone. A plugin's
// numbers are shown or hidden at the next display pass, nothing of it is saved.
void ApplicationController::measurementKeys(uint32_t keys, uint32_t now) {
    ui::MeasurementsMenu menu(measurementEditor_);
    const auto key = fieldKeys(keys, menu, now);
    if (key == FieldKey::Open) {
        pushScopeReturn();
        openDisplaySection(Group::Counter);
        return;
    }
    if (key != FieldKey::Committed) return;
    if (navigator_.row() == ui::MeasurementsMenu::PluginRow) dataRefresh_ = true;
    else if (navigator_.row() != ui::MeasurementsMenu::ChannelRow) applyMeasurements(measurementEditor_.selection(), now);
    showScopeMenu();
}
// The readouts' selection (Measurements' keys, MEAS:CONT): in force and saved.
void ApplicationController::applyMeasurements(const scope::ReadoutSelection &selection, uint32_t now) {
    prefs_.scope.measurements = state_.scope.measurements = selection;
    changed(now); dataRefresh_ = true;
}
} // namespace openosc
