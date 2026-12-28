#if OPENOSC_PLUGINS
#include "openosc/ui/components/plugin_face.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace openosc::ui {
namespace {
// The size of the user's face whose digits are the nearest to `height` rows.
const lv_font_t *companion(unsigned face, int height) {
    const auto own = MeterStyles::reading(face, 80);
    const lv_font_t *best = own.fonts[0];
    int nearest = LV_COORD_MAX;
    for (unsigned i = 0; i < own.count; ++i) {
        lv_font_glyph_dsc_t glyph;
        if (!lv_font_get_glyph_dsc(own.fonts[i], &glyph, '8', 0)) continue;
        const int difference = std::abs(int(glyph.box_h) - height);
        if (difference < nearest) { nearest = difference; best = own.fonts[i]; }
    }
    return best;
}
} // namespace
PluginFace::PluginFace()
    : cells_{{this, 80, 42, 79, 74}, {this, 72, 38, 71, 66}, {this, 64, CellWidth, CellHeight, Baseline}, {this, 52, 26, 48, 45}, {this, 40, 20, 38, 35}} {
    for (unsigned i = 0; i < Sizes; ++i) {
        auto &font = fonts_[i];
        font.dsc = &cells_[i];
        font.get_glyph_dsc = describe;
        font.get_glyph_bitmap = render;
        font.line_height = cells_[i].height;
        font.base_line = cells_[i].height - cells_[i].baseline;
        font.subpx = LV_FONT_SUBPX_NONE;
        font.kerning = LV_FONT_KERNING_NONE;
    }
}
void PluginFace::picture(const uint8_t *pixels, uint32_t revision) {
    if (pixels == pixels_ && revision == revision_) return;
    pixels_ = pixels; revision_ = revision;
    changed_ = true;
}
bool PluginFace::takeChange() {
    const bool changed = changed_;
    changed_ = false;
    return changed;
}
ReadingFonts PluginFace::reading(unsigned face, unsigned size, const char *text) {
    if (!pixels_ || !std::strpbrk(text, "0123456789")) return MeterStyles::reading(face, size); // OL, "----.--".
    ReadingFonts result;
    for (unsigned i = 0; i < Sizes; ++i) {
        const auto *own = companion(face, DigitHeight * cells_[i].height / CellHeight);
        if (fonts_[i].fallback != own) { fonts_[i].fallback = own; changed_ = true; }
        if (cells_[i].size <= size) result.fonts[result.count++] = &fonts_[i];
    }
    // A longer text than any of them holds: the user's smaller sizes.
    const auto rest = MeterStyles::reading(face, std::min<unsigned>(size, cells_[Sizes - 1].size - 1));
    for (unsigned i = 0; i < rest.count && result.count < ReadingFonts::Capacity; ++i) result.fonts[result.count++] = rest.fonts[i];
    return result;
}
const lv_font_t *PluginFace::signs(const lv_font_t *font) {
    return font->get_glyph_dsc == describe && font->fallback ? font->fallback : font;
}
bool PluginFace::describe(const lv_font_t *font, lv_font_glyph_dsc_t *glyph, uint32_t letter, uint32_t) {
    const auto &cell = *static_cast<const Cell *>(font->dsc);
    if (!cell.owner->pixels_ || letter < '0' || letter > '9') return false; // LVGL asks the fallback.
    glyph->gid.index = letter - '0';
    glyph->format = LV_FONT_GLYPH_FORMAT_A8;
    glyph->adv_w = glyph->box_w = cell.width;
    glyph->box_h = cell.height;
    glyph->ofs_y = int16_t(cell.baseline - cell.height);
    return true;
}
const void *PluginFace::render(lv_font_glyph_dsc_t *glyph, lv_draw_buf_t *buffer) {
    const auto &cell = *static_cast<const Cell *>(glyph->resolved_font->dsc);
    const auto *pixels = cell.owner->pixels_;
    if (!buffer || !pixels) return nullptr;
    const unsigned digit = glyph->gid.index;
    const uint8_t *source = pixels + digit / Columns * CellHeight * Stride + digit % Columns * CellWidth;
    // The middle of pixel `at` of `size`, in 1/256 pixels of the picture's `full` ones.
    const auto place = [](int at, int size, int full) { return std::max(0, (2 * at + 1) * full * 128 / size - 128); };
    for (int y = 0; y < cell.height; ++y) {
        uint8_t *row = buffer->data + y * int(buffer->header.stride);
        if (cell.height == CellHeight) { std::memcpy(row, source + y * Stride, CellWidth); continue; }
        const int v = place(y, cell.height, CellHeight), fy = v & 255;
        const uint8_t *upper = source + (v >> 8) * Stride, *lower = (v >> 8) + 1 < CellHeight ? upper + Stride : upper;
        for (int x = 0; x < cell.width; ++x) {
            const int u = place(x, cell.width, CellWidth), fx = u & 255, left = u >> 8, right = std::min(left + 1, CellWidth - 1);
            const int top = upper[left] * (256 - fx) + upper[right] * fx, bottom = lower[left] * (256 - fx) + lower[right] * fx;
            row[x] = uint8_t((top * (256 - fy) + bottom * fy) >> 16);
        }
    }
    lv_draw_buf_flush_cache(buffer, nullptr);
    return buffer;
}
} // namespace openosc::ui
#endif
