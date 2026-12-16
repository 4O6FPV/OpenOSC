#include "openosc/ui/components/choice_popup.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace openosc::ui {
void ChoicePopup::show(lv_obj_t *menu, int top, const PropertyList &list, unsigned row, unsigned draft, const MenuPalette &palette) {
    constexpr int RowHeight = 24, Header = 22, Inset = 4, CounterWidth = 64;
    if (row >= list.count() || list.kind(row) != PropertyKind::Choice || !list.options(row)) { hide(); return; } // Gone, changed or emptied: the navigator closes it at the next key.
    if (!box_) {
        box_ = lv_obj_create(menu);
        lv_obj_remove_style_all(box_);
        lv_obj_set_scrollable(box_, false);
        field_ = Elements::label(box_, "", 0, 2);
        counter_ = Elements::label(box_, "", 0, 2);
        lv_obj_set_style_text_align(counter_, LV_TEXT_ALIGN_RIGHT, 0);
    }
    const unsigned options = list.options(row), current = list.option(row);
    if (draft >= options) draft = 0; // The list shrank while open (the navigator clamps at the next key).
    // Keep the popup height stable by overlapping the previous page when the last page is short.
    const unsigned shown = std::min(options, Visible);
    const unsigned first = std::min(draft / Visible * Visible, options - shown);
    // Over the menu's width; a list near its bottom opens upwards as far as it needs.
    const int width = lv_obj_get_width(menu) - 2 * Inset, height = Header + int(shown) * RowHeight, room = lv_obj_get_height(menu) - 4;
    lv_obj_set_pos(box_, Inset - 1, top + height > room ? (room - height > 2 ? room - height : 2) : top);
    lv_obj_set_size(box_, width, height);
    lv_obj_set_style_bg_color(box_, lv_color_hex(palette.surface), 0);
    lv_obj_set_style_bg_opa(box_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(box_, 1, 0);
    lv_obj_set_style_border_color(box_, lv_color_hex(palette.accent), 0);
    lv_obj_set_style_radius(box_, 3, 0);
    lv_obj_set_hidden(box_, false);
    lv_obj_move_foreground(box_);
    // The field it sets, and which of its options the draft is.
    char name[48], page[16];
    list.name(row, name, sizeof name);
    const auto policy = TextPolicy::faces(Elements::font(12), Elements::font(11), true);
    const int nameWidth = width - CounterWidth - 2 * MenuRow::Padding;
    auto candidates = list.nameId(row) != TextId::Count ? TextCandidates::of(list.nameId(row)) : TextCandidates::of(name);
    if (list.nameId(row) != TextId::Count && std::strcmp(candidates.text[0], name)) candidates = TextCandidates::of(name); // A name of its own (CH1 Coupling).
    const auto fit = TextFit::choose(candidates, policy, nameWidth, Header - 4);
    TextDiagnostics::report("ChoicePopup.field", candidates, policy, fit, nameWidth, Header - 4);
    TextFit::apply(field_, fit, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(field_, nameWidth, Header - 4);
    lv_obj_set_pos(field_, MenuRow::Padding, 3);
    lv_obj_set_style_text_color(field_, lv_color_hex(palette.accent), 0);
    std::snprintf(page, sizeof page, "%u/%u", draft + 1, options);
    if (std::strcmp(lv_label_get_text(counter_), page)) lv_label_set_text(counter_, page);
    lv_obj_set_size(counter_, CounterWidth, Header - 4);
    lv_obj_set_pos(counter_, width - 2 - CounterWidth - MenuRow::Padding, 3);
    lv_obj_set_style_text_font(counter_, Elements::font(12), 0);
    lv_obj_set_style_text_color(counter_, lv_color_hex(palette.secondary), 0);
    for (unsigned i = 0; i < Visible; ++i) {
        if (i >= shown) { rows_[i].visible(false); continue; }
        char option[48];
        list.optionName(row, first + i, option, sizeof option);
        rows_[i].update(box_, Header - 2 + int(i) * RowHeight, RowHeight - 2, option, first + i == current ? "<" : "", // The option in force.
                        first + i == draft, palette, 2, width - 6);
        if (uint32_t rgb; list.optionSwatch(row, first + i, rgb)) rows_[i].nameSwatch(rgb); // Colour lists only.
    }
}
} // namespace openosc::ui
