#pragma once
#include "openosc/decode/result.hpp"
#include "openosc/decode/table_text.hpp"
#include "openosc/settings/theme.hpp"
#include "openosc/ui/scope/viewport.hpp"
#include "lvgl.h"

namespace openosc::ui {
// Wave + annotations (plan §4.1): the decoded events under the trace, along the plot's bottom
// rows; one self-drawn LVGL object as wide as the plot. An event is a frame from its first to its
// last point with its label (TableText::label: an error's code in the warning colour), placed by the
// trace's own viewport (Viewport::sampleX: pan, zoom, a window past
// either end of the record), clipped to the plot; its text when at least TextWidth wide, else a
// tick at its start (texts never overlap). A UART group with every character's own points
// (ResultSet::uartCharacter) is drawn a character at a time: each its own frame with its whole HEX
// value, or a tick when the value does not fit; without them, one frame listing the values that fit (GitHub #375).
// The caller passes only a result of the record the trace shows (DecodeJob::shows), or none.
class DecodeStrip {
public:
    static constexpr int TextWidth = 18, CharWidth = 7; // openosc_mono_12: 115/16 px a glyph, drawn at 7.
    // One mark in plot columns: a frame [x1, x2] with its text, or a tick at x1 (text false).
    struct Mark {
        int x1 = 0, x2 = 0;
        bool text = false, error = false;
        decoding::TableText::Line label = {};
    };
    // The marks of a result in the viewport, left to right as the events are stored.
    class Marks {
    public:
        Marks(const decoding::ResultSet &set, const plot::Viewport &viewport, bool ascii = false)
            : set_(set), viewport_(viewport), ascii_(ascii) {}
        bool next(Mark &out);
    private:
        bool event(unsigned index, Mark &out);                  // A whole event.
        bool character(unsigned index, unsigned k, Mark &out);  // One character of a UART group.
        bool exact(unsigned index) const;                       // Every character of event `index` has its points.
        bool place(uint32_t first, uint32_t last, unsigned characters, Mark &out); // Text or tick, false out of view.
        const decoding::ResultSet &set_;
        const plot::Viewport viewport_;
        unsigned event_ = 0, element_ = 0;
        bool split_ = false; // event_ is drawn a character at a time.
        bool ascii_ = false;
        int textEnd_ = -1;   // Texts never overlap: each starts where the one before ends, or past it.
        int uartTick_ = -1;
    };
    void create(lv_obj_t *parent);
    void colors(const Theme &theme);
    void place(int x, int y, int width, int height);
    void hide();
    // `sets`: the result's owner; LVGL's later draw checks the set is still its published one at this revision.
    void show(const decoding::ResultSet *set, const decoding::ResultSets *sets, uint32_t revision, const plot::Viewport &viewport,
              bool ascii = false);
    bool visible() const { return object_ && !lv_obj_is_hidden(object_); }
    lv_obj_t *object() const { return object_; }
    // The columns [x1, x2] an event [first, last) covers in the plot (`width` columns); false when
    // none of it is in view.
    static bool columns(const plot::Viewport &viewport, uint32_t first, uint32_t last, int &x1, int &x2);
    // Whole characters of text inside a frame [x1, x2] (its border columns left out).
    static unsigned fits(int x1, int x2) { return x2 - x1 > 1 ? unsigned(x2 - x1 - 1) / CharWidth : 0; }

private:
    static void draw(lv_event_t *event);
    lv_obj_t *object_ = nullptr;
    const decoding::ResultSet *set_ = nullptr;
    const decoding::ResultSets *sets_ = nullptr;
    uint32_t revision_ = 0xFFFFFFFFu;
    plot::Viewport viewport_;
    bool ascii_ = false;
    // LVGL's own three-byte colours: with ascii_ the strip keeps its size (the stack budget).
    lv_color_t foreground_ = lv_color_hex(0xFFFFFF), background_ = lv_color_hex(0), accent_ = lv_color_hex(0x808080),
               warning_ = lv_color_hex(0xfbbf24);
};
} // namespace openosc::ui
