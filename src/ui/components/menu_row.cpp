#include "openosc/ui/components/menu_row.hpp"
#include <algorithm>
#include <initializer_list>
#include <cstring>

namespace openosc::ui {
MenuRow::MenuRow(lv_obj_t *parent, int y, int height, const char *name, const char *value,
                 bool selected, const MenuPalette &palette) {
    update(parent,y,height,name,value,selected,palette);
}
MenuRow::MenuRow(lv_obj_t *parent, int y, int height, TextId name, const char *value, bool selected, const MenuPalette &palette) {
    update(parent,y,height,TextCandidates::of(name),value,selected,palette);
}
void MenuRow::update(lv_obj_t *parent, int y, int height, const TextCandidates &name, const char *value,
                     bool selected, const MenuPalette &palette, int x, int width, Trail trail) {
    ink_={palette.text,palette.accent,palette.track,palette.knob,palette.knobOn};
    if (!root_) {
        root_=lv_button_create(parent);
        lv_obj_remove_style_all(root_);
        lv_obj_set_scrollable(root_,false);
        name_=Elements::label(root_,"");
    }
    lv_obj_set_hidden(root_,false);
    // A switch or slider only while the row is drawn with one (its trail): a reused row frees the other's.
    const auto release = [](lv_obj_t *&control, bool kept) {
        if (control && !kept) { lv_obj_delete(control); control = nullptr; }
        if (control) lv_obj_set_hidden(control, true);
    };
    release(toggle_, trail.control == ToggleWidth);
    release(slider_, trail.control == SliderWidth);
    nameSwatch_.hide(); valueSwatch_.hide();
    lv_obj_set_style_pad_left(name_, 0, 0);
    height_=height; width_=width;
    lv_obj_set_pos(root_, x, y);
    lv_obj_set_size(root_, width, height);
    lv_obj_set_scrollable(root_, false);
    lv_obj_set_style_radius(root_, 2, 0);
    lv_obj_set_style_border_width(root_, Border, 0);
    lv_obj_set_style_border_color(root_, lv_color_hex(selected ? palette.accent : palette.surface), 0);
    lv_obj_set_style_bg_color(root_, lv_color_hex(selected ? palette.selection : palette.surface), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(root_, Padding, 0);
    lv_obj_set_style_pad_ver(root_, 0, 0);
    const auto *face = Elements::font(14), *smaller = Elements::font(12);
    const int content = width - 2 * Border - 2 * Padding, inner = height - 2 * Border;
    // DOTS lets tall glyphs draw above the line box. A fitting label remains whole.
    const auto line = [&](lv_obj_t *label, const TextChoice &fit, int x, int w) {
        TextFit::apply(label, fit, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(label, x, TextFit::capitalsTop(fit.font, inner));
        lv_obj_set_size(label, std::max(1, w), std::min<int>(TextHeight, lv_font_get_line_height(fit.font)));
    };
    const bool shown = value && value[0];
    valueWidth_ = shown ? TextFit::width(value, face) : 0;
    // The value column: its usual width where the value fits it, else what the value needs.
    const int needed = std::max(valueWidth_, trail.control) + (trail.valueSwatch ? ColorSwatch::Size + ColorSwatch::Gap : 0);
    const bool trailing = shown || trail.control;
    const int sample = trail.nameSwatch ? ColorSwatch::Size + ColorSwatch::Gap : 0;
    int column = !trailing ? 0 : needed <= Column ? Column : needed <= WideColumn ? WideColumn : needed;
    const auto room = [&](int c) { return content - sample - (c ? c + Gap : 0); };
    // The name: whole in IBM Plex 14 beside the usual column; else beside the narrowest column, in
    // its shorter versions, then in 12, then with an ellipsis.
    auto choice = TextFit::choose(name, TextPolicy::single(face), room(column), TextHeight);
    if (!choice.fits() && trailing) {
        column = std::min(std::max(needed, 1), std::max(1, content - sample - Gap - MinimumName));
        choice = TextFit::choose(name, TextPolicy::faces(face, smaller, true), room(column), TextHeight);
        TextDiagnostics::report("MenuRow.name", name, TextPolicy::faces(face, smaller, true), choice, room(column), TextHeight);
    } else if (!choice.fits()) {
        choice = TextFit::choose(name, TextPolicy::faces(face, smaller, true), room(column), TextHeight);
        TextDiagnostics::report("MenuRow.name", name, TextPolicy::faces(face, smaller, true), choice, room(column), TextHeight);
    }
    column_ = column;
    lv_obj_set_style_text_color(name_, lv_color_hex(palette.text), 0);
    line(name_, choice, 0, room(column) + sample);
    // The value label only once a row has a value text to show (most options of a list have none): an
    // unused one is hidden, kept for the row's next value, right after the name.
    if (!shown || trail.control) { if (value_) lv_obj_set_hidden(value_, true); return; } // A switch or slider stands there.
    if (!value_) { value_ = Elements::label(root_, ""); lv_obj_move_to_index(value_, 1); }
    lv_obj_set_hidden(value_, false);
    // The value (a setting): whole in 14, else in 12, never dotted; one the row cannot hold is reported.
    const auto valuePolicy = [&] { auto p = TextPolicy::faces(face, smaller); p.critical = true; return p; }();
    const auto valueFit = TextFit::choose(TextCandidates::of(value), valuePolicy, column, TextHeight);
    TextDiagnostics::report("MenuRow.value", TextCandidates::of(value), valuePolicy, valueFit, column, TextHeight);
    lv_obj_set_style_text_align(value_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(value_, lv_color_hex(selected ? palette.accent : palette.text), 0);
    line(value_, valueFit, content - std::max(1, column), column);
    valueWidth_ = std::min(valueFit.width, column);
}
void MenuRow::place(lv_obj_t *control, int width, int height) {
    lv_obj_set_size(control, width, height);
    lv_obj_set_pos(control, contentWidth() - width, (contentHeight() - height) / 2);
}
void MenuRow::toggle(bool checked) {
    if (value_) lv_obj_set_hidden(value_, true);
    if (!toggle_) toggle_=lv_switch_create(root_);
    auto *control=toggle_; lv_obj_set_hidden(control,false);
    place(control, ToggleWidth, 16);
    lv_obj_set_style_bg_opa(control, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(control, lv_color_hex(ink_.track), LV_PART_MAIN);
    lv_obj_set_style_radius(control, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(control, LV_OPA_COVER, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(control, lv_color_hex(ink_.accent), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_radius(control, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(control, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_bg_color(control, lv_color_hex(ink_.knob), LV_PART_KNOB);
    lv_obj_set_style_bg_color(control, lv_color_hex(ink_.knobOn), LV_PART_KNOB | LV_STATE_CHECKED);
    lv_obj_set_style_radius(control, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_anim_duration(control, 0, 0);
    if (checked) lv_obj_add_state(control, LV_STATE_CHECKED);
    else lv_obj_remove_state(control, LV_STATE_CHECKED);
}
void MenuRow::slider(unsigned value, unsigned minimum, unsigned maximum) {
    if (value_) lv_obj_set_hidden(value_, true);
    if (!slider_) slider_=lv_slider_create(root_);
    auto *control=slider_; lv_obj_set_hidden(control,false);
    place(control, SliderWidth, 5);
    lv_slider_set_range(control, minimum, maximum);
    lv_slider_set_value(control, value, LV_ANIM_OFF);
    for (auto part : {LV_PART_MAIN, LV_PART_INDICATOR, LV_PART_KNOB}) {
        lv_obj_set_style_bg_opa(control, LV_OPA_COVER, part);
        lv_obj_set_style_bg_color(control, lv_color_hex(part == LV_PART_MAIN ? ink_.track : ink_.accent), part);
        lv_obj_set_style_radius(control, LV_RADIUS_CIRCLE, part);
    }
    lv_obj_set_style_pad_all(control, 3, LV_PART_KNOB);
}
int MenuRow::contentWidth() const {
    return width_ - 2 * lv_obj_get_style_border_width(root_, LV_PART_MAIN) - lv_obj_get_style_pad_left(root_, LV_PART_MAIN) -
           lv_obj_get_style_pad_right(root_, LV_PART_MAIN);
}
int MenuRow::contentHeight() const {
    return height_ - 2 * lv_obj_get_style_border_width(root_, LV_PART_MAIN) - lv_obj_get_style_pad_top(root_, LV_PART_MAIN) -
           lv_obj_get_style_pad_bottom(root_, LV_PART_MAIN);
}
// Samples sit centred in the content box's height (where the texts' capitals are centred too), the name's at
// its left before the name, the value's Gap before the value text or the slider, whatever its length.
void MenuRow::nameSwatch(uint32_t rgb) {
    if (!root_) return;
    nameSwatch_.update(root_, 0, (contentHeight() - ColorSwatch::Size) / 2, rgb, ink_.text);
    lv_obj_set_style_pad_left(name_, ColorSwatch::Size + ColorSwatch::Gap, 0);
}
void MenuRow::valueSwatch(uint32_t rgb) {
    if (!root_) return;
    const bool slid = slider_ && !lv_obj_is_hidden(slider_);
    const int right = slid ? SliderWidth : !value_ || lv_obj_is_hidden(value_) ? 0 : valueWidth_;
    valueSwatch_.update(root_, contentWidth() - right - ColorSwatch::Gap - ColorSwatch::Size, (contentHeight() - ColorSwatch::Size) / 2, rgb, ink_.text);
}
} // namespace openosc::ui
