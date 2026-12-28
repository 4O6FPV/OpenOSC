#include "openosc/ui/components/decode_strip.hpp"
#include "openosc/ui/text_direction.hpp"
#include "openosc/ui/fonts.hpp"
#include "openosc/decode/protocols/types.hpp"
#include <algorithm>
#include <cstring>

namespace openosc::ui {
namespace {
void box(lv_layer_t *layer, const lv_area_t &area, lv_color_t fill, lv_color_t border, int width) {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = fill; d.bg_opa = LV_OPA_COVER;
    d.border_color = border; d.border_width = width; d.border_opa = LV_OPA_COVER;
    lv_draw_rect(layer, &d, &area);
}
} // namespace
bool DecodeStrip::columns(const plot::Viewport &viewport, uint32_t first, uint32_t last, int &x1, int &x2) {
    if (!viewport.spanQ16 || viewport.width < 2 || last <= first) return false;
    const int a = viewport.sampleX(first), b = viewport.sampleX(last - 1); // Its own last point (`last` is the next one's first).
    if (b < 0 || a >= viewport.width) return false;
    x1 = std::max(a, 0); x2 = std::min(std::max(b, a), int(viewport.width) - 1);
    return true;
}
bool DecodeStrip::Marks::next(Mark &out) {
    while (event_ < set_.count()) {
        const auto &e = set_.event(event_);
        if (split_) {
            while (element_ < e.count)
                if (character(event_, element_++, out)) return true;
            split_ = false; element_ = 0; ++event_;
            continue;
        }
        if (exact(event_)) {
            int a, b;
            if (columns(viewport_, e.first, e.last, a, b)) split_ = true;
            else ++event_;
            continue;
        }
        if (event(event_++, out)) return true;
    }
    return false;
}
bool DecodeStrip::Marks::exact(unsigned index) const {
    const auto &e = set_.event(index);
    // An error keeps its code on the whole event; a single character is its event already.
    if (e.kind != decoding::protocols::UartData || e.count < 2 || decoding::TableText::error(e)) return false;
    uint32_t first, last;
    return set_.uartCharacter(e, 0, first, last); // Availability is checked for the whole group.
}
bool DecodeStrip::Marks::place(uint32_t first, uint32_t last, unsigned characters, Mark &out) {
    int a, b;
    if (!columns(viewport_, first, last, a, b)) return false;
    out.x1 = a; out.x2 = b; out.label[0] = 0;
    // Neighbours may share their boundary column.
    out.text = b - a + 1 >= TextWidth && fits(a, b) >= characters && a >= textEnd_;
    if (out.text) { textEnd_ = b; return true; }
    if (viewport_.sampleX(first) < 0) return false; // Its start is left of the plot: no tick.
    out.x2 = a; // A tick at its start.
    return true;
}
bool DecodeStrip::Marks::event(unsigned index, Mark &out) {
    const auto &e = set_.event(index);
    uartTick_ = -1;
    out.error = decoding::TableText::error(e); // Said by its code too, never by colour alone.
    if (!place(e.first, e.last, 0, out)) return false;
    if (!out.text) return true; // A tick.
    const unsigned room = fits(out.x1, out.x2); // Inside its own frame only.
    const bool text = e.kind == decoding::protocols::UartData || e.kind == decoding::protocols::PluginPacket;
    const unsigned capacity = text ? sizeof out.label : 12;
    decoding::TableText::label(set_, index, out.label, capacity, room, ascii_);
    if (std::strlen(out.label) > room) out.label[room] = 0;
    return true;
}
bool DecodeStrip::Marks::character(unsigned index, unsigned k, Mark &out) {
    const auto &e = set_.event(index);
    uint32_t first, last;
    if (!set_.uartCharacter(e, k, first, last)) return false;
    out.error = false;
    // Its width without formatting it: only a word drawn as text is formatted, once.
    if (!place(first, last, decoding::TableText::valueWidth(set_, index, k, ascii_), out)) return false;
    if (out.text) decoding::TableText::value(set_, index, k, out.label, sizeof out.label, ascii_);
    else {
        if (out.x1 == uartTick_) return false; // A dense burst can put several STARTs in the same column.
        uartTick_ = out.x1;
    }
    return true;
}
void DecodeStrip::create(lv_obj_t *parent) {
    object_ = lv_obj_create(parent);
    lv_obj_remove_style_all(object_);
    lv_obj_set_scrollable(object_, false);
    lv_obj_add_event_cb(object_, draw, LV_EVENT_DRAW_MAIN, this);
    set_ = nullptr; revision_ = 0xFFFFFFFFu;
    lv_obj_set_hidden(object_, true);
}
void DecodeStrip::colors(const Theme &theme) {
    foreground_ = lv_color_hex(theme.foreground); background_ = lv_color_hex(theme.background);
    accent_ = lv_color_hex(theme.accent); warning_ = lv_color_hex(theme.generator);
    if (object_) lv_obj_invalidate(object_);
}
void DecodeStrip::place(int x, int y, int width, int height) {
    lv_obj_set_pos(object_, x, y);
    lv_obj_set_size(object_, width, height);
    if (lv_obj_is_hidden(object_)) lv_obj_set_hidden(object_, false);
    lv_obj_move_foreground(object_); // Over the elements (Elements::apply raises them on each activation).
}
void DecodeStrip::hide() { if (object_ && !lv_obj_is_hidden(object_)) lv_obj_set_hidden(object_, true); }
void DecodeStrip::show(const decoding::ResultSet *set, const decoding::ResultSets *sets, uint32_t revision, const plot::Viewport &viewport,
                       bool ascii) {
    if (!object_) return;
    if (set == set_ && sets == sets_ && revision == revision_ && viewport == viewport_ && ascii == ascii_) return;
    set_ = set; sets_ = sets; revision_ = revision; viewport_ = viewport; ascii_ = ascii;
    lv_obj_invalidate(object_);
}
void DecodeStrip::draw(lv_event_t *event) {
    const auto &strip = *static_cast<DecodeStrip *>(lv_event_get_user_data(event));
    auto *layer = lv_event_get_layer(event);
    lv_area_t area;
    lv_obj_get_coords(strip.object_, &area);
    box(layer, area, strip.background_, strip.background_, 0);
    if (!strip.set_ || !strip.sets_ || strip.sets_->published() != strip.set_ || strip.sets_->revision() != strip.revision_)
        return; // Published again or cleared since show(): never another record's events.
    Marks marks(*strip.set_, strip.viewport_, strip.ascii_);
    Mark mark;
    while (marks.next(mark)) {
        const lv_coord_t x1 = lv_coord_t(area.x1 + mark.x1), x2 = lv_coord_t(area.x1 + mark.x2);
        const lv_color_t frame = mark.error ? strip.warning_ : strip.accent_;
        if (!mark.text) { box(layer, {x1, area.y1, x1, area.y2}, frame, frame, 0); continue; }
        box(layer, {x1, area.y1, x2, area.y2}, strip.background_, frame, 1);
        lv_draw_label_dsc_t text;
        ui::TextDirection::init(text);
        text.font = &openosc_mono_12;
        text.color = mark.error ? strip.warning_ : strip.foreground_;
        text.text = mark.label;
        text.text_local = 1;
        text.flag = LV_TEXT_FLAG_EXPAND;
        text.align = LV_TEXT_ALIGN_CENTER;
        const lv_area_t place = {x1, lv_coord_t(area.y1 + 1), x2, area.y2};
        lv_draw_label(layer, &text, &place);
    }
}
} // namespace openosc::ui
