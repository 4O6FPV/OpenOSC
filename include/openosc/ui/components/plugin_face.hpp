#pragma once
#if OPENOSC_PLUGINS
#include "openosc/ui/components/meter_style.hpp"

namespace openosc::ui {
// The DMM's digits from a plugin's picture (MeterContext::pluginFace): LVGL fonts that take 0 to 9 from it, one
// byte of intensity a pixel, in the reading's sizes and on its baseline. Every other character, the signs and the
// point too, comes from the user's own face of about the same height, through LVGL's font fallback.
// The picture is only read while a digit is drawn, into LVGL's own glyph buffer: nothing of it is kept here, and
// without a picture the same fonts draw the user's digits.
class PluginFace {
public:
    static constexpr int CellWidth = 32, CellHeight = 60, Columns = 5; // 0..4 above 5..9.
    static constexpr int Baseline = 56, DigitHeight = 52; // From a cell's top to the digits' bottom, and their own rows.
    static constexpr int Stride = CellWidth * Columns;
    PluginFace();
    PluginFace(const PluginFace &) = delete;
    PluginFace &operator=(const PluginFace &) = delete;
    // The picture in force; nullptr: none. Another revision: other bytes at the same place.
    void picture(const uint8_t *pixels, uint32_t revision);
    // The reading's fonts (MeterStyles::reading) for `text`: the picture's sizes first when it has digits.
    ReadingFonts reading(unsigned face, unsigned size, const char *text);
    // Once after a change that the fonts' addresses do not show: the label must be laid out and drawn again.
    bool takeChange();
    // The font that draws the signs of a reading in `font`: the user's own face under a plugin's digits.
    static const lv_font_t *signs(const lv_font_t *font);

private:
    struct Cell { // One size of the digits.
        const PluginFace *owner;
        uint8_t size, width, height, baseline; // `size`: the smallest reading (its font's size) that has room for it.
    };
    static constexpr unsigned Sizes = 5;
    static bool describe(const lv_font_t *font, lv_font_glyph_dsc_t *glyph, uint32_t letter, uint32_t next);
    static const void *render(lv_font_glyph_dsc_t *glyph, lv_draw_buf_t *buffer);
    const uint8_t *pixels_ = nullptr;
    uint32_t revision_ = 0;
    bool changed_ = false;
    Cell cells_[Sizes];
    lv_font_t fonts_[Sizes]{};
};
} // namespace openosc::ui
#endif
