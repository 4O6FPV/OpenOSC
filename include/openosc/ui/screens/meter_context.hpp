#pragma once
#include "openosc/measurement/dmm/dbm_reference.hpp"
#include "openosc/settings/meter_f4.hpp"
#include "openosc/measurement/dmm/current_loop.hpp"
#include "openosc/measurement/dmm/qc_check.hpp"
#include "openosc/measurement/dmm/session.hpp"
#include "openosc/settings/meter_appearance.hpp"

namespace openosc::ui {
struct MeterContext {
    const dmm::Statistics *statistics = nullptr;
    const dmm::History *history = nullptr;
    const dmm::RelativeReading *relative = nullptr;
    unsigned display = 0;
    bool showStatistics = true;
    unsigned face = 0, palette = 0; // MeterStyles: the reading's typeface and the DMM colours.
    const MeterAppearance *appearance = nullptr; // Per-element overrides (null: none).
    // The hold mode's word for the state pill ("DELAY 5", "WAIT", "A-HOLD": HoldDetector::indicator);
    // null or empty: none (Manual, idle, or the manual/DMM HOLD, which reads "HOLD").
    const char *hold = nullptr;
    bool showBar = true;
    bool recording = false; // CSV logging: " REC" on the state pill.
    dmm::Function selecting = dmm::Function::Unknown; // Being selected (boot, restart): its sign over an empty reading.
    // The ampere-hour counter (Session::charge): shown in the meta row's secondary slot on DC current.
    const dmm::ChargeCounter *charge = nullptr;
    bool showBarUnit = true; // The unit after the bar scale's last number (MeterBar::unit).
    bool largeReading = true;
    uint64_t nowUs = 0; // The packets' clock: the trend's window ends here.
    // The high-voltage warning (GitHub #327, dmm::VoltageWarningState on the reading on the probes now,
    // also under HOLD), and the reading's colour while it shows (MeterPreferences::voltageWarningColor:
    // a named colour, or ColorValue::Inherit for its own).
    bool voltageWarning = false;
    uint8_t warningColor = ColorValue::Inherit;
    const dmm::Result *gauge = nullptr; // Bar, dial and range when Auto-Hold keeps older digits.
    // 4-20 mA current-loop mode (GitHub #276): active when Session::currentLoop() is on for mA DC.
    bool currentLoop = false;
    dmm::CurrentLoopSettings loopSettings{};
    MeterF4 f4{};
    const dmm::TrendArchive *archive = nullptr; // Only while browsing an older interval.
    // QC check (dmm::QcSettings, made by Nikonist): the verdict of the reading now, the limits' text
    // (or what is missing) and the session's counts, for the band in the bar's place and the digits' colour.
    bool qcActive = false;
    dmm::QcVerdict qcVerdict = dmm::QcVerdict::None;
    const char *qcLabel = nullptr;
    const char *qcLimits = nullptr, *qcCounts = nullptr;
    const char *qcTag = nullptr; // "QC ±5%" or "QC Min-Max": the pill after LIVE / HOLD on every DMM view (ScreenHost::qc).
    // A DMM plugin in force (docs/PLUGINS.md; null: none): its name, its result for this reading and its own
    // line. In QC check's place while that is off: the band, or the pill on the analog and trend displays.
    const char *plugin = nullptr, *pluginValue = "", *pluginStatus = "";
#if OPENOSC_PLUGINS
    uint8_t pluginIndicator = 0; // OSC_INDICATOR_*: a bright body or a band at its top, over the user's look.
    // The digits' picture (PluginFace), read while the DMM shows: valid until the next update(). Null: none.
    // Another revision: other digits at the same place.
    const uint8_t *pluginFace = nullptr;
    uint32_t pluginFaceRevision = 0;
    // The plugin's number and unit for the large digits, where its band shows (null: the reading's own). The
    // reading then stands under them.
    const char *pluginDigits = nullptr, *pluginUnit = "";
#endif
    unsigned dbmOhms = dmm::DbmReference::Default; // What an AC voltage's dBm is referred to (GitHub #747).
};
} // namespace openosc::ui
