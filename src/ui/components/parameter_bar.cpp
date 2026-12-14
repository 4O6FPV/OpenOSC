#include "openosc/ui/components/parameter_bar.hpp"
#include "openosc/ui/components/tabler_pen.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/settings/color_value.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace openosc::ui {
namespace {
// LVGL invalidates on every style write, equal or not: only a colour that differs is written, so a
// context or selection that did not change draws nothing.
void textColor(lv_obj_t *object, uint32_t color) {
    if (!lv_color_eq(lv_obj_get_style_text_color(object, LV_PART_MAIN), lv_color_hex(color)))
        lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
}
void fillColor(lv_obj_t *object, uint32_t color) {
    if (!lv_color_eq(lv_obj_get_style_bg_color(object, LV_PART_MAIN), lv_color_hex(color)))
        lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
}
void frameColor(lv_obj_t *object, uint32_t color) {
    if (!lv_color_eq(lv_obj_get_style_border_color(object, LV_PART_MAIN), lv_color_hex(color)))
        lv_obj_set_style_border_color(object, lv_color_hex(color), 0);
}
void frame(lv_obj_t *object, int width) {
    if (lv_obj_get_style_border_width(object, LV_PART_MAIN) != width) lv_obj_set_style_border_width(object, width, 0);
}
void underline(lv_obj_t *object, bool on) {
    const auto decor = on ? LV_TEXT_DECOR_UNDERLINE : LV_TEXT_DECOR_NONE;
    if (lv_obj_get_style_text_decor(object, LV_PART_MAIN) != decor) lv_obj_set_style_text_decor(object, decor, 0);
}
float luminance(uint32_t rgb) {
    const float r = float(rgb >> 16 & 0xff) / 255, g = float(rgb >> 8 & 0xff) / 255, b = float(rgb & 0xff) / 255;
    return .2126f * r * r + .7152f * g * g + .0722f * b * b; // sRGB decoded as gamma 2: no powf for a guard.
}
} // namespace
float ParameterBar::contrast(uint32_t a, uint32_t b) {
    const float la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + .05f) / (std::min(la, lb) + .05f);
}
uint32_t ParameterBar::ink(uint32_t fill) {
    return contrast(ColorContrast::Dark, fill) >= contrast(ColorContrast::Light, fill) ? ColorContrast::Dark : ColorContrast::Light;
}
uint32_t ParameterBar::readable(uint32_t color, uint32_t fill) {
    return contrast(color, fill) >= MinimumContrast ? color : ink(fill);
}
uint32_t ParameterBar::faded(uint32_t ink, uint32_t fill) {
    return lv_color_to_u32(lv_color_mix(lv_color_hex(ink), lv_color_hex(fill), 150)) & 0xffffff; // ~60 % ink.
}
lv_obj_t *ParameterBar::create(lv_obj_t *parent) {
    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_set_scrollable(root_, false);
    selected_ = screenSelected_ = Count;
    context_ = false;
    for (unsigned i = 0; i < Count; ++i) {
        screen_[i] = {}; live_[i] = true; shownIds_[i][0] = shownIds_[i][1] = TextId::Count;
        for (auto *&child : hidden_[i]) child = nullptr;
        signs_[i] = nullptr; signKinds_[i] = SoftSign::None; // Deleted with the cards of an earlier create().
    }
    for (unsigned i = 0; i < Count; ++i) {
        cards_[i] = lv_obj_create(root_);
        lv_obj_remove_style_all(cards_[i]);
        lv_obj_set_scrollable(cards_[i], false);
        lv_obj_set_style_bg_opa(cards_[i], LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(cards_[i], 0, 0);
        lv_obj_set_style_radius(cards_[i], Radius, 0);
        titles_[i] = Elements::label(cards_[i], "");
        values_[i] = Elements::label(cards_[i], "");
        lv_obj_set_style_text_font(titles_[i], Elements::font(12), 0);
        lv_obj_set_style_text_font(values_[i], Elements::font(12), 0);
    }
    titleFace_ = valueFace_ = Elements::font(12);
    for (auto &t : tints_) t = Tint::Highlight;
    bottom_ = false;
    // On the bottom edge the cards reach Radius past the bar, so their lower corners fall outside
    // the screen (the host's 320x240 clips them): square at the edge, round at the top.
    lv_obj_set_overflow_visible(root_, true);
    lv_obj_add_event_cb(root_, resized, LV_EVENT_SIZE_CHANGED, this);
    lv_obj_set_size(root_, 304, 32);
    return root_;
}
void ParameterBar::arrange() {
    const int width = lv_obj_get_width(root_), height = lv_obj_get_height(root_);
    const int gap = width >= 80 ? 4 : 0;
    const int available = std::max<int>(4, width - 3 * gap);
    for (unsigned i = 0; i < Count; ++i) { // Equal zones: one per key under the screen.
        const int x = int(i) * available / int(Count) + int(i) * gap;
        const int w = (int(i) + 1) * available / int(Count) - int(i) * available / int(Count);
        widths_[i] = w;
        lv_obj_set_pos(cards_[i], x, 0);
        lv_obj_set_size(cards_[i], w, height + (bottom_ ? Radius : 0));
        lv_obj_set_pos(titles_[i], 4, 1);
        lv_obj_set_size(titles_[i], std::max(1, w - 8), 14);
        const int line = lv_font_get_line_height(valueFace_); // The set face's: a smaller one chosen by fit() moves nothing.
        const int top = height >= line + 17 ? 16 : height >= line + 15 ? 15 : 1;
        lv_obj_set_hidden(titles_[i], top == 1);
        lv_obj_set_pos(values_[i], 4, top);
        heights_[i] = std::max(1, std::min(line, height - top));
        lv_obj_set_size(values_[i], std::max(1, w - 8), heights_[i]);
        fit(i);
    }
}
void ParameterBar::fit(unsigned i) {
    for (unsigned part = 0; part < 2; ++part) {
        auto *label = part ? values_[i] : titles_[i];
        const auto *nominal = part ? valueFace_ : titleFace_;
        const TextId id = shownIds_[i][part];
        char text[ValueBytes];
        if (id == TextId::Count) utf8::copy(text, sizeof text, lv_label_get_text(label)); // A run-time text: as set.
        const auto candidates = id != TextId::Count ? TextCandidates::of(id) : TextCandidates::of(text);
        // The DMM's Card text font (the user's choice) or another theme size: that face, and IBM Plex 12
        // then the condensed 11 only for a text it cannot show whole.
        const bool fixed = customFont_ || (nominal != Elements::font(12) && nominal != Elements::font(11));
        const bool condensed = part && !context_ && screen_[i].condensed;
        auto policy = fixed ? TextPolicy::faces(nominal, Elements::font(12), !part)
                    : condensed ? TextPolicy::single(Elements::font(11)) : TextPolicy::faces(Elements::font(12), Elements::font(11), !part);
        if (fixed && policy.fonts[policy.fontCount - 1] != Elements::font(11)) policy.fonts[policy.fontCount++] = Elements::font(11);
        policy.critical = part != 0; // A value (a setting, a reading) is never cut; a title may end in an ellipsis.
        const int width = widths_[i] - 8, height = part ? heights_[i] : 14;
        if (widths_[i] <= 8) { // Not arranged yet: the text alone; arrange() fits it in its card.
            TextFit::apply(label, {candidates.text[0], nominal});
            if (lv_obj_get_style_pad_top(label, LV_PART_MAIN)) lv_obj_set_style_pad_top(label, 0, 0);
            continue;
        }
        const auto choice = TextFit::choose(candidates, policy, width, height); // The label as arranged: a shorter one takes a smaller face.
        TextDiagnostics::report(part ? "ParameterBar.value" : "ParameterBar.title", candidates, policy, choice, width, height);
        TextFit::apply(label, choice);
        // Align the ink inside the existing box so a fallback face stays within the card.
        const auto *face = choice.font ? choice.font : nominal;
        const int drop = (nominal->line_height - nominal->base_line) - (face->line_height - face->base_line);
        const int padding = std::clamp(drop, 0, std::max(0, height - int(face->line_height)));
        if (lv_obj_get_style_pad_top(label, LV_PART_MAIN) != padding) lv_obj_set_style_pad_top(label, padding, 0);
    }
}
void ParameterBar::resized(lv_event_t *event) {
    static_cast<ParameterBar *>(lv_event_get_user_data(event))->arrange();
}
void ParameterBar::palette(const Theme &theme, const ElementStyle &style) {
    palette(theme, style, {theme.panel, theme.grid, theme.muted});
}
void ParameterBar::palette(const Theme &theme, const ElementStyle &style, Surface surface) {
    background_ = surface.panel;
    border_ = surface.grid;
    foreground_ = theme.foreground;
    highlight_ = style.color;
    muted_ = surface.muted;
    channels_[0] = theme.channel1; channels_[1] = theme.channel2;
    neutral_ = theme.foreground;
    math_ = theme.math;
    selectedText_ = customFont_ = false;
    titleFace_ = Elements::font(12);
    valueFace_ = Elements::font(style.font);
    if (screenSelected_ >= Count) screenSelected_ = 0;
    if (!context_) selected_ = screenSelected_;
    for (unsigned i = 0; i < Count; ++i) {
        lv_obj_set_style_text_font(values_[i], Elements::font(style.font), 0);
        lv_obj_set_style_text_font(titles_[i], Elements::font(12), 0);
    }
    paint();
    arrange();
}
void ParameterBar::text(const lv_font_t *font, uint32_t color, bool selected) {
    foreground_ = color;
    selectedText_ = selected;
    customFont_ = true;
    titleFace_ = valueFace_ = font;
    for (unsigned i = 0; i < Count; ++i) {
        if (lv_obj_get_style_text_font(values_[i], LV_PART_MAIN) != font) lv_obj_set_style_text_font(values_[i], font, 0);
        if (lv_obj_get_style_text_font(titles_[i], LV_PART_MAIN) != font) lv_obj_set_style_text_font(titles_[i], font, 0);
    }
    paint();
    arrange();
}
uint32_t ParameterBar::accent(unsigned index) const {
    switch (context_ ? Tint::Highlight : tints_[index]) {
    case Tint::Channel1: return channels_[0];
    case Tint::Channel2: return channels_[1];
    case Tint::Neutral: return neutral_;
    case Tint::Math: return math_;
    default: return highlight_;
    }
}
// The layer on show. A live card is filled: the selected one with its accent, its texts in the ink
// that contrasts with it (an explicit Card text colour where it stays readable there), a marked
// title underlined; the others with the grid colour, the value in the text colour, the title muted
// or, marked, in the highlight. An inert key: the panel inside the grid frame, its texts muted.
// Only what changed is written: an unchanged state redraws nothing. A context in a menu's colours
// takes the same rules with the menu's surface, frame, selection fill, texts and accent.
void ParameterBar::paint() {
    const bool menu = context_ && menuColors_;
    const uint32_t background = menu ? menu_.surface : background_, liveFill = menu ? menu_.selection : border_,
                   edge = menu ? menu_.frame : border_, foreground = menu ? menu_.text : foreground_, muted = menu ? menu_.secondary : muted_;
    for (unsigned i = 0; i < Count; ++i) {
        const bool live = live_[i], selected = accented(i), marked = !context_ && screen_[i].marked;
        const uint32_t fill = !live ? background : selected ? (menu ? menu_.accent : accent(i)) : liveFill;
        fills_[i] = fill;
        fillColor(cards_[i], fill);
        frameColor(cards_[i], edge);
        frame(cards_[i], live ? 0 : 1);
        const uint32_t on = ink(fill);
        textColor(values_[i], !live ? readable(muted, fill)
                        : selected ? (!menu && selectedText_ && contrast(foreground, fill) >= MinimumContrast ? foreground : on)
                        : readable(foreground, fill));
        textColor(titles_[i], !live ? readable(muted, fill) : selected ? on : readable(marked ? highlight_ : muted, fill));
        underline(titles_[i], selected && marked);
    }
}
void ParameterBar::tint(unsigned index, Tint tint) {
    if (index >= Count || tints_[index] == tint) return;
    tints_[index] = tint;
    if (!context_ && index == selected_) paint();
}
void ParameterBar::untinted() {
    for (unsigned i = 0; i < Count; ++i) tint(i, Tint::Highlight);
}
void ParameterBar::edge(bool bottom) {
    if (bottom == bottom_) return;
    bottom_ = bottom;
    if (root_) arrange();
}
void ParameterBar::select(unsigned index) {
    screenSelected_ = index;
    if (context_ || selected_ == index) return;
    selected_ = index;
    paint();
}
void ParameterBar::show(unsigned index, TextRef title, TextRef value) {
    // Unchanged texts (the same TextIds, or the same run-time text on the label) are not fitted again.
    const bool titleSame = title.localized() ? shownIds_[index][0] == title.id
                                             : shownIds_[index][0] == TextId::Count && !std::strcmp(lv_label_get_text(titles_[index]), title.raw);
    const bool valueSame = value.localized() ? shownIds_[index][1] == value.id
                                             : shownIds_[index][1] == TextId::Count && !std::strcmp(lv_label_get_text(values_[index]), value.raw);
    if (titleSame && valueSame) return;
    shownIds_[index][0] = title.id;
    shownIds_[index][1] = value.id;
    if (!title.localized()) lv_label_set_text(titles_[index], title.raw);
    if (!value.localized()) lv_label_set_text(values_[index], value.raw);
    fit(index);
}
void ParameterBar::item(unsigned index, TextRef title, TextRef value, bool marked, bool condensed) {
    if (index >= Count) return;
    auto &card = screen_[index];
    card.titleId = title.id;
    card.valueId = value.id;
    utf8::copy(card.title, sizeof card.title, title.localized() ? "" : title.raw);
    utf8::copy(card.value, sizeof card.value, value.localized() ? "" : value.raw);
    const bool remark = card.marked != marked, refit = card.condensed != condensed;
    card.marked = marked; card.condensed = condensed;
    if (context_) return; // Kept for release().
    show(index, card.titleText(), card.valueText());
    if (refit) fit(index);
    if (remark) paint();
}
void ParameterBar::decorations(bool visible) {
    for (unsigned i = 0; i < Count; ++i) {
        if (!visible) {
            unsigned n = 0;
            for (uint32_t c = 0; c < lv_obj_get_child_count(cards_[i]) && n < Decorations; ++c) {
                auto *child = lv_obj_get_child(cards_[i], int32_t(c));
                if (child == titles_[i] || child == values_[i] || child == signs_[i] || lv_obj_is_hidden(child)) continue;
                lv_obj_set_hidden(child, true);
                hidden_[i][n++] = child;
            }
        } else {
            for (auto *&child : hidden_[i]) { if (child) lv_obj_set_hidden(child, false); child = nullptr; }
        }
    }
}
void ParameterBar::decorate(lv_obj_t *child, bool visible) {
    if (!child) return;
    for (unsigned i = 0; i < Count; ++i) {
        if (lv_obj_get_parent(child) != cards_[i]) continue;
        unsigned free = Decorations;
        for (unsigned n = 0; n < Decorations; ++n) {
            if (hidden_[i][n] == child) { if (!visible) hidden_[i][n] = nullptr; lv_obj_set_hidden(child, true); return; }
            if (!hidden_[i][n] && free == Decorations) free = n;
        }
        if (context_ && visible && free < Decorations) { hidden_[i][free] = child; lv_obj_set_hidden(child, true); return; } // At release().
    }
    if (lv_obj_is_hidden(child) == visible) lv_obj_set_hidden(child, !visible);
}
void ParameterBar::context(const SoftKeys &keys, const MenuPalette *menu) {
    if (!context_) decorations(false);
    context_ = true;
    menuColors_ = menu != nullptr;
    if (menu) menu_ = *menu;
    for (unsigned i = 0; i < Count; ++i) {
        live_[i] = keys.keys[i].live;
        sign(i, keys.keys[i].sign);
        show(i, keys.keys[i].title, keys.keys[i].value);
        if (screen_[i].condensed) fit(i);
    }
    selected_ = keys.selected < Count && keys.keys[keys.selected].live ? keys.selected : Count;
    paint();
}
void ParameterBar::release() {
    if (!context_) return;
    context_ = false;
    for (unsigned i = 0; i < Count; ++i) {
        live_[i] = true;
        sign(i, SoftSign::None);
        show(i, screen_[i].titleText(), screen_[i].valueText());
        if (screen_[i].condensed) fit(i); // The same text as the context's keeps its face otherwise.
    }
    decorations(true);
    selected_ = screenSelected_;
    paint();
}
void ParameterBar::sign(unsigned index, SoftSign sign) {
    if (sign == signKinds_[index] && (sign == SoftSign::None || signs_[index])) return;
    signKinds_[index] = sign;
    if (sign != SoftSign::None && !signs_[index]) {
        auto *object = signs_[index] = lv_obj_create(cards_[index]);
        lv_obj_remove_style_all(object);
        lv_obj_set_scrollable(object, false);
        lv_obj_set_pos(object, 0, 1);
        lv_obj_set_size(object, lv_pct(100), SignHeight + 1);
        lv_obj_add_event_cb(object, drawSign, LV_EVENT_DRAW_MAIN, this);
    }
    if (!signs_[index]) return;
    lv_obj_set_hidden(signs_[index], sign == SoftSign::None);
    lv_obj_invalidate(signs_[index]);
}
// Centred on the title line in the title's colour as paint() set it (muted, accented or the menu's).
void ParameterBar::drawSign(lv_event_t *event) {
    auto &self = *static_cast<ParameterBar *>(lv_event_get_user_data(event));
    auto *object = static_cast<lv_obj_t *>(lv_event_get_current_target(event));
    unsigned index = 0;
    while (index < Count && self.signs_[index] != object) ++index;
    if (index == Count || self.signKinds_[index] != SoftSign::Language) return;
    lv_area_t area;
    lv_obj_get_coords(object, &area);
    const lv_color_t color = lv_obj_get_style_text_color(self.titles_[index], LV_PART_MAIN);
    const TablerPen pen{lv_event_get_layer(event), float((area.x1 + area.x2 + 1 - SignHeight) / 2), float(area.y1), SignHeight / 24.f, color};
    pen.globe();
}
} // namespace openosc::ui
