#include "openosc/ui/waveform.hpp"
#include "openosc/ui/components/elements.hpp"
#include "openosc/ui/scope/plugin_layer.hpp"
#include "src/core/lv_obj_event_private.h" // lv_cover_check_info_t: LVGL's cover-check protocol.
#include <algorithm>
#include <cstring>

namespace openosc {
namespace {
constexpr int NotePadding = 2, NotePlotRight = 30;
int noteTop(const plot::Options &options) {
    if (options.mode == plot::Mode::Time || options.mode == plot::Mode::SpectrumOverlay)
        return plot::PlotFrame::TriggerHeight + 1;
    return options.showsSpectrum() ? 0 : 1;
}
// MATH, the eye and a plugin's curve have texts at the top left, below the counter.
bool textsBelowCounter(const plot::Options &options) {
#if OPENOSC_PLUGINS
    if (plot::PluginLayer::running()) return true;
#endif
    return options.math != plot::Math::Off || options.mode == plot::Mode::Eye;
}
}
lv_obj_t *WaveformWidget::create(lv_obj_t *parent) {
    held_ = false;
    fadeAt_ = frozenAt_ = 0;
    pulsing_ = false; triggerMark_ = {};
    bottomInset_ = 0;
    model_.reset();
    object_ = lv_obj_create(parent);
    lv_obj_remove_style_all(object_);
    lv_obj_set_scrollable(object_, false);
    lv_obj_set_size(object_, 320, 152);
    lv_obj_add_event_cb(object_, draw, LV_EVENT_DRAW_MAIN, this);
    lv_obj_add_event_cb(object_, cover, LV_EVENT_COVER_CHECK, this);
    lv_obj_add_event_cb(object_, geometry, LV_EVENT_SIZE_CHANGED, this);
    lv_obj_add_event_cb(object_, geometry, LV_EVENT_DELETE, this);
    note_ = lv_label_create(object_);
    lv_obj_remove_style_all(note_);
    lv_obj_set_style_text_font(note_, ui::Elements::font(12), 0);
    lv_obj_set_style_bg_opa(note_, LV_OPA_70, 0);
    lv_obj_set_style_pad_hor(note_, NotePadding, 0);
    lv_obj_set_height(note_, lv_font_get_line_height(ui::Elements::font(12)));
    lv_label_set_long_mode(note_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_hidden(note_, true);
    counter_ = lv_label_create(object_);
    lv_obj_remove_style_all(counter_);
    lv_obj_set_style_text_font(counter_, ui::Elements::font(14), 0);
    lv_obj_set_style_bg_opa(counter_, LV_OPA_70, 0);
    lv_obj_set_style_pad_hor(counter_, 2, 0);
    lv_obj_set_hidden(counter_, true);
    placeLabels();
    return object_;
}
void WaveformWidget::colors(const Theme &theme) {
    palette_.background = theme.background;
    palette_.grid = theme.grid;
    palette_.channels[0] = theme.channel1;
    palette_.channels[1] = theme.channel2;
    palette_.math = theme.math;
    palette_.reference = theme.reference;
    palette_.cursor = theme.cursor;
    palette_.readout = theme.foreground; // Without an appearance: neutral texts in the theme's text colour.
    if (object_)
        lv_obj_invalidate(object_);
}
void WaveformWidget::channelView(const plot::ChannelView &view) {
    if (palette_.view == view) return;
    palette_.view = view;
    if (object_) lv_obj_invalidate(object_);
}
void WaveformWidget::roles(uint32_t trigger, uint32_t tagText, uint32_t readout) {
    if (palette_.trigger == trigger && palette_.tagText == tagText && palette_.readout == readout) return;
    palette_.trigger = trigger; palette_.tagText = tagText; palette_.readout = readout;
    if (object_) lv_obj_invalidate(object_);
}
bool WaveformWidget::configure(const plot::Options &options) {
    const bool geometryChanged = options.usesSquareGrid() != model_.options().usesSquareGrid() ||
                                 options.mode != model_.options().mode;
    if (!model_.configure(options))
        return false;
    if (geometryChanged) placeLabels();
    if (object_)
        lv_obj_invalidate(object_);
    return true;
}
#if !defined(OPENOSC_LITE)
void WaveformWidget::filters(const plot::ChannelFilters &filters) {
    if (model_.filters(filters) && object_) lv_obj_invalidate(object_);
}
#endif
void WaveformWidget::clear() {
    model_.clear();
    if (object_)
        lv_obj_invalidate(object_);
}
void WaveformWidget::held(bool value) {
#if defined(OPENOSC_LITE)
    model_.hold(value);
#else
    model_.hold(value, lv_tick_get());
#endif
    if (value && !held_) {
        frozenAt_ = lv_tick_get();
        if (model_.agePersistence(frozenAt_) && object_) lv_obj_invalidate(object_);
    }
    held_ = value;
}
void WaveformWidget::trigger(scope::Channel channel, double codes) {
    const auto channelBefore = model_.triggerChannel();
    const double levelBefore = model_.triggerLevel();
    model_.trigger(channel, codes);
    // The controller passes the level with every frame. The FFT views draw no trigger marker, so only
    // a change repaints them, and a waterfall row repaints its band alone (GitHub #571).
    const bool moved = model_.triggerChannel() != channelBefore || model_.triggerLevel() != levelBefore;
    if (object_ && (moved || !model_.options().spectrumOnly()))
        lv_obj_invalidate(object_);
}
bool WaveformWidget::cursorLines(const plot::CursorOptions &cursors) {
    if (!model_.cursorLines(cursors)) return false;
    if (object_) lv_obj_invalidate(object_);
    return true;
}
#if OPENOSC_PLUGINS
void WaveformWidget::pluginChanged() {
    if (object_) lv_obj_invalidate(object_);
}
#endif
void WaveformWidget::cursorFocus(plot::CursorLine line) {
    if (model_.cursorFocus() == line) return;
    model_.cursorFocus(line);
    if (object_) lv_obj_invalidate(object_);
}
void WaveformWidget::triggerMark(plot::TriggerMark mark) {
    if (mark == triggerMark_) return;
    triggerMark_ = mark;
    if (!object_) return;
    lv_area_t margin; // The trigger level's margin, its whole height: the marker, its pulse and badge only.
    lv_obj_get_coords(object_, &margin);
    margin.x1 = plotArea().x2 + 1;
    lv_obj_invalidate_area(object_, &margin);
}
void WaveformWidget::triggerFocus(bool focused) {
    if (!model_.triggerFocus(focused) || !object_) return;
    const lv_area_t inside = plotArea(); // The lines lie inside the plot; the margin markers stay as they are.
    lv_obj_invalidate_area(object_, &inside);
}
void WaveformWidget::triggerLimit(int limit) {
    if (!limit) pulsing_ = false;
    triggerMark({int8_t(limit > 0 ? 1 : limit < 0 ? -1 : 0), pulsing_ && triggerMark_.pulse});
}
void WaveformWidget::triggerPulse(uint32_t now) {
    pulseAt_ = now; pulsing_ = true;
    triggerMark({triggerMark_.limit, true});
}
void WaveformWidget::frontChannel(unsigned channel) {
    if (model_.frontChannel() == channel) return;
    model_.frontChannel(channel);
    if (object_) lv_obj_invalidate(object_);
}
// A label over the plot on the plot's background; empty hides it.
static bool overlayLabel(lv_obj_t *label, const char *text, uint32_t color, uint32_t background) {
    const bool changed = std::strcmp(lv_label_get_text(label), text) != 0;
    if (changed) lv_label_set_text(label, text);
    ui::Elements::textColor(label, color);
    if (!lv_color_eq(lv_obj_get_style_bg_color(label, LV_PART_MAIN), lv_color_hex(background)))
        lv_obj_set_style_bg_color(label, lv_color_hex(background), 0);
    lv_obj_set_hidden(label, !*text);
    return changed;
}
void WaveformWidget::note(const char *text, uint32_t color) {
    if (!note_) return;
    const bool wasVisible = !lv_obj_is_hidden(note_);
    if (overlayLabel(note_, text, color, palette_.background)) sizeNote();
    // Repaint a held MATH hint when the generator or zoom note takes or releases its row.
    if (wasVisible != bool(*text) && (options().showsMath() || options().showsSpectrum() ||
                                     options().mode == plot::Mode::Eye || options().cursors.time))
        lv_obj_invalidate(object_);
}
int WaveformWidget::noteRoom() const {
    const auto area = plotArea();
    const int width = object_ ? lv_area_get_width(&area) : plot::PlotFrame::PlotWidth;
    const int inset = options().showsSpectrum() ? 0 : plot::PlotFrame::Right + NotePlotRight + plot::PlotFrame::Left;
    const int counter = counter_ && !lv_obj_is_hidden(counter_)
        ? ui::Elements::textWidth(lv_label_get_text(counter_), 14) + 6 : 0;
    return std::max(0, width - inset - counter - 2 * NotePadding);
}
void WaveformWidget::sizeNote() {
    const int width = std::min(ui::Elements::textWidth(lv_label_get_text(note_)), noteRoom()) + 2 * NotePadding;
    if (lv_obj_get_style_width(note_, LV_PART_MAIN) != width) lv_obj_set_width(note_, width);
}
void WaveformWidget::counter(const char *text, uint32_t color) {
    if (!counter_) return;
    const bool wasVisible = !lv_obj_is_hidden(counter_);
    overlayLabel(counter_, text, color, palette_.background);
    // Math and eye labels move with the counter, including on a held trace.
    if (wasVisible != bool(*text) && textsBelowCounter(options())) lv_obj_invalidate(object_);
}
#if !defined(OPENOSC_LITE)
bool WaveformWidget::followSensitivity(const scope::FrameMetadata &next) {
    if (!model_.followSensitivity(next)) return false;
    if (object_) lv_obj_invalidate(object_);
    return true;
}
#endif
bool WaveformWidget::previewWindow() {
    if (!model_.previewWindow()) return false;
    if (object_) lv_obj_invalidate(object_);
    return true;
}
bool WaveformWidget::previewPositions(const scope::FrameMetadata *next, const scope::TriggerSettings *trigger) {
    if (model_.hasFrame()) {
        if (!model_.previewPositions(next, trigger)) return false;
    } else {
        const auto plot = plotArea();
        if (!model_.previewTrigger(next, trigger, lv_area_get_width(&plot), lv_area_get_height(&plot))) return false;
    }
    if (object_) lv_obj_invalidate(object_);
    return true;
}
void WaveformWidget::setFrame(const scope::FrameView &frame) {
    if (!object_)
        return;
    lv_obj_update_layout(object_);
    const auto before = model_.statistics().projections;
    const bool dirty = model_.needsFrame();
    model_.project(frame, plot::PlotFrame::plotWidth(lv_obj_get_width(object_)),
                   plot::PlotFrame::plotHeight(lv_obj_get_height(object_)),
                   held_ ? frozenAt_ : lv_tick_get(), held_ ? nullptr : cache_);
#if defined(OPENOSC_LITE)
    if (dirty || model_.needsFrame() || before != model_.statistics().projections) lv_obj_invalidate(object_);
#else
    const auto rows = model_.takeWaterfallRows();
    if (dirty || model_.needsFrame() || before != model_.statistics().projections)
        if (dirty || !invalidateRows(rows)) lv_obj_invalidate(object_);
#endif
}
#if !defined(OPENOSC_LITE)
bool WaveformWidget::invalidateRows(const plot::WaterfallHistory::Change &change) {
    if (change.whole || !change.rows) return false;
    const unsigned height = model_.waterfall().height();
    if (change.first >= height) return false;
    // The new rows and the marker below them: at most two runs, as the sweep wraps to the top.
    const auto plot = plotArea();
    unsigned first = change.first, left = std::min<unsigned>(change.rows + 1U, height);
    while (left) {
        const unsigned run = std::min(left, height - first);
        lv_area_t area{plot.x1, int32_t(plot.y1 + first), plot.x2, int32_t(plot.y1 + first + run - 1)};
        lv_obj_invalidate_area(object_, &area);
        left -= run;
        first = 0;
    }
    return true;
}
#endif
void WaveformWidget::service(uint32_t now) {
    if (pulsing_) { // Its beats: one margin repaint each, none once it ends.
        const uint32_t elapsed = now - pulseAt_;
        pulsing_ = elapsed < PulseMs;
        triggerMark({triggerMark_.limit, pulsing_ && (elapsed / PulseBeatMs) % 2 == 0});
    }
    const auto &options = model_.options();
    const bool finiteTrail = options.persistenceMs && options.persistenceMs != plot::InfinitePersistence;
#if defined(OPENOSC_LITE)
    if (!object_ || held_ || !finiteTrail || !model_.hasFrame())
#else
    const bool fadingEye = options.mode == plot::Mode::Eye && options.eye().history; // Its own half-life (EyeOptions::history).
    if (!object_ || held_ || (!finiteTrail && !options.hasDensityDuration() && !fadingEye) || !model_.hasFrame())
#endif
        return;
    if (uint32_t(now - fadeAt_) < 50)
        return;
    fadeAt_ = now;
    if (model_.agePersistence(now) && lv_obj_is_visible(object_)) lv_obj_invalidate(object_);
}
#if !defined(OPENOSC_LITE)
bool WaveformWidget::captureReference(unsigned channel) {
    if (!model_.captureReference(channel))
        return false;
    if (object_)
        lv_obj_invalidate(object_);
    return true;
}
void WaveformWidget::clearReference() {
    model_.clearReference();
    if (object_)
        lv_obj_invalidate(object_);
}
#endif
void WaveformWidget::clearHistory() {
    model_.clearHistory();
    if (object_)
        lv_obj_invalidate(object_);
}
void WaveformWidget::bottomInset(uint8_t height) {
    if (bottomInset_ == height) return;
    bottomInset_ = height;
    if (object_) lv_obj_invalidate(object_);
}
lv_area_t WaveformWidget::plotArea() const {
    lv_area_t area{};
    if (object_) lv_obj_get_coords(object_, &area);
    return plot::Painter::plotArea(area, model_.options());
}
void WaveformWidget::placeLabels() {
    if (!object_ || !note_ || !counter_) return;
    lv_area_t frame;
    lv_obj_get_coords(object_, &frame);
    const auto area = plot::Painter::plotArea(frame, model_.options());
    const int left = area.x1 - frame.x1 + 1, top = area.y1 - frame.y1 + 1;
    sizeNote();
    const int right = options().showsSpectrum() ? 0 : NotePlotRight;
    lv_obj_align(note_, LV_ALIGN_TOP_RIGHT, area.x2 - frame.x2 - right, top - 1 + noteTop(options()));
    lv_obj_align(counter_, LV_ALIGN_TOP_LEFT, left, top);
}
void WaveformWidget::draw(lv_event_t *event) {
    auto &self = *static_cast<WaveformWidget *>(lv_event_get_user_data(event));
    lv_area_t area;
    lv_obj_get_coords(self.object_, &area);
    int counterHeight = 0;
    if (textsBelowCounter(self.options()) && self.counter_ && !lv_obj_is_hidden(self.counter_))
        counterHeight = lv_obj_get_height(self.counter_);
    const int noteHeight = self.note_ && !lv_obj_is_hidden(self.note_) ? noteTop(self.options()) + lv_obj_get_height(self.note_) : 0;
    plot::Painter(lv_event_get_layer(event), area, self.model_, self.palette_, self.inlineScales_, self.triggerMark_,
                  counterHeight, noteHeight, self.bottomInset_).draw();
}
void WaveformWidget::cover(lv_event_t *event) {
    auto *info = static_cast<lv_cover_check_info_t *>(lv_event_get_param(event));
    auto *object = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
    if (!info || !object || info->res == LV_COVER_RES_MASKED) return; // A mask found before stays.
    lv_area_t frame;
    lv_obj_get_coords(object, &frame);
    const lv_area_t &a = *info->area;
    const bool inside = a.x1 >= frame.x1 && a.y1 >= frame.y1 && a.x2 <= frame.x2 && a.y2 <= frame.y2;
    const bool plain = lv_obj_get_style_opa(object, LV_PART_MAIN) >= LV_OPA_MAX && lv_obj_get_style_radius(object, LV_PART_MAIN) == 0 &&
                       lv_obj_get_style_transform_width(object, LV_PART_MAIN) == 0 && lv_obj_get_style_transform_height(object, LV_PART_MAIN) == 0 &&
                       lv_obj_get_style_transform_scale_x(object, LV_PART_MAIN) == LV_SCALE_NONE &&
                       lv_obj_get_style_transform_scale_y(object, LV_PART_MAIN) == LV_SCALE_NONE &&
                       lv_obj_get_style_transform_rotation(object, LV_PART_MAIN) == 0 &&
                       lv_obj_get_style_blend_mode(object, LV_PART_MAIN) == LV_BLEND_MODE_NORMAL;
    if (inside && plain) info->res = LV_COVER_RES_COVER; // Else LVGL's own (not covered: no background).
}
void WaveformWidget::geometry(lv_event_t *event) {
    auto &self = *static_cast<WaveformWidget *>(lv_event_get_user_data(event));
    if (lv_event_get_code(event) == LV_EVENT_DELETE)
        self.object_ = self.note_ = self.counter_ = nullptr;
    else {
        self.model_.clear();
        self.placeLabels();
        lv_obj_invalidate(self.object_);
    }
}
} // namespace openosc
