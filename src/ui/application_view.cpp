#include "openosc/ui/application_view.hpp"
#include "openosc/ui/components/scope_styles.hpp"
#include "openosc/acquisition/trigger_level.hpp"
#include <cstdio>
#include <cstring>
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/scope/tag_digits.hpp"
#include "openosc/ui/components/status_bar_layout.hpp"
#include "openosc/ui/components/status_icons.hpp"
#include "openosc/ui/text_direction.hpp"
#include <algorithm>

namespace openosc {
namespace {
// The notice: two lines of IBM Plex 12 over the cards, grown upward to the status bar for a longer one.
constexpr int ToastX = 8, ToastWidth = 304, ToastHeight = 40, ToastPadding = 4, ToastBottom = 218;
constexpr int ToastTallest = ToastBottom - ui::StatusBarLayout::Height;
constexpr int AdjustmentWidth = 176, AdjustmentHeight = 54;
constexpr uint32_t AdjustmentDuration = 1250;
}
void ApplicationView::build(const Theme &theme) {
    const auto shell = host_.shell(); // A rebuild: the screen in front, restored below.
    host_.clear(); battery_.clear();
    if (menu_) {
        clearMenuContent();
        lv_obj_delete(menu_);
    }
    previewMenuIndex_ = -1;
    if (toast_) lv_obj_delete(toast_);
    if (adjustment_) lv_obj_delete(adjustment_);
    adjustment_ = adjustmentTitle_ = adjustmentValue_ = nullptr;
    if (generatorIndicator_) lv_obj_delete(generatorIndicator_);
    if (usbIndicator_) lv_obj_delete(usbIndicator_);
    if (wifiIndicator_) lv_obj_delete(wifiIndicator_);
    if (fps_) lv_obj_delete(fps_);
    if (trigger_) lv_obj_delete(trigger_);
    if (edge_) lv_obj_delete(edge_);
    if (channelTag_) lv_obj_delete(channelTag_);
    channelTag_ = nullptr;
    if (clock_) lv_obj_delete(clock_);
#if !defined(OPENOSC_LITE)
    bode_.clear();
    bodeHeader_ = false;
#endif
    clock_ = nullptr; clockInk_ = 0; clockLayout_ = 0; // The icons and the overview below are created at their usual places.
    channelTagChannel_ = NoTriggerChannel;
    overview_.clear();
    powerHold_.theme(theme);
    theme_ = &theme;
    notice_ = Notice::None;
    auto *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(theme.background), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(theme.foreground), 0);
    lv_obj_set_scrollable(screen, false);
    ui::TextDirection::follow(screen);
    ui::TextDirection::follow(lv_layer_top()); // The power-off overlay.
    host_.build(screen, theme);
    applyScopeTheme(false); // The next measurement() activates with it.
    menu_ = lv_obj_create(screen);
    lv_obj_remove_style_all(menu_);
    lv_obj_set_size(menu_, 304, 218);
    lv_obj_set_style_bg_opa(menu_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(menu_, lv_color_hex(theme.background), 0);
    lv_obj_set_style_border_color(menu_, lv_color_hex(theme.grid), 0);
    lv_obj_set_style_border_width(menu_, 1, 0);
    lv_obj_set_style_radius(menu_, 3, 0);
    lv_obj_set_scrollable(menu_, false);
    lv_obj_set_hidden(menu_, true);
    toast_ = label(screen, "", ToastX, ToastBottom - ToastHeight);
    lv_obj_set_size(toast_, ToastWidth, ToastHeight);
    ui::Elements::overlayPanel(toast_, shown());
    lv_obj_set_style_pad_all(toast_, ToastPadding, 0);
    lv_obj_set_hidden(toast_, true);
    using Layout = ui::StatusBarLayout;
    generatorIndicator_ = ui::StatusIcons::generator(screen, Layout::Generator.x, 4, theme.generator);
    lv_obj_set_hidden(generatorIndicator_, true);
    generatorOn_ = false;
    usbIndicator_ = ui::StatusIcons::usb(screen, Layout::Usb.x, 4, theme.accent);
    lv_obj_set_hidden(usbIndicator_,true); usbConnected_ = false;
    wifiIndicator_ = ui::StatusIcons::wifi(screen, Layout::WifiIconClockOff.x, 4, theme.accent);
    lv_obj_set_hidden(wifiIndicator_,true); wireless_ = companion::Wireless::Hidden;
    overview_.create(screen, theme);
    edge_ = lv_line_create(screen);
    lv_obj_set_pos(edge_,Layout::edge(Layout::Trigger).x,5 - Layout::ScopeLift);
    lv_obj_set_style_line_color(edge_,lv_color_hex(theme.muted),0);
    lv_obj_set_style_line_width(edge_,1,0);
    channelTag_ = lv_obj_create(screen);
    lv_obj_remove_style_all(channelTag_);
    lv_obj_set_size(channelTag_,plot::PlotFrame::TagWidth,plot::PlotFrame::TagHeight);
    lv_obj_set_pos(channelTag_,Layout::level(Layout::Trigger).x,5 - Layout::ScopeLift);
    lv_obj_add_event_cb(channelTag_,drawChannelTag,LV_EVENT_DRAW_MAIN,this);
    lv_obj_set_hidden(channelTag_,true);
    clock_ = lv_obj_create(screen); // Nothing of its own but the glyph: no background, no border.
    lv_obj_remove_style_all(clock_);
    lv_obj_set_size(clock_, Layout::ClockWidth, Layout::ClockHeight);
    lv_obj_set_pos(clock_, Layout::ClockBesideIcon.x, Layout::ClockYIcon); // Placed by placeClock().
    lv_obj_add_event_cb(clock_, drawClock, LV_EVENT_DRAW_MAIN, this);
    lv_obj_set_hidden(clock_, true);
#if !defined(OPENOSC_LITE)
    bode_.create(screen, theme); // Over the plot, under the toast (raised when shown).
#endif
    trigger_ = label(screen,"",Layout::level(Layout::Trigger).x+plot::PlotFrame::TagWidth+1,4 - Layout::ScopeLift);
    lv_obj_set_size(trigger_,Layout::LevelWidth-plot::PlotFrame::TagWidth-1,14);
    lv_obj_set_style_text_font(trigger_,ui::Elements::font(12),0);
    fps_ = label(screen,"",Layout::Fps.x,4);
    lv_obj_set_size(fps_,Layout::Fps.width,14);
    lv_obj_set_style_text_font(fps_,ui::Elements::font(12),0);
    lv_obj_set_style_text_align(fps_,LV_TEXT_ALIGN_RIGHT,0);
    lv_obj_set_style_text_color(fps_,lv_color_hex(theme.muted),0);
    lv_obj_set_hidden(fps_,true); fpsWanted_ = fpsVisible_ = false;
    battery_.create(screen);
    host_.statusX(Layout::StatusX);
    statusRight_ = -1;
    // Rebuilt under a menu (a theme, a language): the shell in the new theme with the state pill as
    // it was, as measurement() leaves it; the screen itself activates when the menu closes.
    if (!shell.active) return;
    host_.restore(shell);
    paintShell();
    refreshIndicators();
}
void ApplicationView::capture(const scope::FrameView &frame, bool held, unsigned channel, DataStatus health) {
    scope_.update(frame, held, channel, health);
    if (!host_.overlayActive()) overview_.update(host_.waveform().model(), host_.channelView());
    refreshIndicators();
}
void ApplicationView::previewScopeWindow() {
    if (!host_.waveform().previewWindow()) return;
    scope_.windowChanged();
    if (!host_.overlayActive()) overview_.update(host_.waveform().model(), host_.channelView());
}
void ApplicationView::previewScopePositions(const scope::FrameMetadata *next, const scope::TriggerSettings *trigger) {
    auto &widget = host_.waveform();
    // The cursor lines keep their places on the plot: another scale, window or position changes what they read.
    if (widget.previewPositions(next, trigger) || widget.needsFrame()) host_.scopeFooter().refreshCursors();
}
void ApplicationView::cursorLines(const plot::CursorOptions &cursors) {
    if (host_.waveform().cursorLines(cursors)) host_.scopeFooter().refreshCursors();
}
void ApplicationView::cursorFocus(plot::CursorLine line) {
    host_.waveform().cursorFocus(line);
    host_.scopeFooter().refreshCursors();
}
#if OPENOSC_PLUGINS
void ApplicationView::pluginChanged(bool plot) {
    if (plot) host_.waveform().pluginChanged();
    host_.scopeFooter().pluginChanged();
}
#endif
void ApplicationView::refreshIndicators() {
    // A state wider than its column hides what it would cover instead of overlapping it. The
    // right side (overview, USB, GEN) lies past the widest state and never gives way.
    using Layout = ui::StatusBarLayout;
    statusRight_ = host_.statusRight();
    const bool scope = overviewShown();
    overview_.visible(scope);
    const bool trigger = scope && trigger_ && edge_ && Layout::trigger(statusRight_);
    if (trigger_) lv_obj_set_hidden(trigger_, !trigger);
    if (edge_) lv_obj_set_hidden(edge_, !trigger);
    if (channelTag_) lv_obj_set_hidden(channelTag_, !trigger || channelTagChannel_ == NoTriggerChannel);
    const bool dense = scope && battery_.text() && wirelessShown();
    if (usbIndicator_) lv_obj_set_hidden(usbIndicator_, !usbConnected_ ||
        (dense && !Layout::clear(statusRight_, Layout::UsbDense2)));
    placeFps();
    placeClock();
}
void ApplicationView::raiseStatusIndicator(lv_obj_t *indicator) {
    if (previewMenuIndex_ < 0) lv_obj_move_foreground(indicator);
}
// The run profile glyph: enabled in the Scope, left of the battery; beside a text battery USB, GEN and
// the overview close up. Moved only when the setting, the mode or the battery display changes (never
// by a reading, a state or the profile); the glyph unless no profile runs. No pill reaches either.
// The wireless glyph joins this row: left of the clock glyph (or the battery), and a text battery with
// it closes the USB/GEN/overview chain one step further up (Dense2) to clear it.
void ApplicationView::placeClock() {
    if (!clock_ || !usbIndicator_ || !generatorIndicator_ || !overview_.root()) return;
    using Layout = ui::StatusBarLayout;
    const bool scope = mode_ == MeasurementMode::Oscilloscope;
    const bool on = clockEnabled_ && scope;
    const bool textBattery = battery_.text();
    const bool dense2 = overviewShown() && textBattery && wirelessShown();
    const bool dense1 = overviewShown() && textBattery && !wirelessShown() && on;
    const uint8_t layout = (textBattery ? 1 : 0) | (on ? 2 : 0) | (dense1 ? 4 : 0) | (dense2 ? 8 : 0) | (scope ? 16 : 0);
    if (layout != clockLayout_) {
        clockLayout_ = layout;
        const int height = scope ? Layout::ScopeHeight : Layout::Height;
        battery_.centerIn(height);
        const int iconY = (height - ui::StatusIcons::Height) / 2;
        lv_obj_set_y(usbIndicator_, iconY);
        lv_obj_set_y(generatorIndicator_, iconY);
        if (wifiIndicator_) lv_obj_set_y(wifiIndicator_, iconY);
        if (fps_) lv_obj_set_y(fps_, scope ? 4 - Layout::ScopeLift : 4);
        // The chain clears the leftmost glyph on the right: the wireless glyph sits left of the clock
        // glyph, which sits left of the battery. Only a text battery needs the room; the widest icon
        // glyph (285) still clears the overview's usual right edge (282), so it never closes up.
        lv_obj_set_x(usbIndicator_, (dense2 ? Layout::UsbDense2 : dense1 ? Layout::UsbDense : Layout::Usb).x);
        lv_obj_set_x(generatorIndicator_, (dense2 ? Layout::GeneratorDense2 : dense1 ? Layout::GeneratorDense : Layout::Generator).x);
        lv_obj_set_x(overview_.root(), (dense2 ? Layout::OverviewDense2 : dense1 ? Layout::OverviewDense : Layout::Overview).x);
        lv_obj_set_pos(clock_, Layout::clock(textBattery).x, Layout::clockY(textBattery));
        if (wifiIndicator_) lv_obj_set_x(wifiIndicator_, Layout::wifi(textBattery, on).x);
    }
    const bool visible = on && ui::ProfileGlyph::shown(clockMode_);
    if (visible == !lv_obj_is_hidden(clock_)) return;
    lv_obj_set_hidden(clock_, !visible);
    if (visible) raiseStatusIndicator(clock_);
}
// Its ink on the bar as shown (the Scope's look, light or dark); invalidated only when it changes.
void ApplicationView::paintClock() {
    if (!clock_) return;
    const auto &t = shown();
    const uint32_t ink = ui::ProfileGlyph::color(clockMode_, t.background, t.muted);
    if (ink == clockInk_) return;
    clockInk_ = ink;
    lv_obj_invalidate(clock_);
}
void ApplicationView::clockProfile(bool enabled, uint32_t mode) {
    if (!ui::ProfileGlyph::shown(mode)) mode = RunModeCount;
    if (enabled == clockEnabled_ && mode == clockMode_) return; // Each display pass: nothing to do.
    const bool letter = mode != clockMode_;
    clockEnabled_ = enabled; clockMode_ = mode;
    if (letter && clock_) lv_obj_invalidate(clock_);
    paintClock();
    placeClock();
}
void ApplicationView::drawClock(lv_event_t *event) {
    auto &self = *static_cast<ApplicationView *>(lv_event_get_user_data(event));
    auto *layer = lv_event_get_layer(event);
    lv_area_t area;
    lv_obj_get_coords(self.clock_, &area);
    lv_draw_rect_dsc_t ink;
    lv_draw_rect_dsc_init(&ink);
    ink.bg_color = lv_color_hex(self.clockInk_);
    using Glyph = ui::ProfileGlyph;
    for (int y = 0; y < Glyph::Height; ++y)
        for (int x = 0; x < Glyph::Width;) {
            if (!Glyph::ink(self.clockMode_, x, y)) { ++x; continue; }
            const int start = x;
            while (x < Glyph::Width && Glyph::ink(self.clockMode_, x, y)) ++x;
            lv_area_t run = {lv_coord_t(area.x1 + start), lv_coord_t(area.y1 + y), lv_coord_t(area.x1 + x - 1), lv_coord_t(area.y1 + y)};
            lv_draw_rect(layer, &ink, &run);
        }
}
// The counter has its own column; only a pill wide enough to reach it hides it. Dense2 (text battery +
// wireless glyph) puts USB on the counter's column, so there the counter yields.
void ApplicationView::placeFps(bool force) {
    using Layout = ui::StatusBarLayout;
    if (!fps_ || !trigger_) return; // Not built yet.
#if defined(OPENOSC_LITE)
    const bool visible = fpsWanted_ && Layout::clear(statusRight_, Layout::Fps) &&
#else
    const bool visible = fpsWanted_ && Layout::clear(statusRight_, Layout::Fps) && !bodeHeader_ &&
#endif
        !(overviewShown() && battery_.text() && wirelessShown() && usbConnected_);
    if (!force && visible == fpsVisible_) return;
    fpsVisible_ = visible;
    lv_obj_set_hidden(fps_, !visible);
    if (visible) raiseStatusIndicator(fps_);
}
#if !defined(OPENOSC_LITE)
void ApplicationView::decoderResults(const ui::DecodeTable::Content &table, const char *info, const decoding::ResultSet *traced) {
    auto &t = host_.decodeTable();
    if (t.visible()) t.show(table, info);
    auto &strip = host_.decodeStrip();
    if (strip.visible()) strip.show(traced, table.sets, table.revision, host_.waveform().model().viewport(),
                                    table.settings && table.settings->uart.ascii);
}
#endif
void ApplicationView::batteryDisplay(uint8_t mode, uint8_t color) {
    battery_.display(mode, color);
    refreshIndicators();
}
void ApplicationView::drawChannelTag(lv_event_t *event) {
    auto &self = *static_cast<ApplicationView *>(lv_event_get_user_data(event));
    auto *layer = lv_event_get_layer(event);
    lv_area_t area;
    lv_obj_get_coords(self.channelTag_, &area);
    lv_draw_rect_dsc_t box, ink;
    lv_draw_rect_dsc_init(&box); lv_draw_rect_dsc_init(&ink);
    box.bg_color = lv_color_hex(self.channelTagColor_);
    ink.bg_color = lv_color_hex(self.channelTagInk_);
    lv_draw_rect(layer, &box, &area);
    const int x0 = area.x1 + plot::TagDigits::Left, y0 = area.y1 + plot::TagDigits::Top;
    const unsigned digit = self.host_.channelView().slot(self.channelTagChannel_); // The source's on-screen number.
    for (int y = 0; y < plot::TagDigits::Height; ++y)
        for (int x = 0; x < plot::TagDigits::Width;) {
            if (!plot::TagDigits::ink(digit, x, y)) { ++x; continue; }
            const int start = x;
            while (x < plot::TagDigits::Width && plot::TagDigits::ink(digit, x, y)) ++x;
            lv_area_t run = {lv_coord_t(x0 + start), lv_coord_t(y0 + y), lv_coord_t(x0 + x - 1), lv_coord_t(y0 + y)};
            lv_draw_rect(layer, &ink, &run);
        }
}
void ApplicationView::refreshTriggerColors(unsigned channel) {
    if (!channelTag_ || channel >= NoTriggerChannel) return;
    const uint32_t color = scopeLook_.trigger(host_.channelView().slot(channel) ? scopeTheme_.channel2 : scopeTheme_.channel1);
    const uint32_t ink = scopeLook_.tagText(color);
    ui::Elements::textColor(trigger_, color);
    if (channel == channelTagChannel_ && color == channelTagColor_ && ink == channelTagInk_) return;
    const bool first = channelTagChannel_ == NoTriggerChannel;
    channelTagChannel_ = channel;
    channelTagColor_ = color;
    channelTagInk_ = ink;
    if (first) lv_obj_set_hidden(channelTag_, lv_obj_is_hidden(trigger_));
    lv_obj_invalidate(channelTag_);
}
void ApplicationView::scopeTrigger(const scope::TriggerSettings &trigger, const scope::ChannelMetadata &channel) {
    const auto threshold = trigger.comparatorLevel();
    char level[24];
    if (!channel.calibrated || !channel.probeDenominator ||
        !plot::Format::quantity(scope::TriggerLevel::shownVolts(threshold, channel), channel.unit(), level, sizeof level, 3))
        std::snprintf(level, sizeof level, "%d", threshold);
    if (!trigger_ || !edge_) return;
    scope_.triggerType(trigger.type);
    if (std::strcmp(lv_label_get_text(trigger_), level)) { lv_label_set_text(trigger_, level); placeFps(); }
    refreshTriggerColors(unsigned(trigger.channel));
    static const lv_point_precise_t rising[] = {{0, 9}, {3, 9}, {3, 1}, {7, 1}}, falling[] = {{0, 1}, {3, 1}, {3, 9}, {7, 9}};
    const auto *points = trigger.comparatorEdge() == scope::Edge::Rising ? rising : falling;
    if (lv_line_get_points(edge_) != points) lv_line_set_points(edge_, points, 4);
}
void ApplicationView::fps(bool visible, uint32_t value) {
    char text[20]; std::snprintf(text,sizeof text,"%lu fps",static_cast<unsigned long>(value));
    counter(visible, text);
}
void ApplicationView::counter(bool visible, const char *text) {
    fpsWanted_ = visible;
    const bool changed = fps_ && visible && std::strcmp(lv_label_get_text(fps_), text);
    if (changed) lv_label_set_text(fps_, text);
    placeFps(changed); // Its width changed: placed again.
}
void ApplicationView::multimeter(const dmm::Result &result, bool held, DataStatus status, const ui::MeterContext &context) {
    const auto previous = meter_.paletteScheme();
    meter_.update(result, held, status, context);
    if (meter_.paletteScheme() != previous) paintStatusIndicators();
}
void ApplicationView::scopeAppearance(const ScopeAppearance &appearance) {
    if (!appearance.valid() || appearance == scopeAppearance_) return;
    dismissAdjustment();
    scopeAppearance_ = appearance;
    if (!theme_) return;
    applyScopeTheme(true);
    paintShell();
}
void ApplicationView::paintShell() {
    const auto &t = shown();
    auto *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(t.background), 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(t.foreground), 0);
    lv_obj_set_style_bg_color(menu_, lv_color_hex(t.background), 0);
    lv_obj_set_style_border_color(menu_, lv_color_hex(t.grid), 0);
    ui::Elements::overlayPanel(toast_, t);
    paintStatusIndicators();
    lv_obj_set_style_line_color(edge_, lv_color_hex(t.muted), 0);
    refreshTriggerColors(channelTagChannel_);
    overview_.palette(t);
#if !defined(OPENOSC_LITE)
    bode_.colors(t);
#endif
    paintClock();
}
void ApplicationView::paintStatusIndicators() {
    const auto &theme = shown();
    uint32_t muted = theme.muted, usb = theme.accent, generator = theme.generator;
    if (mode_ == MeasurementMode::Multimeter && ui::MeterStyles::colorsShell(meter_.paletteScheme())) {
        const auto &palette = meter_.look().palette;
        host_.chromeBackground(palette.background);
        muted = palette.muted;
        usb = palette.accent;
        generator = palette.needle;
        battery_.colors(palette.muted, palette.accent, palette.alert);
    } else {
        if (mode_ == MeasurementMode::Multimeter) host_.chromeBackground(theme.background);
        battery_.colors();
    }
    lv_obj_set_style_image_recolor(usbIndicator_, lv_color_hex(usb), 0);
    paintWireless();
    lv_obj_set_style_image_recolor(generatorIndicator_, lv_color_hex(generator), 0);
    ui::Elements::textColor(fps_, muted);
}
// The Scope's theme: the base theme under the appearance's look (ScopeStyles); the host repaints the
// Scope with it when it shows, nothing is rebuilt.
void ApplicationView::applyScopeTheme(bool apply) {
    scopeLook_ = ui::ScopeStyles::look(*theme_, scopeAppearance_);
    ui::ScopeStyles::effective(*theme_, scopeLook_, scopeTheme_);
    host_.scopeTheme(&scopeTheme_, &scopeLook_, apply);
}
void ApplicationView::measurement(const ApplicationState &state) {
    if (unsigned(state.mode) >= InstrumentModeCount) return;
    dismissAdjustment();
    mode_ = state.mode;
    menuUptime_ = nullptr;
    restoreMenuOrder();
    lv_obj_set_hidden(menu_, true);
#if !defined(OPENOSC_LITE)
    bode_.hide();
    bodeHeader_ = false;
#endif
    host_.activate(state.mode);
    paintShell(); // The Scope's appearance or the base theme, by the screen in front.
    ui::InstrumentScreen *screens[] = {&scope_, &meter_, &generator_};
    screens[unsigned(state.mode)]->activate(state);
    refreshIndicators();
}
#if !defined(OPENOSC_LITE)
void ApplicationView::bodePlot(const ui::BodeViewData &data) {
    dismissAdjustment();
    host_.overlay(true);
    menuUptime_ = nullptr;
    restoreMenuOrder();
    lv_obj_set_hidden(menu_, true);
    if (!bodeHeader_) {
        bodeHeader_ = true;
        host_.status("BODE", ui::StatusTone::Neutral);
        refreshIndicators();
    }
    bode_.show(data);
    if (toastShowing()) lv_obj_move_foreground(toast_); // A notice stays over the plot.
}
#endif
void ApplicationView::generatorActive(bool enabled) {
    if (generatorOn_ == enabled) return;
    generatorOn_ = enabled;
    lv_obj_set_hidden(generatorIndicator_, !enabled);
    if (enabled) raiseStatusIndicator(generatorIndicator_);
}
void ApplicationView::usbConnected(bool connected) {
    if (usbConnected_ == connected) return;
    usbConnected_ = connected;
    refreshIndicators();
    if (connected) raiseStatusIndicator(usbIndicator_);
}
void ApplicationView::wireless(companion::Wireless state) {
    if (!wifiIndicator_ || wireless_ == state) return;
    const bool wasShown = wirelessShown();
    wireless_ = state;
    lv_obj_set_hidden(wifiIndicator_, !wirelessShown());
    ui::StatusIcons::wifiJoining(wifiIndicator_, state == companion::Wireless::Joining);
    paintWireless();
    if (wirelessShown() && !wasShown) raiseStatusIndicator(wifiIndicator_);
    // Shown or hidden: the glyph joins or leaves the row, so the chain a text battery pushes closes up
    // (Dense2) or opens and the counter yields or takes back its right end.
    if (wirelessShown() != wasShown) refreshIndicators();
}
// The accent of the status bar (the DMM palette's when it colours the shell, as USB's), muted while Idle.
void ApplicationView::paintWireless() {
    if (!wifiIndicator_) return;
    const auto &theme = shown();
    const bool shell = mode_ == MeasurementMode::Multimeter && ui::MeterStyles::colorsShell(meter_.paletteScheme());
    const bool idle = wireless_ == companion::Wireless::Idle;
    const uint32_t ink = shell ? (idle ? meter_.look().palette.muted : meter_.look().palette.accent)
                               : (idle ? theme.muted : theme.accent);
    lv_obj_set_style_image_recolor(wifiIndicator_, lv_color_hex(ink), 0);
}
void ApplicationView::notify(Tooltip kind, const char *text, uint32_t now, Notice notice) {
    if (!Tooltips::shown(tooltipsHidden_, kind)) return; // Before LVGL: a hidden kind costs nothing.
    const uint32_t current=lv_tick_get();
    if (int32_t(current-now)>0) now=current; // A file operation may have outlived the caller's tick.
    { // Two lines wrapped in IBM Plex 12, else in the condensed 11; a longer message grows the notice
        // upward to the status bar (12, then 11). A message is never cut; one taller still is reported.
        const int inset = ToastPadding + lv_obj_get_style_border_width(toast_, LV_PART_MAIN); // Each side of the text.
        const int Width = ToastWidth - 2 * inset;
        const auto candidates = ui::TextCandidates::of(text);
        auto policy = ui::TextPolicy::faces(font(12), font(11));
        policy.wrap = policy.critical = true;
        int box = ToastHeight - 2 * inset;
        auto choice = ui::TextFit::choose(candidates, policy, Width, box);
        if (!choice.fits()) choice = ui::TextFit::choose(candidates, policy, Width, box = ToastTallest - 2 * inset);
        ui::TextDiagnostics::report("Notice", candidates, policy, choice, Width, box);
        ui::TextFit::apply(toast_, choice);
        const int height = std::max(ToastHeight, std::min(ToastTallest, choice.height + 2 * inset));
        lv_obj_set_size(toast_, ToastWidth, height);
        lv_obj_set_pos(toast_, ToastX, ToastBottom - height);
    }
    lv_obj_set_hidden(toast_, false);
    lv_obj_move_foreground(toast_);
    toastUntil_ = now + 3000;
    notice_ = notice;
    noticeKind_ = kind;
}
void ApplicationView::channelView(const plot::ChannelView &view) {
    if (view == host_.channelView()) return;
    if (!menu_ || mode_ != MeasurementMode::Oscilloscope) {
        host_.channelView(view);
        return;
    }
    scope_.channelView(view);
    if (channelTag_) lv_obj_invalidate(channelTag_); // Its digit, even when both channels share a colour.
    refreshTriggerColors(channelTagChannel_);
    if (!host_.overlayActive()) overview_.update(host_.waveform().model(), view);
}
void ApplicationView::tooltips(uint8_t hidden) {
    tooltipsHidden_ = hidden;
    if (toastShowing() && !Tooltips::shown(hidden, noticeKind_)) dismissNotice(notice_);
}
void ApplicationView::dismissNotice(Notice kind) {
    if (!toastShowing() || notice_ != kind) return;
    lv_obj_set_hidden(toast_, true);
    notice_ = Notice::None;
}
bool ApplicationView::showAdjustment(const char *title, const char *value, uint32_t now, bool editor) {
    if (!menu_) return false;
    lv_area_t area;
    if (editor) {
        if (mode_ != MeasurementMode::Oscilloscope || lv_obj_is_hidden(menu_)) return false;
        area = {8, MenuTop, 311, MenuTop + MenuHeight - 1};
    } else if (mode_ == MeasurementMode::Oscilloscope) {
        if (!host_.traceDrawn()) return false;
        area = host_.waveform().plotArea();
    } else if (mode_ == MeasurementMode::Multimeter && !host_.overlayActive()) {
        using Layout = ui::ScreenLayout;
        area = {Layout::ButtonsX, Layout::Top, Layout::ButtonsX + Layout::ButtonsWidth - 1, Layout::MenuKeysY - 1};
    } else return false;
    if (lv_area_get_width(&area) < AdjustmentWidth || lv_area_get_height(&area) < AdjustmentHeight) return false;
    if (!adjustment_) {
        adjustment_ = lv_obj_create(lv_obj_get_parent(menu_));
        lv_obj_remove_style_all(adjustment_);
        lv_obj_set_clickable(adjustment_, false);
        lv_obj_set_scrollable(adjustment_, false);
        lv_obj_set_hidden(adjustment_, true);
        adjustmentTitle_ = label(adjustment_, "", 6, 3);
        adjustmentValue_ = label(adjustment_, "", 6, 18);
        lv_obj_set_style_text_align(adjustmentTitle_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_align(adjustmentValue_, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (lv_obj_is_hidden(adjustment_)) {
        ui::Elements::overlayPanel(adjustment_, shown());
        lv_obj_set_style_bg_opa(adjustment_, LV_OPA_80, 0);
        lv_obj_set_style_radius(adjustment_, 5, 0);
        ui::Elements::textColor(adjustmentTitle_, shown().accent);
        ui::Elements::textColor(adjustmentValue_, shown().foreground);
    }
    constexpr int Padding = 14;
    const int titleWidth = ui::Elements::textWidth(title, 12), valueWidth = ui::Elements::textWidth(value, 24);
    const int width = std::clamp(std::max(titleWidth, valueWidth) + Padding, AdjustmentWidth,
                                 std::min<int>(lv_area_get_width(&area), 236));
    lv_obj_set_size(adjustment_, width, AdjustmentHeight);
    lv_obj_set_width(adjustmentTitle_, width - Padding);
    lv_obj_set_width(adjustmentValue_, width - Padding);
    unsigned valueSize = 24;
    if (valueWidth > width - Padding) valueSize = ui::Elements::textWidth(value, 14) > width - Padding ? 12 : 14;
    const auto *face = font(valueSize);
    if (lv_obj_get_style_text_font(adjustmentValue_, LV_PART_MAIN) != face)
        lv_obj_set_style_text_font(adjustmentValue_, face, 0);
    lv_obj_set_pos(adjustment_, (area.x1 + area.x2 + 1 - width) / 2,
                   (area.y1 + area.y2 + 1 - AdjustmentHeight) / 2);
    ui::Elements::setText(adjustmentTitle_, title);
    ui::Elements::setText(adjustmentValue_, value);
    lv_obj_set_hidden(adjustment_, false);
    lv_obj_move_foreground(adjustment_);
    adjustmentEditor_ = editor;
    adjustmentUntil_ = now + AdjustmentDuration;
    return true;
}
void ApplicationView::dismissAdjustment() {
    if (adjustment_) lv_obj_set_hidden(adjustment_, true);
}
void ApplicationView::service(uint32_t now) {
    host_.waveform().service(now);
    // The overview follows the projection itself, so HOLD pan and zoom move it without a new frame.
    if (mode_ == MeasurementMode::Oscilloscope && !host_.overlayActive()) overview_.update(host_.waveform().model(), host_.channelView());
    if (statusRight_ != host_.statusRight()) refreshIndicators(); // Also catches states set by the screens.
    if (adjustment_ && !lv_obj_is_hidden(adjustment_)) {
        const bool covered = adjustmentEditor_ ? lv_obj_is_hidden(menu_) :
            mode_ == MeasurementMode::Oscilloscope ? !host_.traceDrawn() : host_.overlayActive();
        if (covered || int32_t(now - adjustmentUntil_) >= 0) dismissAdjustment();
    }
    // Panels that refresh themselves must not bury a message the user has yet to read.
    if (toastShowing() && lv_obj_get_index(toast_)+1!=int32_t(lv_obj_get_child_count(lv_obj_get_parent(toast_))))
        lv_obj_move_foreground(toast_);
    if (toastShowing() && int32_t(now - toastUntil_) >= 0) dismissNotice(notice_);
}
} // namespace openosc
