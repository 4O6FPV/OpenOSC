#include "openosc/ui/components/function_icon.hpp"
#include "openosc/ui/components/elements.hpp"
#include "openosc/ui/components/function_symbols.hpp"
#include <algorithm>
#include <cmath>

namespace openosc::ui {
namespace {
// The high-voltage sign's rows in the object: on the baseline of the DC/AC letters (FunctionSymbols' 24 px
// UI font, its line centred in the row), 1.3 capitals tall, so the triangle looks as tall as the letters
// (its apex is a point), within the row.
struct Rows { int top, height; };
Rows warningRows() {
    const auto *font = Elements::font(24);
    const int baseline = (FunctionIcon::Height - font->line_height) / 2 + font->line_height - font->base_line;
    lv_font_glyph_dsc_t glyph;
    const int capital = lv_font_get_glyph_dsc(font, &glyph, 'H', 0) && glyph.box_h ? glyph.box_h + glyph.ofs_y
                                                                                     : font->line_height - font->base_line;
    const int height = std::min(baseline, int(std::lround(capital * 1.3)));
    return {baseline - height, height};
}
} // namespace
lv_obj_t *FunctionIcon::create(lv_obj_t *parent) {
    object_ = lv_obj_create(parent);
    lv_obj_remove_style_all(object_);
    // Room for the widest sign and the high-voltage sign after it; the object draws nothing else.
    lv_obj_set_size(object_, Width + WarningGap + FunctionSymbols::dangerWidth(Height), Height);
    lv_obj_set_scrollable(object_, false);
    lv_obj_add_event_cb(object_, draw, LV_EVENT_DRAW_MAIN, this);
    lv_obj_add_event_cb(object_, [](lv_event_t *event) {
        static_cast<FunctionIcon *>(lv_event_get_user_data(event))->object_ = nullptr;
    }, LV_EVENT_DELETE, this);
    return object_;
}
void FunctionIcon::show(dmm::Function function, bool beeper, uint32_t color, bool loopZeroBased) {
    if (function == function_ && beeper == beeper_ && color == color_ && loopZeroBased == loopZeroBased_) return;
    function_ = function; beeper_ = beeper; color_ = color; loopZeroBased_ = loopZeroBased;
    if (object_) lv_obj_invalidate(object_);
}
void FunctionIcon::warning(bool shown) {
    if (shown == warning_) return;
    warning_ = shown;
    if (object_) lv_obj_invalidate(object_);
}
int FunctionIcon::sign() const {
    return std::min(Width, FunctionSymbols::width(FunctionSymbols::of(function_, beeper_, loopZeroBased_), Height, true));
}
int FunctionIcon::ink() const { return sign() + (warning_ ? WarningGap + FunctionSymbols::dangerWidth(warningRows().height) : 0); }
void FunctionIcon::draw(lv_event_t *event) {
    auto &self = *static_cast<FunctionIcon *>(lv_event_get_user_data(event));
    lv_area_t area;
    lv_obj_get_coords(self.object_, &area);
    auto *layer = lv_event_get_layer(event);
    FunctionSymbols::draw(layer, FunctionSymbols::of(self.function_, self.beeper_, self.loopZeroBased_), area.x1, area.y1, Height, lv_color_hex(self.color_), true);
    if (!self.warning_) return;
    const auto rows = warningRows();
    FunctionSymbols::danger(layer, area.x1 + self.sign() + WarningGap, area.y1 + rows.top, rows.height);
}
} // namespace openosc::ui
