#pragma once
#include "openosc/settings/meter_f4.hpp"
#include "openosc/measurement/meter_function.hpp"
#include "openosc/measurement/dmm/current_clamp.hpp"
#include "openosc/measurement/dmm/current_loop.hpp"
#include "openosc/measurement/dmm/dbm_reference.hpp"
#if defined(OPENOSC_LITE)
#include "openosc/measurement/dmm/function.hpp"
#endif
#include "openosc/measurement/dmm/hold.hpp"
#include "openosc/measurement/dmm/log_settings.hpp"
#include "openosc/measurement/dmm/temperature.hpp"
#include "openosc/measurement/dmm/voltage_warning.hpp"
#include <cstdint>
#include "openosc/acquisition/analysis.hpp"
#include "openosc/acquisition/readouts.hpp"
#include "openosc/acquisition/record_depths.hpp"
#include "openosc/acquisition/probe_attenuation.hpp"
#include "openosc/settings/meter_appearance.hpp"
#include "openosc/settings/scope_appearance.hpp"
#include "openosc/settings/screen_arrangement.hpp"
#include "openosc/settings/scope_keys.hpp"
#include "openosc/decode/settings.hpp"
#include "openosc/board/current.hpp"

namespace openosc {
struct ScopePreferences {
    uint32_t recordPoints = scope::RecordBudget::Default; // Total of the enabled channels.
    uint32_t enabled[2] = {1, 1}, coupling[2] = {0, 0}, position[2] = {80, 80};
    uint16_t probeNumerator[2] = {1, 1}, probeDenominator[2] = {1, 1};
#if !defined(OPENOSC_LITE)
    scope::ProbeRatio otherProbe[2];
#endif
    // The qualified triggers (GitHub #133, TriggerSettings): files without them read an edge trigger
    // with these defaults. Keep ADC codes, fractions and small choices at their natural widths.
    uint32_t triggerMinimumNs = scope::TriggerSettings{}.minimumNs, triggerMaximumNs = scope::TriggerSettings{}.maximumNs;
    uint32_t triggerHoldoffUs = 0; // TriggerSettings::holdoffUs (GitHub #377); files without it: off.
    uint16_t triggerPosition = 250;
    int8_t triggerLevel = 0, triggerLevel2 = scope::TriggerSettings{}.level2;
    uint8_t triggerSource = 0, triggerEdge = 0, triggerMode = 0;
    uint8_t triggerReject = 1; // TriggerSettings::reject; files without it: on.
    uint8_t triggerType = 0, triggerCondition = uint8_t(scope::TriggerCondition::Greater);
    uint16_t triggerVideoLine = 1; // The Video trigger's line (GitHub #82), in the padding before `measurements`.
    scope::ReadoutSelection measurements;
    uint32_t runMode = 0; // Index into RunModes.
    uint8_t rollAuto = 1, longerRecord = 1; // Flags of one byte: the holdoff took the room, Preferences keeps its size.
    // Settings > Wireless Module > Beeper (GitHub #730, companion::Beeper), in the padding before `interleave`
    // (the meter's bytes went to the dBm reference): the pitch of the meter's own tones in hundreds of hertz
    // and the duty in percent, 0 for the defaults (older files).
    uint8_t beeperPitch = 0, beeperDuty = 0;
    // InterleaveMode: Off/On/Auto. Defaults: ZT706S Auto (its factory rule), ZT703S Off (Auto: MKR's rule).
    uint32_t interleave = board::Current::Features.adcInterleave ? 2 : 0;
    // A service choice (FactoryRecordPolicy: 0 auto, 1 long, 2 compact, 3 mkr) for reading the factory record
    // at the NEXT start (DataAccess::initialize); Reload settings never re-reads the record. Only on
    // outside evidence about an ambiguous record (docs/ZERO_CALIBRATION.md); files without it: auto.
    uint32_t factoryRecordFormat=0;
    // The look only (never the capture, HOLD or the measurements): the blocks' order under the
    // status bar, and the colour scheme with its per-role overrides. Files before them: defaults.
    ScopeArrangement arrangement;
    ScopeAppearance appearance;
#if !defined(OPENOSC_LITE)
    // The protocol decoder (docs/SCOPE_PROTOCOL_DECODERS_PLAN.md): off by default; files before it, or
    // an unreadable "decoder" object: the defaults, the rest of the file as it is.
    decoding::Settings decoder;
#endif
    ScopeKeys keys; // AUTO and the F1-F4 holds on the waveform screen (Settings > Keys & tips > Scope shortcuts).
    // The video trigger's event (bits 0-2) and standard (bit 3), packed into the tail padding so that
    // Preferences does not grow.
    uint8_t triggerVideo = 0;
    uint8_t triggerVideoEvent() const { return triggerVideo & 7; }
    uint8_t triggerVideoStandard() const { return triggerVideo >> 3 & 1; }
    void triggerVideoMode(uint8_t standard, uint8_t event) { triggerVideo = uint8_t((standard & 1) << 3 | (event & 7)); }
    // Each channel's scope::ProbeKind (GitHub #324): bit c set for a current probe on channel c, in the last
    // byte of the tail padding. Files without it: Voltage.
    uint8_t probeKindBits = 0;
    scope::ProbeKind probeKind(unsigned channel) const { return scope::ProbeKind(probeKindBits >> (channel & 1) & 1); }
    void probeKind(unsigned channel, scope::ProbeKind kind) {
        const unsigned bit = 1u << (channel & 1);
        probeKindBits = uint8_t(kind == scope::ProbeKind::Current ? probeKindBits | bit : probeKindBits & ~bit);
    }
    bool valid() const;
};
struct MeterPreferences {
    // display: 0 primary, 1 statistics (MIN/MAX/AVG always shown), 2 trend, 3 analog dial (appended: 0..2 keep their meaning).
    // The first LegacyFaces are those builds before the gas-discharge faces read (GitHub #732).
#if defined(OPENOSC_LITE)
    // LITE draws those alone, and has no trend (displayOffered).
    static constexpr uint32_t Displays = 4, TrendDisplay = 2, Faces = 3, LegacyFaces = 3, Palettes = 3, AnalogDisplay = 3;
#else
    static constexpr uint32_t Displays = 4, Faces = 5, LegacyFaces = 3, Palettes = 3, AnalogDisplay = 3;
#endif
    // One byte each (all are small indices or flags): the 4-20 mA loop settings (GitHub #276) took the bytes.
    uint8_t display = 0, statistics = 1, automatic = 1, range = 0;
    uint8_t bar = 1; // The 0-25 bar graph.
    // Measurement > Diode tones (GitHub #49, dmm::DiodeTones): off by default; boards without the
    // capability always keep it off. Packed with bar, face and palette into one 32-bit word so
    // Preferences keeps its stack budget.
    bool diodeTones = false;
    // Measurement > Function keys > F2 priority (GitHub #521): the function F2 starts on when it is
    // pressed from another key's group. 0 Default (the first, or the last one with Remember function),
    // then Resistance, Continuity, Diode and Capacitance (dmm::Function from Resistance on).
    static constexpr uint8_t F2Priorities = 5;
    uint8_t f2Priority = 0;
    MeterF4 f4;
    uint8_t face = 0, palette = 0; // ui::MeterStyles: IBM/Mono/Segment/Panaplex/Nixie, Dark/Amber/Paper.
    // Measurement > Current clamp (GitHub #741): the clamp on the V jack. In the byte before `rangeFunction`.
    dmm::CurrentClamp::Scale clamp = dmm::CurrentClamp::Off;
    // The Statistics display is offered only with the `statistics` setting off: with it on, Primary
    // already shows MIN/MAX/AVG.
    static constexpr uint32_t StatisticsDisplay = 1;
    static constexpr bool displayOffered(uint32_t display, bool statistics) {
#if defined(OPENOSC_LITE)
        return display < Displays && display != TrendDisplay && !(statistics && display == StatisticsDisplay);
#else
        return display < Displays && !(statistics && display == StatisticsDisplay);
#endif
    }
#if defined(OPENOSC_LITE)
    // A function the DMM measures itself (MeterFunctions index). The full firmware computes the ones after them.
    static constexpr bool functionOffered(uint32_t function) { return function < unsigned(dmm::Function::Temperature); }
#endif
    // The function (MeterFunctions index) the manual `range` was confirmed in; MeterFunctionCount:
    // unknown (files before it) - such a manual range is not restored, Auto still is.
    uint32_t rangeFunction = MeterFunctionCount;
    // Per-element overrides over palette and face (Measurement > Appearance); none: the base look.
    // The reading's font override, when set, is the reading's face; Default: `face`.
    MeterAppearance appearance;
    // Measurement > Session log (GitHub #144): the next session's mode, interval, duration and event
    // band, in the two bytes after `appearance` (dmm::LogSettings). Defaults in files before it; a
    // session itself never outlives a restart.
    dmm::LogSettings log;
    // Measurement > Appearance > Preset (GitHub #68). face, palette and appearance above are always the
    // user's one Custom look; Hybrid shows MeterAppearanceCatalog's constant instead and keeps them, so
    // Custom brings them back. A manual edit while Hybrid shows starts a Custom look from it (custom()).
    static constexpr uint32_t Presets = 2, CustomPreset = 0, HybridPreset = 1;
    uint8_t preset = CustomPreset;
    // The blocks' order under the status bar: the digital faces (display 0..2) and the analog dial
    // (display 3) each keep their own. Files before them: defaults (soft keys at the bottom).
    DigitalArrangement digitalArrangement;
    AnalogArrangement analogArrangement;
    bool barUnit = true; // The engineering unit after the bar scale's last number.
    bool largeReading = true; // Digital digits use the full width, with the unit above.
    // The live trend's window (dmm::History::SpanSeconds index: 10 s .. 24 h; Up/Down on the trend).
    // The first LegacyTrendSpans (10 s .. 1 h) are those builds before 3..24 h read (GitHub #516).
    static constexpr uint8_t TrendSpans = 12, LegacyTrendSpans = 8, DefaultTrendSpan = 2;
    uint8_t trendSpan = DefaultTrendSpan;
    // The dBm reference's preset (PresetCount: the user's own ohms) and those ohms, in the padding before
    // and after `hold` so that Preferences does not grow: dbm().
    uint8_t dbmPreset = uint8_t(dmm::DbmReference{}.preset());
    // How HOLD takes its reading (Measurement > Hold): Manual by default and in files before it. Only
    // the mode and its parameters are kept: a cycle or a snapshot never outlives a restart.
    dmm::HoldSettings hold;
    uint16_t dbmCustom = dmm::DbmReference::DefaultCustom;
    dmm::TemperatureSettings temperature;
    // Measurement > Voltage warning (GitHub #327): the sign over a dangerous voltage, and the reading's
    // colour while it shows: a named colour (ColorCatalog), or ColorValue::Inherit for the reading's own,
    // the default (a colour alone says nothing under a custom look: the sign is the warning).
    static constexpr uint8_t DefaultWarningColor = ColorValue::Inherit;
    dmm::VoltageWarning voltageWarning;
    uint8_t voltageWarningColor = DefaultWarningColor;
    // Measurement > 4-20 mA loop (GitHub #276): span endpoints in tenths, unit, input span, transfer,
    // NAMUR NE43 and which value the large digits show (dmm::CurrentLoopSettings).
    dmm::CurrentLoopSettings currentLoop;
    // Measurement > dBm reference (GitHub #747), kept in dbmPreset and dbmCustom.
    dmm::DbmReference dbm() const {
        dmm::DbmReference reference;
        reference.custom = dbmCustom; reference.choose(dbmPreset);
        return reference;
    }
    void dbm(const dmm::DbmReference &reference) { // Ohms of no preset are the user's own.
        dbmPreset = uint8_t(reference.preset());
        dbmCustom = dbmPreset < dmm::DbmReference::PresetCount ? reference.custom : reference.ohms;
    }
    static constexpr bool warningColorValid(uint8_t color) { return color < ColorCatalog::Swatches || color == ColorValue::Inherit; }
    bool analog() const { return display == AnalogDisplay; } // Which of the two orders shows.
#if defined(OPENOSC_LITE)
    static constexpr bool hybrid() { return false; } // LITE shows the palette and the face alone.
#else
    bool hybrid() const { return preset == HybridPreset; }
#endif
    // The look the DMM shows: Hybrid's constant, or the Custom look.
    unsigned shownPalette() const { return hybrid() ? MeterAppearanceCatalog::HybridPalette : palette; }
    unsigned shownFace() const { return hybrid() ? MeterAppearanceCatalog::HybridFace : face; }
    const MeterAppearance &shownAppearance() const { return hybrid() ? MeterAppearanceCatalog::hybrid() : appearance; }
    // The digits' face as drawn: the Reading font override when set (Hybrid's IBM), else the base face.
    unsigned readingFace() const {
        const auto font = shownAppearance()[MeterRole::Reading].font;
        return font == MeterRoleStyle::Inherit ? shownFace() : font;
    }
    // Before a manual edit: Hybrid becomes the Custom look it shows (the previous Custom is replaced),
    // and the preset Custom. Custom: nothing changes.
#if defined(OPENOSC_LITE)
    static void custom() {}
#else
    void custom() {
        if (!hybrid()) return;
        palette = MeterAppearanceCatalog::HybridPalette; face = MeterAppearanceCatalog::HybridFace;
        appearance = MeterAppearanceCatalog::hybrid(); preset = CustomPreset;
    }
#endif
#if defined(OPENOSC_LITE)
    bool valid() const {
        return displayOffered(display, false) && statistics <= 1 && bar <= 1 && automatic <= 1 && range < 8 && face < Faces && palette < Palettes &&
               preset == CustomPreset && (functionOffered(rangeFunction) || rangeFunction == MeterFunctionCount) && voltageWarning.valid() &&
               warningColorValid(voltageWarningColor) && (board::Current::Features.diodeTones || !diodeTones) && f2Priority < F2Priorities;
    }
#else
    bool valid() const {
        return display < Displays && statistics <= 1 && bar <= 1 && automatic <= 1 && range < 8 && face < Faces && palette < Palettes && preset < Presets &&
               rangeFunction <= MeterFunctionCount && trendSpan < TrendSpans && appearance.valid() && digitalArrangement.valid() && analogArrangement.valid() &&
               hold.valid() && temperature.valid() && log.valid() && voltageWarning.valid() && warningColorValid(voltageWarningColor) &&
               currentLoop.valid() && dbmPreset <= dmm::DbmReference::PresetCount && dmm::DbmReference::inRange(dbmCustom) && (board::Current::Features.diodeTones || !diodeTones) && f2Priority < F2Priorities && clamp < dmm::CurrentClamp::Count;
    }
#endif
};
} // namespace openosc
