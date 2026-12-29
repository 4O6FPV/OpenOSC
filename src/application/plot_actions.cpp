#include "openosc/application/controller.hpp"
#include "openosc/application/menu_rows.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/ui/scope/trace_move.hpp"

namespace openosc {
// Crossing into or out of X-Y restarts the picture and both directions leave HOLD. Entering is one
// step with the new capture settings: if the capture cannot restart, nothing has changed.
[[gnu::noinline]] bool ApplicationController::changePlotMode(plot::Options &options, plot::Mode before, uint32_t now) {
    if (!plot::XyMode::crossed(before, options.mode)) return true;
    if (options.mode != plot::Mode::XY) return data_.runScope();
    auto request = data_.scopeRequest();
    auto planned = options;
    plot::XyMode::enter(request, planned);
    if (!applyScope(request, now, ScopeApply::Resume)) return false;
    options = planned;
    return true;
}
void ApplicationController::plotKeys(uint32_t keys, uint32_t now, bool fine) {
    const bool enabled[] = {channelShown(0), channelShown(1)};
#if !defined(OPENOSC_LITE)
    const bool sourcesChanged = plotControls_.enabled[0] != enabled[0] || plotControls_.enabled[1] != enabled[1];
#endif
    for (unsigned c = 0; c < 2; ++c) plotControls_.enabled[c] = enabled[c];
    plotControls_.view = view_.channelView(); // Swap CH1/CH2: the rows name inputs as the plot does.
#if !defined(OPENOSC_LITE)
    plotControls_.filters = view_.waveform().filters(); // Channel > Filter as in force (Show filter details).
#endif
    ui::DisplayProperties list(plotControls_, fine);
#if !defined(OPENOSC_LITE)
    if (sourcesChanged && navigator_.mode() == ui::PropertyNavigator::Mode::Choice &&
        list.row(navigator_.row()) == plot::Controls::FftSource) {
        navigator_.cancel(list); // The same index can now refer to another input.
        view_.properties(list, navigator_);
        return;
    }
#endif
    if (list.listing()) { // Display's list: fields applied at once, a page opens, F2 the cursor settings, Back goes up.
        if (scopeMenuKeys(keys, now)) return;
        const auto key = fieldKeys(keys, list, now);
        if (key == FieldKey::Committed) {
            applyDisplay(list.row(navigator_.row()), now);
            view_.properties(ui::DisplayProperties(plotControls_, fine), navigator_);
            return;
        }
        if (key != FieldKey::Open) return;
        using Entry = ui::DisplayProperties::Entry;
        const auto entry = Entry(navigator_.row());
#if !defined(OPENOSC_LITE)
        if (entry == Entry::Layout || entry == Entry::Colors) { // Their own panels; Back returns here.
            pushScopeReturn();
            openScopeLooks(entry == Entry::Colors);
            return;
        }
#endif
        plotControls_.group = ui::DisplayProperties::group(entry);
        plotControls_.listing = false;
        navigator_.reset();
        view_.properties(ui::DisplayProperties(plotControls_, fine), navigator_);
        return;
    }
    const auto key = fieldKeys(keys, list, now);
    const unsigned row = list.row(navigator_.row());
    if (key == FieldKey::Committed || key == FieldKey::Action) {
        applyDisplay(row, now);
        view_.properties(ui::DisplayProperties(plotControls_, fine), navigator_);
    }
}
// A committed field, a view shortcut (Count), or an action row.
// Refused, the drafts return to the view in force (the panel never shows an unapplied value).
bool ApplicationController::applyDisplay(unsigned row, uint32_t now, const MenuRequest *remote) {
    if (row == plot::Controls::CenterTrigger) {
        const bool centered = centerTrigger(now, remote);
        plotControls_.options = view_.waveform().options();
        return centered;
    }
    if (row == plot::Controls::ResetPan) { // As Analyze > Position & reset > Reset pan.
        resetPan(now);
        plotControls_.options = view_.waveform().options();
        return true;
    }
    const auto refuse = [&](const char *why) {
        view_.notify(Tooltip::Unavailable, why, now);
        plotControls_.options = view_.waveform().options();
        return false;
    };
    auto &widget = view_.waveform();
    if (row == plot::Controls::MathTrace && plotControls_.options.math == widget.options().math) {
        dataRefresh_ = true; // A plugin's curve took MATH's place or left it: the operation stays as saved.
        return true;
    }
#if defined(OPENOSC_LITE)
    if (row == plot::Controls::Clear) {
        widget.clearHistory();
        return true;
    }
#else
    if (row == plot::Controls::FilterDetails) { // Kept with the filters (Theme::filters), not the plot options.
        widget.filters(plotControls_.filters);
        queuePlotSave(now);
        return true;
    }
    if (row == plot::Controls::Clear) {
        widget.clearHistory();
        widget.clearReference();
        view_.notify(Tooltip::Done, tr(TextId::MsgHistoryAndReferenceCleared), now);
        return true;
    }
    if (row == plot::Controls::Reference) {
        const auto &options = widget.options();
        const unsigned channel = plotControls_.channel;
        const char *VisibleTrace = tr(TextId::MsgReferenceNeedsAVisibleYTChannel);
        if ((options.mode != plot::Mode::Time && options.mode != plot::Mode::SpectrumOverlay) ||
            !options.channels[channel].visible) return refuse(VisibleTrace);
        scope::FrameLease frame;
        if (!data_.acquireScopeWait(frame)) return refuse(tr(TextId::MsgReferenceNeedsACompletedFrame));
        widget.setFrame(frame.view());
        if (!widget.captureReference(channel)) return refuse(VisibleTrace);
        view_.notify(Tooltip::Done, view_.channelView().slot(channel) ? tr(TextId::MsgCh2ReferenceCaptured) : tr(TextId::MsgCh1ReferenceCaptured), now);
        return true;
    }
#endif
    const auto &frontend=data_.scopeRequest().frontend;
    const bool heldXy = data_.scopeHeld() && view_.waveform().options().mode == plot::Mode::XY;
    const bool ch1 = heldXy ? channelShown(0) : frontend.enabled[0];
    const bool ch2 = heldXy ? channelShown(1) : frontend.enabled[1];
    if (plotControls_.options.mode==plot::Mode::XY &&
        (!ch1 || !ch2 || !plotControls_.options.channels[0].visible || !plotControls_.options.channels[1].visible)) {
        return refuse(tr(TextId::MsgXyNeedsCh1Ch2EnabledAndVisible));
    }
#if !defined(OPENOSC_LITE)
    if (plotControls_.options.showsSpectrum() && !plotControls_.enabled[plotControls_.options.spectrum.channel] &&
        plotControls_.enabled[plotControls_.options.spectrum.channel ^ 1])
        plotControls_.options.spectrum.channel ^= 1;
    if (auto eye = plotControls_.options.eye(); plotControls_.options.mode == plot::Mode::Eye && !plotControls_.enabled[eye.channel] &&
        plotControls_.enabled[eye.channel ^ 1]) {
        eye.channel ^= 1; // The data on an input that is on (a clock mode then reports the other off).
        plotControls_.options.eye(eye);
    }
#endif
    if (remote && plot::XyMode::crossed(widget.options().mode, plotControls_.options.mode)) remote->releaseCapture();
    if (!changePlotMode(plotControls_.options,widget.options().mode,now)) return refuse(tr(TextId::MsgFinishDataTransferFirst));
#if !defined(OPENOSC_LITE)
    if (row == plot::Controls::FftSource && plotControls_.options.spectrumOnly()) {
        plotControls_.channel = plotControls_.options.spectrum.channel;
        plotControls_.options.cursors.channel = plotControls_.channel;
    }
#endif
    widget.configure(plotControls_.options);
    if (row == plot::Controls::Pan) keepHeldPan();
    selectedChannel_ = plotControls_.channel;
    plotControls_.options = widget.options(); // As the view took it (X-Y adds its own).
    queuePlotSave(now);
    dataRefresh_ = true;
    return true;
}
} // namespace openosc
