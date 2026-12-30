#include "openosc/ui/components/meter_bar.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/format/meter.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace openosc::ui {
void MeterBar::draw(lv_event_t *event) {
    auto &self = *static_cast<MeterBar *>(lv_event_get_user_data(event));
    auto *layer = lv_event_get_layer(event);
    lv_area_t area;
    lv_obj_get_coords(self.bar_, &area);
    const auto segmentsBottom = lv_coord_t(area.y1 + SegmentHeight - 1); // The protrusion below: area.y2.
    lv_draw_rect_dsc_t on, off;
    lv_draw_rect_dsc_init(&on); lv_draw_rect_dsc_init(&off);
    on.bg_color = lv_color_hex(self.color_); off.bg_color = lv_color_hex(self.off_);
    const auto &scale = self.scale_;
    const int count = segmentCount(scale);
    int left = area.x1;
    for (int i = 0; i < count; ++i) {
        const int next = area.x1 + boundary(i + 1, count);
        const lv_area_t segment = {lv_coord_t(left), area.y1, lv_coord_t(next - 2), segmentsBottom};
        lv_draw_rect(layer, i < self.lit_ ? &on : &off, &segment);
        left = next;
    }
    // GitHub #139: each number's notch, a cut through a lit segment, the numbers' colour elsewhere; the
    // two ends always in the numbers' colour (the bar's end caps). Below the segments every notch
    // protrudes in the numbers' colour, whatever the fill.
    lv_draw_rect_dsc_t cut, mark;
    lv_draw_rect_dsc_init(&cut); lv_draw_rect_dsc_init(&mark);
    cut.bg_color = lv_color_hex(self.face_); mark.bg_color = lv_color_hex(self.muted_);
    const int ticks = scale.ticks();
    for (int i = 0; i <= ticks; ++i) {
        const bool half = scale.halfTick(i);
        if (i % scale.major && !half && i != ticks) continue;
        const int x = tickX(i, scale) - BarX;
        const auto top = lv_coord_t(area.y1 + (half ? SegmentHeight / 2 : 0));
        const int first = x - (i == ticks), last = x + (i == 0); // Widen the end marks inward.
        for (int column = first; column <= last; ++column) {
            const bool lit = !aligned(scale) && first == last &&
                             column % FixedPitch != FixedPitch - 1 && column / FixedPitch < self.lit_;
            const auto x1 = lv_coord_t(area.x1 + column);
            const lv_area_t notch = {x1, top, x1, segmentsBottom}, protrusion = {x1, lv_coord_t(segmentsBottom + 1), x1, area.y2};
            lv_draw_rect(layer, lit ? &cut : &mark, &notch);
            lv_draw_rect(layer, &mark, &protrusion);
        }
    }
}
void MeterBar::create(lv_obj_t *parent) {
    initialized_ = false; lit_ = 0;
    sign_ = Elements::label(parent, "", BarX - SignWidth, 63);
    lv_obj_set_size(sign_, SignWidth, 14);
    lv_obj_set_overflow_visible(parent, true); // The minus left of the block.
    bar_ = lv_obj_create(parent);
    lv_obj_remove_style_all(bar_);
    lv_obj_set_pos(bar_, BarX, 65);
    lv_obj_set_size(bar_, Width, Height);
    lv_obj_set_scrollable(bar_, false);
    lv_obj_add_event_cb(bar_, draw, LV_EVENT_DRAW_MAIN, this);
    for (auto *&label : ticks_) {
        label = Elements::label(parent, "", 0, 75);
        lv_obj_set_size(label, 1, 13); // Its width and place: scale().
    }
    state_ = Elements::label(parent, tr(TextId::NoData), StateX, 75);
    lv_obj_set_size(state_, StateWidth, 13);
    visible_ = true; status_ = DataStatus::NoData;
    decimals_ = 255; unit_[0] = 0;
    scale(dmm::BoardScale, 255, "");
    lv_obj_set_style_text_align(state_, LV_TEXT_ALIGN_CENTER, 0);
    palette({face_, 0, muted_, 0, off_, 0, overload_});
}
void MeterBar::palette(const MeterPalette &palette) {
    const bool repaint = palette.line != off_ || palette.alert != overload_ || palette.muted != muted_ ||
                         palette.background != face_; // The notches' colours too.
    off_ = palette.line; overload_ = palette.alert; muted_ = palette.muted; face_ = palette.background;
    Elements::textColor(sign_, muted_);
    for (auto *tick : ticks_) Elements::textColor(tick, muted_);
    Elements::textColor(state_, MeterText::alert(status_) ? overload_ : muted_);
    if (repaint) { initialized_ = false; lv_obj_invalidate(bar_); } // The OL colour is in color_.
}
void MeterBar::top(int y) {
    lv_obj_set_y(sign_, y);
    lv_obj_set_y(bar_, y + 2);
    lv_obj_set_y(state_, y + 12);
    for (auto *tick : ticks_) lv_obj_set_y(tick, y + 12);
}
void MeterBar::visible(bool value) {
    for (auto *object : {bar_, state_, sign_}) lv_obj_set_hidden(object, !value);
    visible_ = value;
    showTicks();
}
void MeterBar::scale(dmm::CountScale counts, unsigned decimals, const char *unit) {
    const bool known = decimals <= 6;
    if (counts != scale_) lv_obj_invalidate(bar_); // Its notches move with it.
    scale_ = counts; decimals_ = uint8_t(known ? decimals : 255);
    std::snprintf(unit_, sizeof unit_, "%s", known ? unit : "");
    label();
}
void MeterBar::unit(bool shown) {
    if (shown == unitShown_) return;
    unitShown_ = shown;
    if (bar_) label();
}
void MeterBar::label() {
    const auto &counts = scale_;
    const bool known = decimals_ <= 6;
    const int labels = counts.labels(), last = labels - 1;
    const int stateLeft = StateX, stateRight = StateX + StateWidth; // The caption's box, as before.
    const bool labelledEnd = counts.labelledEnd();
    int right = labelledEnd ? BarX + Width : RowWidth;
    for (int i = last; i >= 0; --i) {
        char text[24];
        const int tick = counts.labelTick(i);
        const int x = tickX(tick, counts);
        MeterText::scaleNumber(counts.tickValue(tick), known ? decimals_ : 3, text, sizeof text);
        unsigned font = 12;
        int digits = Elements::textWidth(text), width = digits;
        if (i == last && unitShown_ && *unit_) {
            const size_t length = std::strlen(text);
            std::snprintf(text + length, sizeof text - length, " %s", unit_);
            width = Elements::textWidth(text);
            // On a partial last division keep the digits on their notch even for "600 mA".
            if (!labelledEnd && x - (digits - 1) / 2 + width > right) {
                font = 11;
                width = Elements::textWidth(text, font);
                text[length] = 0;
                digits = Elements::textWidth(text, font);
                text[length] = ' ';
            }
        }
        const int ideal = i == last && labelledEnd ? x + 1 - width : i ? x - (digits - 1) / 2 : x;
        const int left = std::min(ideal, right - width);
        auto *number = ticks_[i];
        if (lv_obj_get_style_text_font(number, LV_PART_MAIN) != Elements::font(font)) {
            lv_obj_set_style_text_font(number, Elements::font(font), 0);
            lv_obj_set_style_pad_top(number, font == 11 ? 1 : 0, 0);
        }
        Elements::setText(number, text);
        lv_obj_set_width(number, width);
        lv_obj_set_x(number, left);
        covered_[i] = left < stateRight && left + width > stateLeft;
        right = left - LabelGap;
    }
    showTicks();
}
void MeterBar::showTicks() {
    const bool caption = status_ != DataStatus::Ok;
    for (int i = 0; i < dmm::MaxScaleLabels; ++i)
        lv_obj_set_hidden(ticks_[i], !visible_ || i >= scale_.labels() || (caption && covered_[i]));
}
#if defined(OPENOSC_LITE)
void MeterBar::update(const dmm::Result &result, DataStatus health, uint32_t accent, const dmm::RelativeReading *relative) {
    const auto value = dmm::BarReading::from(result, health, relative);
#else
void MeterBar::update(const dmm::Result &result, DataStatus health, uint32_t accent,
                      const dmm::RelativeReading *relative, dmm::TemperatureAxis *axis, const dmm::CurrentLoopSettings *currentLoop) {
    const auto value = dmm::BarReading::from(result,health,relative,axis,currentLoop);
#endif
    const bool over = value.status == DataStatus::Overload;
    const auto color = over ? overload_ : value.status == DataStatus::Ok ? accent : 0x64748b;
    const int magnitude = std::abs(value.counts);
    const int full = value.scale.fullScale;
    const int count = segmentCount(value.scale);
    const int lit = over ? count : std::min(count, (magnitude * count + full - 1) / full);
    // The numbers follow the range: a scale, decimals or unit of their own (the same counts at 2.5 V
    // and 25 V differ by their decimals); unknown decimals keep the range's numbers on the same scale.
    const unsigned decimals = value.decimals(result);
    const char *unit = MeterText::unit(value.unit(result));
    if (decimals <= 6 ? value.scale != scale_ || decimals != decimals_ || std::strcmp(unit, unit_) : value.scale != scale_)
        scale(value.scale, decimals, unit);
    const bool negative = value.counts < 0;
    if (initialized_ && lit == lit_ && negative == negative_ && status_ == value.status && color_ == color) return;
    const bool repaint = !initialized_ || lit != lit_ || color_ != color;
    if (!initialized_ || negative != negative_) lv_label_set_text(sign_, negative ? "-" : "");
    const bool statusChanged = !initialized_ || status_ != value.status;
    if (statusChanged) {
        lv_label_set_text(state_, MeterText::caption(value.status));
        Elements::textColor(state_, MeterText::alert(value.status) ? overload_ : muted_);
    }
    initialized_ = true; lit_ = lit; negative_ = negative; status_ = value.status; color_ = color;
    if (statusChanged) showTicks();
    if (repaint) lv_obj_invalidate(bar_);
}
}
