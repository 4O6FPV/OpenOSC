#pragma once
#include "openosc/ui/components/elements.hpp"
#include "openosc/measurement/dmm/session.hpp"
#include "openosc/measurement/dmm/display_prefix.hpp"
#include "openosc/measurement/dmm/resolution.hpp"
#include "openosc/ui/components/meter_bar.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/ui/components/meter_qc_banner.hpp"
#endif

namespace openosc::ui {
// The range mode (AUTO/MANUAL), the range and the secondary reading: one group at the right of the
// DMM's sign row (digital, metaRow), the REL reference on a second line under it; or the analog meta row; on the DMM panel, outside the
// measurements block, which holds MIN, MAX and AVG in three columns on one CompactRow row, as on the
// analog dial: each name and its value side by side, centred in its third, in CompactFont. The three
// values use the shown reading's unit and resolution (dmm::Resolution: AVG never has more decimals
// than the readings); one from another range that does not fit there keeps the display's five digits.
// A resistance or capacitance takes the prefix of its own magnitude (dmm::DisplayPrefix, GitHub #168).
// Each value carries its unit, unless all three are in the unit the main reading shows beside its
// digits (GitHub #185): a mix of prefixes, an overload or no reading keep every unit.
class MeterSummary {
public:
    static constexpr int Width = MeterBar::RowWidth, Columns = 3, ColumnGap = 4, ColumnWidth = (Width - (Columns - 1) * ColumnGap) / Columns;
    // Digital: the block's rows from its top (no meta row there any more): MIN/MAX/AVG's row, the bar.
    // Lowered: how far below the block's top rows they sit (the screen keeps its equal gaps above them).
    static constexpr int CompactRow = 14;
    static constexpr int Lowered = 0, NameY = 13 + Lowered;
    // The meta group: its texts at their widths, MetaGap apart, in this order, on MetaLine rows each.
    static constexpr int MetaHeight = 16, MetaGap = 5, MetaLine = 14;
    // MIN/MAX/AVG's rows from NameY.
    static constexpr int StatisticsRows = CompactRow;
    static constexpr int columnX(unsigned column) { return int(column) * (ColumnWidth + ColumnGap); }
    // `metaParent`: where the meta group's labels live (the DMM panel, at the body's origin); null: `parent`.
    // `overParent`: the secondary reading's, over the measurements block (the screen, its origin at
    // 0, 0: the trend's plot never covers it); null: metaParent.
    void create(lv_obj_t *parent, lv_obj_t *metaParent = nullptr, lv_obj_t *overParent = nullptr);
    // Digital: the meta group right-aligned to end at `right`, in the sign row `height` rows from `y`
    // (metaParent's coordinates): one line on `baseline` (the sign's), or two (the REL reference
    // under) filling the row. metaLeft: where the group starts (`right` when empty).
    void metaRow(int y, int height, int baseline, int right);
    // Digital: the secondary reading between `left` and `right`, on the line at `y`. With dBm the
    // secondary reading is on the left and dBm on the right. A lone secondary keeps its alignment.
    void secondaryRow(int left, int right, int y, bool centred);
    int metaLeft() const { return metaLeft_; }
    // The block's x in metaParent (the analog meta row is placed in the block's coordinates).
    void origin(int x) { if (x != originX_) { originX_ = x; flowMeta(); } }
    void visible(bool value);
    // Names, the three values, the range/secondary texts, the separator and the bar's base (MeterLook).
    void palette(const MeterLook &look);
    // The analog dial shows the magnitude: no bar.
#if defined(OPENOSC_LITE)
    void bar(bool shown) { bar_.visible(shown); }
#else
    void bar(bool shown) { barShown_ = shown; bar_.visible(shown && !qc_.active()); }
    // The QC check's verdict band takes the bar's place (digital displays); inactive: the bar again.
    void qc(const MeterQcBanner::View &view) { qc_.show(view); bar_.visible(barShown_ && !qc_.active()); }
#endif
    void barUnit(bool shown) { bar_.unit(shown); } // MeterBar::unit.
    // The analog layout: the reference, range mode and secondary reading on one 14 px meta row at
    // `metaY` (right of the function sign, CompactMetaX on), MIN/MAX/AVG on their row at `statsY`
    // (-1: no such row, it is hidden); both independent, as the dial and the statistics may stand
    // anywhere in the order. Off: the digital arrangement above. The meta row flows by the texts' widths: the
    // reference, the range mode CompactMetaGap after it, the secondary reading (AC frequency)
    // right-aligned in the rest.
    void compact(bool on, int metaY = 0, int statsY = 0);
    // Digital: whether MIN/MAX/AVG (or the trend) have their rows. Without them the bar moves up
    // to the block's top (ScreenLayout::DigitalMeterNoStatistics rows in all), leaving no hole.
    void statisticsRows(bool rows);
    static constexpr int CompactMetaX = 60, CompactNameGap = 4, CompactMetaGap = 6;
    static constexpr unsigned CompactFont = 12;
    // The bar's rows from BarTop; without statistics from the block's top (the screen spaces the blocks).
    // The block: ScreenLayout::DigitalMeasurements rows (the reading block above holds the AC frequency's row).
    static constexpr int BarTop = 45, BarTopAlone = 0, Height = 79;
#if defined(OPENOSC_LITE)
    // `primaryUnit`: the unit shown beside the main digits (MeterText::unit's form; null or empty: none shown).
    void update(const dmm::Result &result, const dmm::Statistics *statistics, uint32_t accent, double reference = 0,
                bool relative = false, bool peerRelative = false, const char *primaryUnit = nullptr);
    void bar(const dmm::Result &result, DataStatus status, uint32_t accent, const dmm::RelativeReading *relative = nullptr) {
        bar_.update(result, status, accent, relative);
    }
#else
    // `charge`: the ampere-hour counter's text for the secondary slot when the reading has no secondary
    // value of its own (DC current; null or empty: none). `primaryUnit`: the unit shown beside the
    // main digits (MeterText::unit's form; null or empty: none shown). `dbmOhms`: the resistance
    // the displayed AC voltage's dBm is referred to (dmm::DbmReference); 0: no dBm in this state.
    void update(const dmm::Result &result, const dmm::Statistics *statistics, uint32_t accent,
                double reference = 0, bool relative = false, bool peerRelative = false, const char *charge = nullptr,
                const char *primaryUnit = nullptr, const dmm::Result *gauge = nullptr, unsigned dbmOhms = 0,
                const char *secondaryRight = nullptr);
    void bar(const dmm::Result &result, DataStatus status, uint32_t accent,
             const dmm::RelativeReading *relative = nullptr, dmm::TemperatureAxis *axis = nullptr,
             const dmm::CurrentLoopSettings *currentLoop = nullptr) {
        bar_.update(result, status, accent, relative, axis, currentLoop);
    }
#endif
    // MIN, MAX, AVG (tests).
    lv_obj_t *statistic(unsigned column) const { return values_[column]; }
    lv_obj_t *statisticName(unsigned column) const { return names_[column]; }
    lv_obj_t *rangeMode() const { return range_; } // AUTO / MANUAL (tests).
    lv_obj_t *secondary() const { return secondary_; } // The secondary reading, the AC frequency (tests).
#if !defined(OPENOSC_LITE)
    lv_obj_t *dbm() const { return dbm_; }
#endif
    lv_obj_t *reference() const { return reference_; } // The range ("6.6 V", "Temperature") (tests).
    lv_obj_t *relativeReference() const { return relative_; } // "REL ref 1.234 V", empty without REL (tests).
    const MeterBar &barGraph() const { return bar_; } // Its numbers (tests).

private:
    void arrange();
    void centre(unsigned column);
    void flowMeta(); // The meta row's three texts at their widths (digital and compact).
    // A statistic's number and its unit in display form ("670.0", "kΩ").
    struct Statistic { char number[24], unit[sizeof dmm::Result::unit]; };
    // A statistic at the last valid reading's resolution, else at the display's digits; a resistance or
    // capacitance in its magnitude's prefix at `exponent` (Statistics' quantum; Unknown: the reading's).
    void statisticText(double value, Quantity quantity, Statistic &output, bool relative = false,
                       int8_t exponent = dmm::DisplayPrefix::Unknown) const;
    static int textWidth(lv_obj_t *label); // Its text in its own font (the role's typeface).
    MeterLook look_{};
    bool compact_ = false, statisticsRows_ = true;
    int metaY_ = 0, statsY_ = 0, originX_ = 0, rowY_ = 0, rowHeight_ = MetaHeight, rowBaseline_ = 0, rowRight_ = Width, metaLeft_ = Width;
    int secondaryLeft_ = 0, secondaryRight_ = Width, secondaryY_ = 0;
    bool secondaryCentred_ = false;
#if defined(OPENOSC_LITE)
    lv_obj_t *root_ = nullptr, *range_ = nullptr, *secondary_ = nullptr;
#else
    lv_obj_t *root_ = nullptr, *range_ = nullptr, *secondary_ = nullptr, *dbm_ = nullptr;
#endif
    lv_obj_t *names_[Columns] = {}, *values_[Columns] = {};
    MeterBar bar_;
#if !defined(OPENOSC_LITE)
    MeterQcBanner qc_;
    bool barShown_ = true;
#endif
    lv_obj_t *reference_ = nullptr, *relative_ = nullptr;
    dmm::Resolution resolution_; // Of the last valid reading: an overload keeps the period's format.
    dmm::DisplayPrefix prefix_; // The same reading's (invalid: not a resistance or capacitance).
};
static_assert(MeterSummary::NameY + MeterSummary::StatisticsRows <= MeterSummary::BarTop && MeterSummary::BarTop + MeterBar::Rows <= MeterSummary::Height, "MIN/MAX/AVG and the bar fit the block");
} // namespace openosc::ui
