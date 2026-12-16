#pragma once
#include "openosc/i18n/text.hpp"
#include "lvgl.h"
#include "openosc/measurement/dmm/bar.hpp"
#include "openosc/ui/components/meter_style.hpp"
#include "openosc/ui/components/needle_motion.hpp"

namespace openosc::ui {
// A moving-coil panel meter: a wide arc whose radius follows the face's width (the pivot is below
// the face), the numbers above it, the reading's scale (thousands of counts of the range,
// dmm::BarReading::rangeScale: 0-25 on the ZT703S, 0-66 on the ZT706S, a range's own end where it
// comes first, as 0-1000 V or 0-10 A (GitHub #141), 0-10 for capacitance and 0-3.3 V for the
// diode on both), a needle with NeedleMotion inertia. Temperature uses signed degree bands instead
// of magnitude. For other readings, like the bar, the needle shows the magnitude and a separate
// minus at the lower left, before the scale in reading order, marks a negative reading; OL pegs it
// right in the alert colour; no data lets it fall back to zero; stale and HOLD keep it where it is and say so (after the minus).
// A lone frequency or charge stays under the jacks. A frequency/dBm pair shares the dial's line
// under the range, which the REL reference uses in relative mode.
// service() advances the needle by the real elapsed time and invalidates only the needle's
// old and new strip, at most once per FrameMs; hidden or settled, it costs nothing.
class AnalogDial {
public:
    static constexpr int HalfAngle = 46, TopMargin = 22;   // Degrees each side of vertical; arc top below the face's top.
    static constexpr float ArcLead = .5f; // Degrees the arc runs on past its zero tick (its left end).
    static constexpr int SideMargin = 18, LabelOffset = 11; // The arc's ends from the sides; numbers above the arc.
    static constexpr int SignX = SideMargin + 12, SignWidth = 24; // The minus at the bottom left, inside the arc's end; the caption after it.
    static constexpr int MarkingY = 6, MarkingHeight = 15, MarkingFont = 12; // The marking's row in the top right corner.
    // The needle: a NeedleLength body (px), then a NeedleTip point ending NeedleClear before the arc's
    // inner edge (its stroke, or the overload zone's past full scale).
    static constexpr float NeedleLength = 50, NeedleTip = 6, NeedleClear = 1;
    float needleTip(float fraction) const; // The point's distance from the pivot.
    static constexpr uint32_t FrameMs = 13;                 // Two LTDC scans (6.5 ms each): even needle steps.
    enum class State : uint8_t { Live, Overload, NoData, Stale };
    lv_obj_t *create(lv_obj_t *parent);
    void place(int x, int y, int width, int height);
    void visible(bool value);
    bool shown() const { return object_ && !lv_obj_is_hidden(object_); }
    lv_obj_t *object() const { return object_; } // Tests: its area.
    // The dial's colours and line widths (MeterLook: background, arc, ticks, numbers, needle).
    void palette(const MeterLook &look);
    void reading(const dmm::BarReading &value, bool held, bool reposition = false);
    // The scale in the reading's own unit: full scale is `counts.fullScale` counts at `decimals` (255:
    // unknown, the ticks are then labelled in thousands of counts with an "x1000 counts" legend).
    bool scale(unsigned decimals, const char *unit, dmm::CountScale counts = dmm::BoardScale);
    dmm::CountScale counts() const { return counts_; }
    const char *label(unsigned major) const { return labels_[major]; } // 0..counts().labels() - 1
    const char *legend() const { return legend_; }
    void marking(const char *text, uint32_t color, const char *dbm = "");
    // The marking's row from the face's top (default MarkingY): just under the jacks above it.
    void markingRow(int y) { if (y != markingY_) { markingY_ = y; if (shown()) lv_obj_invalidate(object_); } }
    const char *marking() const { return marking_; }
    const char *dbmMarking() const { return dbm_; }
    // The range mode (AUTO/MANUAL) and the range centred under the unit as one row, each in its own
    // colour (MeterSummary's meta texts), the REL reference centred under them; "" for none.
    void range(const char *mode, uint32_t modeColor, const char *range, uint32_t rangeColor, const char *relative = "");
    static constexpr int RangeGap = 5, RangeFont = 12, RangeHeight = 14;
    lv_area_t markingArea() const;           // Its text's extent on the screen (empty text: zero width).
    lv_area_t dbmArea() const;
    const lv_font_t *markingFont() const;
    // A number's label box (its text's width and line height, drawn centred) and the ink of its glyphs
    // in it (GitHub #112). The ink stays inside the face and outside clearRadius(): clear of the arc,
    // the overload zone, the ticks and the needle's whole sweep, whatever the label's length or font.
    lv_area_t numberArea(int major, const lv_area_t &face) const;
    lv_area_t numberInk(int major, const lv_area_t &face) const;
    float clearRadius() const;               // From the pivot: the stroke and the needle's tip, plus a gap.
    static constexpr int LabelGap = 2;       // Ink to the arc's outer edge or the needle's tip.
    bool service(uint32_t now); // True if a redraw was requested.
    const NeedleMotion &motion() const { return motion_; }
    State state() const { return state_; }
    // The caption at the bottom left (OL, NO VALUE, STALE...) and whether it is in the alert colour.
    // HOLD is not one: it has its own label at the top left (holdPlace).
    const char *caption() const { return !caption_ ? tr(TextId::NoData) : caption_; }
    bool captionAlert() const { return alert_; }
    // HOLD's label over the dial (the screen's coordinates: right of the function sign, its capitals'
    // top on the sign's), shown while the dial shows and the reading is held.
    void holdPlace(int x, int y);
    lv_obj_t *holdLabel() const { return hold_; }
    static constexpr unsigned HoldFont = 14;
    bool negative() const { return negative_; }
    // The needle's angle (degrees clockwise from vertical) at a scale fraction.
    static float angle(float fraction) { return (fraction * 2 - 1) * HalfAngle; }

private:
    struct MarkingLine {
        lv_area_t secondary, dbm;
        const lv_font_t *font;
    };
    MarkingLine markingLine(const lv_area_t &face) const;
    struct Geometry { float px, py, radius; };
    Geometry geometry() const;
    // Single-line labels use the 12 px fonts. Even the longest formatted number is under
    // 128 px wide, so its width and glyph bounds fit in bytes.
    struct Extent { uint8_t width = 0; int8_t x1 = 0, y1 = 0, x2 = -1, y2 = -1; };
    void measure();
    lv_area_t needleArea(float fraction) const; // Screen coordinates.
    static void draw(lv_event_t *event);
    void paint(lv_layer_t *layer) const;
    lv_obj_t *object_ = nullptr;
    NeedleMotion motion_;
    MeterLook look_{};
    State state_ = State::NoData;
    void showHold();
    lv_obj_t *hold_ = nullptr;
    const char *caption_ = nullptr; // MeterText::caption and ::alert of the reading's status (null: no data yet).
    bool alert_ = false;
    bool negative_ = false, held_ = false;
    float drawn_ = 0;     // The position last painted.
    unsigned decimals_ = 256; // Nothing labelled yet.
    dmm::CountScale counts_ = dmm::BoardScale;
    // The supported counts and up to six decimal places fit within ten characters, including a sign.
    char labels_[dmm::MaxScaleLabels][11]{}, legend_[16]{}, marking_[64]{}, dbm_[32]{};
    char mode_[12]{}, range_[48]{}, relative_[48]{};
    uint32_t modeColor_ = 0, rangeColor_ = 0, markingColor_ = 0xffffff;
    int markingY_ = MarkingY;
    Extent extents_[dmm::MaxScaleLabels]{};
    uint32_t drawnAt_ = 0;
};
} // namespace openosc::ui
