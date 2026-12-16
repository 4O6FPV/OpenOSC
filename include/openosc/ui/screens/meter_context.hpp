#pragma once
#include "openosc/measurement/dmm/current_loop.hpp"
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
};
} // namespace openosc::ui
