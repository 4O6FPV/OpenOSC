#pragma once
#include "openosc/ui/components/elements.hpp"
#include "openosc/measurement/dmm/bar.hpp"
#include "openosc/ui/components/meter_style.hpp"
#include <algorithm>

namespace openosc::ui {
// Segmented bar in the style of a handheld DMM: zero at the left, magnitude to the right, a
// separate polarity sign and the reading's scale (BarReading::rangeScale: 25000 counts on the ZT703S,
// 66000 on the ZT706S, a range's own end where it comes first, 10000 for capacitance, 0-3.3 V for the diode) numbered in the active range's unit as the
// analog dial numbers it (GitHub #134, MeterText::scaleNumber): 2.5 V reads 0, 0.5 ... 2.5 V, the unit
// after the last number. Before a reading gives the decimals (no packet yet, a blank on another
// scale), the numbers are thousands of counts without a unit; a blank or stale reading on the same
// scale keeps the range's numbers. Temperature uses signed degree bands. Labels change only with the
// scale, the decimals or the unit (no text work per packet).
// GitHub #139, #806: digits stay centred on their notches except at the end caps. Interior
// notches sit in the gaps on the ZT706S and on both diode scales. On the fixed 48-segment
// bar they can cross a lit segment, where the face colour keeps them visible. The two end
// caps are two pixels wide. All notches extend NotchDepth rows below the segments.
class MeterBar {
public:
    void create(lv_obj_t *parent);
#if defined(OPENOSC_LITE)
    void update(const dmm::Result &, DataStatus, uint32_t accent, const dmm::RelativeReading *relative = nullptr);
#else
    void update(const dmm::Result &, DataStatus, uint32_t accent,
                const dmm::RelativeReading *relative = nullptr, dmm::TemperatureAxis *axis = nullptr,
                const dmm::CurrentLoopSettings *currentLoop = nullptr); // The 4-20 mA loop's bar: null, off.
#endif
    void palette(const MeterPalette &palette); // Unlit segments, scale text, the face and the OL colour.
    void visible(bool value);                   // The analog dial replaces the bar.
    void top(int y);                            // Its rows from y (sign, segments, numbers); default Top.
    // Measurement > Bar scale unit toggles the last number's unit without waiting for a new reading.
    void unit(bool shown);
    static constexpr int Top = 63;
    static constexpr int Rows = 25; // From top(): the segments, then the numbers' 13 rows from 12 below.
    // Tests: a number's label (0..labels - 1 of the scale on show).
    lv_obj_t *tick(int index) const { return index >= 0 && index < dmm::MaxScaleLabels ? ticks_[index] : nullptr; }
    lv_obj_t *segments() const { return bar_; } // Tests: the segments' area.
    // The segments centred in their 296 px block (MeterSummary::Width): (296 - 287) / 2. The minus
    // before them, SignWidth wide, reaches left of the block (its parents let it overflow).
    static constexpr int RowWidth = 296, SignWidth = 8;
    // The segments' rows, then the notches' protrusion below them: the bar's 10 rows down to the numbers'
    // label box, its top rows blank above the glyphs' ink (a gap of two rows in the scale font).
    static constexpr int SegmentHeight = 8, NotchDepth = 2, Height = SegmentHeight + NotchDepth;
    static constexpr int Cells = 288, Width = Cells - 1; // Omit the last one-pixel gap.
    static constexpr int BarX = (RowWidth - Width) / 2;
    static constexpr int tickX(int tick, const dmm::CountScale &scale) {
        if (!tick) return BarX;
        if (tick == scale.ticks()) return BarX + Width - 1;
        return BarX + boundary(tick, scale.ticks()) - (aligned(scale) ? 1 : 0);
    }
private:
    static constexpr int FixedSegments = 48, FixedPitch = Cells / FixedSegments;
    static constexpr bool aligned(const dmm::CountScale &scale) {
        return board::Current::Features.dmmCounts == board::DmmCounts::Counts66000 || scale == dmm::DiodeScale;
    }
    // Use a whole number of segments per minor division, aiming for about 50 across the bar.
    static constexpr int segmentCount(const dmm::CountScale &scale) {
        if (!aligned(scale)) return FixedSegments;
        constexpr int Target = 50;
        const int ticks = scale.ticks();
        return ticks * std::max(1, (Target + ticks / 2) / ticks);
    }
    // Round segment and tick boundaries identically. The preceding pixel is the gap.
    static constexpr int boundary(int index, int count) {
        return (index * Cells + count / 2) / count;
    }
    static constexpr int StateX = BarX + 118, StateWidth = 52; // The state caption over the scale numbers.
    static constexpr int LabelGap = 2; // Between neighbouring numbers and around the state caption.
    static void draw(lv_event_t *event);
    void showTicks(); // Each number, unless the state caption (NO DATA, STALE, OL, INVALID) covers it.
    void scale(dmm::CountScale counts, unsigned decimals, const char *unit);
    void label(); // The numbers of scale_, decimals_ and unit_ on their notches.
    lv_obj_t *bar_ = nullptr, *state_ = nullptr, *sign_ = nullptr, *ticks_[dmm::MaxScaleLabels]{};
    dmm::CountScale scale_ = dmm::BoardScale;
    uint8_t decimals_ = 255; // The numbers' decimals (255: thousands of counts) and unit, as labelled.
    char unit_[8]{};
    uint32_t off_ = 0x243449, overload_ = 0xf87171, muted_ = 0x94a3b8, face_ = 0x0b1120;
    int lit_ = 0;
    uint32_t color_ = 0;
    DataStatus status_ = DataStatus::NoData;
    bool negative_ = false, initialized_ = false, visible_ = true, unitShown_ = true;
    bool covered_[dmm::MaxScaleLabels]{}; // Numbers under the state caption.
};
}
