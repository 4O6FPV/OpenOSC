#include "openosc/ui/components/meter_reading.hpp"
#include "openosc/i18n/utf8.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/ui/components/plugin_face.hpp"
#include "openosc/ui/components/tube_digits.hpp"
#endif
#include "openosc/ui/format/meter.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace openosc::ui {
namespace {
// LVGL's own measure: UTF-8 aware (µ, Ω are two bytes, one glyph each).
int width(const lv_font_t *font, const char *text) {
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}
bool covers(const lv_font_t *font, const char *text) {
    for (const char *p = text; *p;) {
        unsigned bytes = 0;
        const uint32_t code = utf8::decode(p, bytes);
        p += bytes;
        if (code == '\n') continue;
        lv_font_glyph_dsc_t glyph;
        if (!lv_font_get_glyph_dsc(font, &glyph, code, 0) || !glyph.resolved_font) return false;
    }
    return true;
}
void longMode(lv_obj_t *label, lv_label_long_mode_t mode) {
    if (lv_label_get_long_mode(label) != mode) lv_label_set_long_mode(label, mode);
}
int sign(const lv_font_t *font, const char *magnitude) { return lv_font_get_glyph_width(font, '-', uint8_t(*magnitude)); }
#if !defined(OPENOSC_LITE)
// The font of the signs, which has the marks and the glow: `font`, or the user's face under a plugin's digits.
const lv_font_t *signFont(const lv_font_t *font) {
#if OPENOSC_PLUGINS
    return PluginFace::signs(font);
#else
    return font;
#endif
}
#endif
const char *magnitude(const char *text) { return MeterReading::negative(text) ? text + 1 : text; }
} // namespace
bool MeterReading::fits(const char *text, int available, const lv_font_t *font) {
    const char *digits = magnitude(text);
    return sign(font, digits) + width(font, digits) <= available;
}
const lv_font_t *MeterReading::font(const char *text, int available, const ReadingFonts &fonts, bool reserveSign) {
    for (unsigned i = 0; i < fonts.count; ++i) {
        const auto *face = fonts.fonts[i];
        if (!covers(face, text)) continue;
        if (reserveSign ? fits(text, available, face) : width(face, text) <= available) return face;
    }
    return fonts.fonts[fonts.count - 1];
}
bool MeterReading::show(lv_obj_t *label, const char *text, const lv_font_t *font, bool reserveSign, char mark) {
    if (lv_obj_get_style_text_font(label, LV_PART_MAIN) != font) lv_obj_set_style_text_font(label, font, 0);
#if defined(OPENOSC_LITE)
    const int padding = reserveSign && !negative(text) ? sign(font, text) : 0;
#else
    // A glow leaves the text's box, where Elements' clipped labels end. The box is as wide as the text, so
    // the wrapping mode, which does not clip its sides, keeps one line.
    longMode(label, TubeDigits::glows(signFont(font)) ? LV_LABEL_LONG_MODE_WRAP : LV_LABEL_LONG_MODE_CLIP);
    char marked[32];
    const bool column = reserveSign && !negative(text);
    if (column && mark && *text >= '0' && *text <= '9' && TubeDigits::hasMarks(signFont(font)) && std::strlen(text) + 1 < sizeof marked) {
        std::snprintf(marked, sizeof marked, "%c%s", mark, text); // As wide as the minus: the digits stay in place.
        text = marked;
    }
    const int padding = column && text != marked ? sign(font, text) : 0;
#endif
    if (lv_obj_get_style_pad_left(label, LV_PART_MAIN) != padding) lv_obj_set_style_pad_left(label, padding, 0);
    if (!std::strcmp(lv_label_get_text(label), text)) return false;
    lv_label_set_text(label, text);
    return true;
}
const char *MeterReading::text(lv_obj_t *label) {
    const char *text = lv_label_get_text(label);
    return *text == '+' || *text == '~' ? text + 1 : text;
}
int MeterReading::contentWidth(lv_obj_t *label) {
    return lv_obj_get_style_pad_left(label, LV_PART_MAIN) + width(lv_obj_get_style_text_font(label, LV_PART_MAIN), lv_label_get_text(label));
}
int MeterReading::unitArea(const lv_font_t *font, const char *current) {
    int widest = current ? width(font, current) : 0;
    for (const char *unit : MeterText::ReadingUnits) widest = std::max(widest, width(font, unit));
    return widest;
}
bool MeterReading::showRow(lv_obj_t *reading, lv_obj_t *unit, const char *text, const ReadingFonts &fonts,
                           const lv_area_t &box, const lv_area_t &unitBadge, UnitPlacement placement, int gap, bool overload, char mark) {
    const auto *unitFont = lv_obj_get_style_text_font(unit, LV_PART_MAIN);
    const int boxWidth = lv_area_get_width(&box);
    // Every font on the largest one's baseline: a fallback size sits on the same line.
    const int baseline = box.y1 + fonts.fonts[0]->line_height - fonts.fonts[0]->base_line;
    const auto place = [baseline](lv_obj_t *label, const lv_font_t *font, int x, int w) {
        lv_obj_set_pos(label, x, baseline - (font->line_height - font->base_line));
        lv_obj_set_size(label, std::max(1, w), font->line_height);
    };
    const auto align = [](lv_obj_t *label, lv_text_align_t value) {
        if (lv_obj_get_style_text_align(label, LV_PART_MAIN) != value) lv_obj_set_style_text_align(label, value, 0);
    };
    if (overload) { // OL across the whole box, no unit beside it.
        const auto *font = MeterReading::font(text, boxWidth, fonts, false);
        align(reading, LV_TEXT_ALIGN_CENTER);
        const bool changed = show(reading, text, font, false);
        place(reading, font, box.x1, boxWidth);
        place(unit, unitFont, box.x2, 1);
        return changed;
    }
    const bool centred = placement == UnitPlacement::CentredRow;
    const bool above = placement == UnitPlacement::Above;
    const char *suffix = lv_label_get_text(unit);
    const int area = above || lv_obj_is_hidden(unit) ? 0 :
                     centred ? width(unitFont, suffix) : unitArea(unitFont, suffix);
    const int space = area ? gap : 0;
    const auto *font = MeterReading::font(text, boxWidth - space - area, fonts);
    align(reading, LV_TEXT_ALIGN_RIGHT);
    const bool changed = show(reading, text, font, true, mark);
    const int slot = sign(font, magnitude(text));
    const int digits = contentWidth(reading), whole = digits + space + area;
    const int left = centred ? box.x1 + (boxWidth - (whole - slot)) / 2 - slot : box.x2 + 1 - whole;
    const int x = std::clamp<int>(left, box.x1, std::max<int>(box.x1, box.x2 + 1 - whole));
    place(reading, font, x, digits);
    if (above) {
        align(unit, LV_TEXT_ALIGN_RIGHT); // Its line centred in the badge (on the function sign's row).
        const int lines = unitFont->line_height, badge = lv_area_get_height(&unitBadge);
        lv_obj_set_pos(unit, unitBadge.x1, unitBadge.y1 + (badge - lines) / 2);
        lv_obj_set_size(unit, lv_area_get_width(&unitBadge), std::max(lines, 1));
    } else {
        align(unit, LV_TEXT_ALIGN_LEFT);
        place(unit, unitFont, std::min<int>(x + digits + space, box.x2), area);
    }
    return changed;
}
void MeterReading::release(lv_obj_t *label) {
    if (lv_obj_get_style_pad_left(label, LV_PART_MAIN)) lv_obj_set_style_pad_left(label, 0, 0);
    if (lv_label_get_long_mode(label) == LV_LABEL_LONG_MODE_WRAP) longMode(label, LV_LABEL_LONG_MODE_CLIP); // show()'s.
}
} // namespace openosc::ui
