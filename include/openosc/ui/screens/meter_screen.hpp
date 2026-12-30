#pragma once
#include "openosc/measurement/dmm/function.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/measurement/dmm/temperature_axis.hpp"
#endif
#include "openosc/ui/screens/instrument_screen.hpp"
#include "openosc/ui/screens/meter_context.hpp"
#include "openosc/ui/components/meter_style.hpp"
#include "openosc/ui/components/plugin_face.hpp"
#include "openosc/ui/screens/screen_layout.hpp"

namespace openosc::ui {
// The DMM screen: places the function sign, the reading or the analog dial, the summary/trend and
// applies the DMM palette and reading face. The components draw; this only arranges and feeds them.
class MeterScreen final : public InstrumentScreen {
public:
    static constexpr unsigned AnalogDisplay = 3; // MeterPreferences::display.
    static constexpr int UnitGap = 8; // Between the digits and their unit (digital and analog).
    // The theme's default DMM body began at y 55 under its top cards: its sign row's y there is the
    // origin its element positions are taken relative to inside the reading block.
    static constexpr int ThemeBodyTop = 55;
    static constexpr int AnalogStatsLift = 4; // MIN/MAX/AVG this far above their block's row (analog).
    static constexpr int ReadingDrop = 6; // Every digital display: the digits this far below their block's centre.
    static constexpr int MetaClear = 8; // At least between the jacks' line and the meta group.
    // The same space each side of the sign row: the sign's own ink to the jacks, the meta group to the
    // unit's text above the digits.
    static constexpr int SideGap = 12;
    static constexpr int SecondaryGap = 11; // The AC frequency's line this far under the digits' baseline.
    // Digital without statistics or without the bar: the free rows split into equal gaps (above the
    // reading, between it and the measurements, below them), each at least MinGap for the larger digits.
    static constexpr int MinGap = 6;
    using InstrumentScreen::InstrumentScreen;
    void activate(const ApplicationState &state) override;
    void update(const dmm::Result &result, bool held, DataStatus status, const MeterContext &context);
    // The state pill. held: the reading shown is frozen (a HOLD or a hold mode's snapshot); `mode`: the
    // hold mode's word in place of "HOLD" (or, armed over live readings, before the state: "WAIT").
    void status(const dmm::Result &result, bool held, DataStatus status, bool relative = false, const char *mode = nullptr);
    // The bar and the needle, every ~8 ms: `now` is the monotonic time the needle moves by.
    void fastBar(const dmm::Result &result, DataStatus status, const dmm::RelativeReading *relative, uint32_t now);
    // The block orders of the digital faces and of the analog dial (ScreenLayout): placed at once
    // when `shown` (the DMM is the screen and no menu covers it), else on its next activation; the
    // same orders change nothing; no element is rebuilt.
    void arrangement(const DigitalArrangement &digital, const AnalogArrangement &analog, bool shown);
    const DigitalArrangement &digitalArrangement() const { return digital_; }
    const AnalogArrangement &analogArrangement() const { return analogOrder_; }
    const BlockSpan &digitalSpan(DigitalBlock block) const { return digitalSpans_[unsigned(block)]; }
    const BlockSpan &analogSpan(AnalogBlock block) const { return analogSpans_[unsigned(block)]; }

    // The look the settings resolve to, which the status bar follows too (tests): without a plugin's indicator.
    const MeterLook &look() const {
#if OPENOSC_PLUGINS
        return own_;
#else
        return look_;
#endif
    }
    unsigned paletteScheme() const { return palette_; }
    const lv_area_t &readingBox() const { return readingBox_; } // The reading row's box (tests).

private:
    void feed(const dmm::Result &result, DataStatus status, const dmm::RelativeReading *relative); // Bar or dial target.
    void reading(const char *text, DataStatus state, bool standalone = false);
    // The DMM's look (palette, face, overrides): resolved and applied only when it changes.
    void style(unsigned face, unsigned palette, const MeterAppearance &appearance);
    void paint(); // The body's colours from look_. The cards' are style()'s.
#if OPENOSC_PLUGINS
    // A plugin's indicator (MeterContext::pluginIndicator) on this layout: look_ is own_ with its colours.
    struct Indicator {
        uint8_t kind = 0;
        bool analog = false, unitAbove = false; // What the top band has under its texts.
        uint32_t rgb = 0;
        bool operator==(const Indicator &o) const { return rgb == o.rgb && kind == o.kind && analog == o.analog && unitAbove == o.unitAbove; }
    };
    void indicate(unsigned kind, uint32_t rgb);
    bool banded() const;
    // Full width: digital, the sign row and what is free above it; analog, the rows above the sign.
    lv_area_t band() const;
    static void drawBand(lv_event_t *event);
    static constexpr int BandMargin = 2, AnalogBand = 4; // Its rows below the sign row; its height on the analog display.
    Indicator indicator_;
    MeterLook own_;
    PluginFace pluginFace_;
#endif
    void layout(bool analog);
    // The DC/AC letters' baseline (screen y) on the digital sign row.
    int signBaseline() const;
    void centre(); // Digital: the digits (and the AC frequency) centred under the sign row.
    void meta(); // Digital: the meta group left of the unit above the digits (or at the edge), the jacks clear of it.
#if defined(OPENOSC_LITE)
    void cards(dmm::Function function, bool beeper, bool currentInput, unsigned focus, const char *unit);
#else
    void cards(dmm::Function function, bool beeper, bool currentInput, unsigned focus, const char *unit, MeterF4 f4 = {});
#endif
    unsigned face_ = 0, palette_ = 0;
    MeterAppearance appearance_;
    MeterLook look_; // In force on the body.
    bool analog_ = false, held_ = false, styled_ = false;
    bool statistics_ = true; // The measurements block has its statistics' rows (or the trend).
#if defined(OPENOSC_LITE)
    bool bar_ = true, largeReading_ = true;
#else
    bool recording_ = false;
    bool bar_ = true, largeReading_ = true, trend_ = false, browsing_ = false, currentLoop_ = false;
    bool qcBand_ = false; // QC check's verdict band: the layout keeps it room (the bar's place) with the bar off too.
    dmm::CurrentLoopSettings loopSettings_; // The bar's and dial's span with currentLoop_ (GitHub #276).
    dmm::TemperatureAxis temperatureAxis_;
#endif
    DataStatus shownState_ = DataStatus::NoData; // Of the reading shown (its row is placed again on a layout).
    bool standalone_ = false; // Centred without a unit (OL, or OPEN in scaled-primary 4-20 mA mode).
    lv_area_t readingBox_{}; // The reading row's box (MeterReading::showRow): the theme's, in its block.
    int detailsWidth_ = 0, detailsX_ = 0; // The jacks' line as meta() left it.
    int readingBottom_ = 0, readingY_ = 0, unitY_ = 0, readingBaseline_ = 0; // centre(): the block's end, showRow's places.
    bool unitMoves_ = false; // The unit beside the digits (or none), not in the sign row.
    int signY_ = 0, holdY_ = 0; // holdY_: analog, HOLD's label's top (screen y). // Digital: the sign row's top (screen y): the sign, the jacks, the meta group, the large unit.
#if !defined(OPENOSC_LITE)
    char mark_ = 0; // The reading's mark on a face with an indicator tube (MeterReading::show).
#endif
    int digits_ = ScreenLayout::Digits; // Digital: the size the reading block holds (ScreenLayout::digitsFor).
    DigitalArrangement digital_;
    AnalogArrangement analogOrder_;
    BlockSpan digitalSpans_[DigitalArrangement::Size], analogSpans_[AnalogArrangement::Size];
};
} // namespace openosc::ui
