#include "openosc/settings/instrument_json.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/settings/arrangement_json.hpp"
#endif
#include "openosc/settings/color_value.hpp"
#include "openosc/settings/scope_appearance_json.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/acquisition/bode.hpp"
#include <cstdio>
#endif
#include <cstring>

namespace openosc {
namespace {
template<class T> bool number(JsonObjectConst object, const char *name, T &value) {
    if (!object.containsKey(name)) return true;
    if (!object[name].is<T>()) return false;
    value = object[name].as<T>();
    return true;
}
template<class T> bool boolean(JsonObjectConst object, const char *name, T &value) {
    if (!object.containsKey(name)) return true;
    if (!object[name].is<bool>()) return false;
    value = object[name].as<bool>();
    return true;
}
template<class T, size_t N> bool choice(JsonObjectConst object, const char *name, T &value,
                               const char *const (&names)[N]) {
    if (!object.containsKey(name)) return true;
    if (!object[name].is<const char *>()) return false;
    for (unsigned i = 0; i < N; ++i)
        if (!std::strcmp(object[name], names[i])) { value = T(i); return true; }
    return false;
}
constexpr const char *couplings[] = {"dc", "ac"}, *edges[] = {"rising", "falling"};
#if !defined(OPENOSC_LITE)
constexpr const char *probeKinds[] = {"voltage", "current"};
static_assert(sizeof probeKinds / sizeof *probeKinds == unsigned(scope::ProbeKind::Count), "a key per probe type");
#endif
constexpr const char *triggerModes[] = {"auto", "normal", "single"};
#if defined(OPENOSC_LITE)
constexpr const char *triggerTypes[] = {"edge", "width", "runt", "transition"};
#else
constexpr const char *triggerTypes[] = {"edge", "width", "runt", "transition", "video"};
constexpr const char *videoStandards[] = {"pal", "ntsc"};
constexpr const char *videoEvents[] = {"any_field", "field_1", "field_2", "any_line", "line"};
#endif
constexpr const char *triggerConditions[] = {"any", "less", "greater", "inside", "outside"};
#if !defined(OPENOSC_LITE)
constexpr const char *junctionSources[] = {"manual", "startup", "live"};
constexpr const char *thermocoupleTypes[] = {"b", "e", "j", "k", "n", "r", "s", "t"};
static_assert(sizeof thermocoupleTypes / sizeof *thermocoupleTypes == unsigned(dmm::ThermocoupleType::Count), "a key per thermocouple type");
// GitHub #641: "thermocouple" is the key absent.
constexpr const char *temperatureSensors[] = {"thermocouple", "pt100", "pt200", "pt500", "pt1000", "pt2000"};
static_assert(sizeof temperatureSensors / sizeof *temperatureSensors == unsigned(dmm::TemperatureSensor::Count), "a key per sensor");
#endif
constexpr const char *factoryRecordFormats[] = {"auto", "long", "compact", "mkr"}; // FactoryRecordPolicy.
constexpr const char *displays[] = {"primary", "statistics", "trend", "analog"};
constexpr const char *faces[] = {"ibm", "mono", "segment"}, *palettes[] = {"dark", "amber", "paper"};
constexpr const char *f2Priorities[] = {"default", "resistance", "continuity", "diode", "capacitance"};
static_assert(sizeof f2Priorities / sizeof *f2Priorities == MeterPreferences::F2Priorities, "a key per F2 priority");
#if !defined(OPENOSC_LITE)
constexpr uint32_t trendSpans[] = {10, 30, 60, 120, 300, 600, 1800, 3600, 10800, 21600, 43200, 86400}; // dmm::History::SpanSeconds.
static_assert(sizeof trendSpans / sizeof *trendSpans == MeterPreferences::TrendSpans, "a span per trend window");
// The trendSpans index in [from, to) of `seconds`; `to` when none.
unsigned trendSpanIndex(uint32_t seconds, unsigned from, unsigned to) {
    while (from < to && trendSpans[from] != seconds) ++from;
    return from;
}
#endif
#if !defined(OPENOSC_LITE)
constexpr const char *presets[] = {"custom", "hybrid"}; // meter.appearance_preset (MeterPreferences::preset).
#endif
// Keep the original F2 and F4 names so existing settings files retain their assignments.
constexpr const char *autoKeys[] = {"quick", "classic"};
#if !defined(OPENOSC_LITE)
constexpr const char *holdNames[] = {"f1_hold", "f2_hold", "f3_hold", "f4_hold"};
constexpr const char *shortcuts[] = {"probe", "coupling", "home_view", "reset_zoom_pan", "trigger_midpoint",
                                     "cursor_settings", "measurements", "acquisition", "record_memory", "recorder",
                                     "interleave_ch1", "decoder",
#if OPENOSC_PLUGINS
                                     "plugin",
#endif
};
#endif
#if defined(OPENOSC_LITE)
static_assert(sizeof autoKeys / sizeof *autoKeys == unsigned(ScopeKeys::Auto::Count));
#else
static_assert(sizeof autoKeys / sizeof *autoKeys == unsigned(ScopeKeys::Auto::Count) &&
              sizeof holdNames / sizeof *holdNames == ScopeKeys::FunctionCount &&
              sizeof shortcuts / sizeof *shortcuts == unsigned(ScopeKeys::Shortcut::Count));
#endif
// Each field stands alone: an unknown name or type, or a destination this board does not offer,
// keeps that field's default, never the reason to drop the rest of the file.
template<class E, size_t N> void option(JsonObjectConst object, const char *name, E &output, const char *const (&names)[N]) {
    uint32_t value = uint32_t(output);
    if (choice(object, name, value, names)) output = E(value);
}
void keys(JsonObjectConst object, ScopeKeys &output) {
    option(object, "auto", output.automatic, autoKeys);
#if !defined(OPENOSC_LITE)
    for (unsigned key = 0; key < ScopeKeys::FunctionCount; ++key) {
        auto shortcut = output.holds[key];
        option(object, holdNames[key], shortcut, shortcuts);
        if (ScopeKeys::available(shortcut)) output.holds[key] = shortcut;
    }
#endif
    output.keepZoom = object["keep_zoom"] | bool(output.keepZoom);
    output.invertScale = object["invert_scale"] | bool(output.invertScale);
    output.keepOffset = object["keep_offset"] | bool(output.keepOffset);
    output.channelMenuCycle = object["channel_menu_cycle"] | bool(output.channelMenuCycle);
    output.allScaleSteps = object["all_scale_steps"] | bool(output.allScaleSteps);
}
static_assert(sizeof displays / sizeof *displays == MeterPreferences::Displays && sizeof faces / sizeof *faces == MeterPreferences::LegacyFaces &&
#if defined(OPENOSC_LITE)
              sizeof palettes / sizeof *palettes == MeterPreferences::Palettes);
#else
              sizeof palettes / sizeof *palettes == MeterPreferences::Palettes && sizeof presets / sizeof *presets == MeterPreferences::Presets);
#endif
#if !defined(OPENOSC_LITE)
// A colour's file text: a named colour by its static key (not copied), Custom as "#rrggbb" (copied
// into the document), Inherit not written.
void color(JsonObject object, const ColorValue &value) {
    if (value.inherit()) return;
    if (!value.isCustom()) { object["color"] = ColorCatalog::swatch(value.index).key; return; }
    char text[ColorText::Capacity];
    if (ColorText::format(value, text, sizeof text)) object["color"] = static_cast<char *>(text);
}
// meter.appearance: {"<role key>": {"color": "<swatch>|#rrggbb", "font": "<font>", "style": "<style>"}}, only the
// overrides. Each field stands alone: an unknown role, value or type is left out (inherited), never
// the reason to drop the rest of the file (older or newer firmware wrote it). Packed: the same names in one
// text, "<role key>": "<swatch>|#rrggbb,<font>,<style>", without the inherited ones. The lists share no name,
// so each says what it is.
MeterRoleStyle packedLook(const char *text, const MeterRoleInfo &info) {
    MeterRoleStyle look;
    for (size_t length; *text; text += length + (text[length] == ',')) {
        length = std::strcspn(text, ",");
        char name[ColorText::Capacity];
        if (length >= sizeof name) continue;
        std::memcpy(name, text, length);
        name[length] = 0;
        const uint8_t font = MeterAppearanceCatalog::find(info.fontKeys, info.fonts, name),
                      style = MeterAppearanceCatalog::find(info.styleKeys, info.styles, name);
        if (font != MeterRoleStyle::Inherit) look.font = font;
        else if (style != MeterRoleStyle::Inherit) look.style = style;
        else if (const auto value = ColorText::parse(name); !value.inherit()) look.setColor(value);
    }
    return look;
}
void appearance(JsonObjectConst object, MeterAppearance &output) {
    for (unsigned i = 0; i < MeterAppearance::Roles; ++i) {
        const auto &info = MeterAppearanceCatalog::role(MeterRole(i));
        const auto role = object[info.key];
        auto &style = output.roles[i];
        if (role.is<const char *>()) style = packedLook(role.as<const char *>(), info);
        if (!role.is<JsonObjectConst>()) continue;
        style.setColor(ColorText::parse(role["color"].as<const char *>())); // A key, "#rrggbb", else Inherit.
        style.font = MeterAppearanceCatalog::find(info.fontKeys, info.fonts, role["font"].as<const char *>());
        style.style = MeterAppearanceCatalog::find(info.styleKeys, info.styles, role["style"].as<const char *>());
    }
}
void appearance(JsonObject meter, const MeterAppearance &values, bool packed) {
    if (!values.custom()) return; // Files without overrides stay as they were.
    auto object = meter.createNestedObject("appearance");
    for (unsigned i = 0; i < MeterAppearance::Roles; ++i) {
        const auto &style = values.roles[i];
        if (style == MeterRoleStyle{}) continue;
        const auto &info = MeterAppearanceCatalog::role(MeterRole(i));
        if (packed) {
            char text[ColorText::Capacity + 24];
            size_t used = ColorText::format(style.colorValue(), text, ColorText::Capacity) ? std::strlen(text) : 0;
            const auto add = [&](const char *name) { used += size_t(std::snprintf(text + used, sizeof text - used, "%s%s", used ? "," : "", name)); };
            if (style.font != MeterRoleStyle::Inherit) add(info.fontKeys[style.font]);
            if (style.style != MeterRoleStyle::Inherit) add(info.styleKeys[style.style]);
            object[info.key] = text; // Copied by the document (a char array).
            continue;
        }
        auto role = object.createNestedObject(info.key);
        color(role, style.colorValue());
        if (style.font != MeterRoleStyle::Inherit) role["font"] = info.fontKeys[style.font];
        if (style.style != MeterRoleStyle::Inherit) role["style"] = info.styleKeys[style.style];
    }
}
// meter.hold: {"mode": "manual|delayed|stable|auto", "delay_ms", "stable_ms", "band_digits", "rearm_digits",
// "min_readings", "zero_digits"}. Each value stands alone against HoldSettings::valid (the editor's and SCPI's check):
// one out of range or of another type keeps its default, never its neighbours or the rest of the file.
// The band and the rearm threshold are one pair (rearm > band): taken together when they fit, else
// each alone where it still fits the other.
void hold(JsonObjectConst object, dmm::HoldSettings &output) {
    dmm::HoldSettings value;
    auto take = [&](const char *name, uint16_t dmm::HoldSettings::*field) {
        if (!object[name].is<uint16_t>()) return;
        auto next = value;
        next.*field = object[name].as<uint16_t>();
        if (next.valid()) value = next;
    };
    dmm::HoldMode mode;
    if (dmm::HoldSettings::fromKey(object["mode"].as<const char *>(), mode)) value.mode = mode;
    take("delay_ms", &dmm::HoldSettings::delayMs);
    take("stable_ms", &dmm::HoldSettings::stableMs);
    take("min_readings", &dmm::HoldSettings::minReadings);
    take("zero_digits", &dmm::HoldSettings::zeroDigits);
    if (object["band_digits"].is<uint16_t>() && object["rearm_digits"].is<uint16_t>()) {
        auto pair = value;
        pair.bandDigits = object["band_digits"].as<uint16_t>();
        pair.rearmDigits = object["rearm_digits"].as<uint16_t>();
        if (pair.valid()) value = pair;
    }
    take("band_digits", &dmm::HoldSettings::bandDigits);
    take("rearm_digits", &dmm::HoldSettings::rearmDigits);
    output = value;
}
void hold(JsonObject meter, const dmm::HoldSettings &values) {
    auto object = meter.createNestedObject("hold");
    object["mode"] = dmm::HoldSettings::key(values.mode);
    object["delay_ms"] = values.delayMs; object["stable_ms"] = values.stableMs;
    object["band_digits"] = values.bandDigits; object["rearm_digits"] = values.rearmDigits;
    object["min_readings"] = values.minReadings; object["zero_digits"] = values.zeroDigits;
}
// meter.log (GitHub #144) as [mode, interval_s, duration_s, threshold_permille], mode 0 interval or 1 event:
// numbers only, the shortest form (the longest file keeps a fifth of the JSON string budget free).
// Each element stands alone against LogSettings' lists (a value outside them, of another type, missing):
// that one keeps its default. Absent (files before it) or not an array: the defaults.
void sessionLog(JsonArrayConst array, dmm::LogSettings &output) {
    dmm::LogSettings value;
    if (array[0].is<uint32_t>() && array[0].as<uint32_t>() < unsigned(dmm::LogMode::Count)) value.mode(dmm::LogMode(array[0].as<uint32_t>()));
    if (array[1].is<uint32_t>()) value.intervalS(array[1].as<uint32_t>());
    if (array[2].is<uint32_t>()) value.durationS(array[2].as<uint32_t>());
    if (array[3].is<uint32_t>()) value.thresholdPermille(array[3].as<uint32_t>());
    output = value;
}
void sessionLog(JsonObject meter, const dmm::LogSettings &values) {
    auto array = meter.createNestedArray("log");
    array.add(unsigned(values.mode())); array.add(values.intervalS()); array.add(values.durationS()); array.add(values.thresholdPermille());
}
#endif
// meter.voltage_warning (GitHub #327) as [enabled, dc_v, ac_v, "<colour key>" | "default"], absent at the
// defaults: the shortest form, as meter.log. "default" is the reading's own colour (ColorValue::Inherit).
// Each element stands alone: a wrong type, a threshold outside VoltageWarning's limits, a custom RGB or
// an unknown name keeps its default.
constexpr const char *ownColor = "default";
void voltageWarning(JsonArrayConst array, MeterPreferences &output) {
    dmm::VoltageWarning value;
    uint8_t color = MeterPreferences::DefaultWarningColor;
    if (array[0].is<bool>()) value.enabled = array[0].as<bool>();
    auto take = [&](unsigned index, uint8_t dmm::VoltageWarning::*field) {
        if (!array[index].is<uint8_t>()) return;
        auto next = value;
        next.*field = array[index].as<uint8_t>();
        if (next.valid()) value = next;
    };
    take(1, &dmm::VoltageWarning::dcVolts);
    take(2, &dmm::VoltageWarning::acVolts);
    if (const char *name = array[3].as<const char *>()) {
        const uint8_t named = ColorCatalog::byKey(name);
        if (!std::strcmp(name, ownColor)) color = ColorValue::Inherit;
        else if (named < ColorCatalog::Swatches) color = named;
    }
    output.voltageWarning = value;
    output.voltageWarningColor = color;
}
void voltageWarning(JsonObject meter, const MeterPreferences &values) {
    if (values.voltageWarning == dmm::VoltageWarning{} && values.voltageWarningColor == MeterPreferences::DefaultWarningColor) return;
    auto array = meter.createNestedArray("voltage_warning");
    array.add(values.voltageWarning.enabled); array.add(values.voltageWarning.dcVolts); array.add(values.voltageWarning.acVolts);
    array.add(values.voltageWarningColor < ColorCatalog::Swatches ? ColorCatalog::swatch(values.voltageWarningColor).key : ownColor);
}
#if !defined(OPENOSC_LITE)
// meter.current_loop (GitHub #276) as [low_tenths, high_tenths, unit, flags], absent at the defaults
// (4-20 mA, linear, 0.0..100.0 %, NAMUR off, mA in the digits). unit: dmm::LoopUnit's index; flags:
// dmm::CurrentLoopSettings' bits (1 0-20 mA, 2 square root, 4 NAMUR NE43, 8 scaled digits, 16 whole
// units). Files of the first prototype have the endpoints only. Each element stands alone: a wrong
// type or out-of-range value keeps its default.
void currentLoop(JsonArrayConst array, dmm::CurrentLoopSettings &output) {
    using S = dmm::CurrentLoopSettings;
    S value;
    auto take = [&](unsigned index, int32_t S::*field) {
        if (!array[index].is<int32_t>()) return;
        const int32_t raw = array[index].as<int32_t>();
        if (raw < S::MinimumTenths || raw > S::MaximumTenths) return;
        value.*field = raw;
    };
    take(0, &S::lowTenths);
    take(1, &S::highTenths);
    if (array[2].is<uint8_t>() && array[2].as<uint8_t>() < unsigned(dmm::LoopUnit::Count)) value.unit = dmm::LoopUnit(array[2].as<uint8_t>());
    if (array[3].is<uint8_t>() && !(array[3].as<uint8_t>() & ~S::KnownFlags)) value.flags = array[3].as<uint8_t>();
    if (value.wholeNumbers()) {
        value.lowTenths = S::roundWhole(value.lowTenths);
        value.highTenths = S::roundWhole(value.highTenths);
    }
    output = value;
}
void currentLoop(JsonObject meter, const dmm::CurrentLoopSettings &values) {
    if (values == dmm::CurrentLoopSettings{}) return;
    auto array = meter.createNestedArray("current_loop");
    array.add(values.lowTenths); array.add(values.highTenths);
    array.add(unsigned(values.unit)); array.add(unsigned(values.flags));
}
// meter.clamp_mv_per_a (GitHub #741): the clamp's output in millivolts per ampere, absent while off. Any
// other value keeps it off.
dmm::CurrentClamp::Scale clamp(JsonVariantConst value) {
    for (unsigned i = 1; i < dmm::CurrentClamp::Count; ++i) {
        const auto scale = dmm::CurrentClamp::Scale(i);
        if (value.is<unsigned>() && value.as<unsigned>() == dmm::CurrentClamp::millivoltsPerAmpere(scale)) return scale;
    }
    return dmm::CurrentClamp::Off;
}
// meter.dbm_ohms (GitHub #747) as [in force, the user's own], absent at the defaults; one key for both keeps
// the file short (PreferencesJson::MaxBytes). Each element stands alone: anything but whole ohms in the range
// keeps its default.
void dbmReference(JsonArrayConst array, MeterPreferences &output) {
    dmm::DbmReference value;
    auto take = [&](unsigned index, uint16_t &ohms) {
        if (array[index].is<uint32_t>() && dmm::DbmReference::inRange(array[index].as<uint32_t>())) ohms = uint16_t(array[index].as<uint32_t>());
    };
    take(0, value.ohms);
    take(1, value.custom);
    output.dbm(value);
}
void dbmReference(JsonObject meter, const MeterPreferences &values) {
    const auto value = values.dbm();
    if (value == dmm::DbmReference{}) return;
    auto array = meter.createNestedArray("dbm_ohms");
    array.add(value.ohms); array.add(value.custom);
}
// scope.decoder: every field optional; an invalid one (type, name, range) keeps the decoder's
// defaults whole, never rejects the file (the decoder is not worth losing the Scope's settings).
// The protocols' own parameters in an object each; LIN's lengths as 64 hex digits (one an ID).
constexpr const char *channels[] = {"ch1", "ch2"}, *parities[] = {"none", "even", "odd", "mark", "space"};
constexpr const char *stops[] = {"1", "1.5", "2"}, *aligns[] = {"gap", "manual"}, *checksums[] = {"classic", "enhanced"};
constexpr const char *canSources[] = {"rxd_ch1", "rxd_ch2", "difference"};
static_assert(sizeof canSources / sizeof *canSources == unsigned(decoding::CanSource::Count), "a key per CAN source");
constexpr const char *rs485Sources[] = {"diff", "ro"};
constexpr const char *smbusPecs[] = {"off", "on", "auto"}; // Settings::smbusPec.
static_assert(sizeof rs485Sources / sizeof *rs485Sources == unsigned(decoding::Rs485Source::Count), "a key per RS-485 source");
template<class T> bool small(JsonObjectConst object, const char *name, T &value) { // A uint8_t/uint16_t field.
    uint32_t v = value;
    if (!number(object, name, v) || v > 0xFFFFu) return false;
    value = T(v);
    return v == value;
}
template<class T, size_t N> bool named(JsonObjectConst object, const char *name, T &value, const char *const (&names)[N], unsigned offset = 0) {
    uint32_t v = uint32_t(value) - offset;
    if (!choice(object, name, v, names)) return false;
    value = T(v + offset);
    return true;
}
bool flag(JsonObjectConst object, const char *name, uint8_t &value) {
    uint32_t v = value;
    if (!boolean(object, name, v)) return false;
    value = uint8_t(v);
    return true;
}
bool lengths(JsonObjectConst lin, decoding::LinSettings &out) {
    if (!lin.containsKey("lengths")) return true;
    if (!lin["lengths"].is<const char *>()) return false;
    const char *text = lin["lengths"];
    if (std::strlen(text) != decoding::LinSettings::Ids) return false;
    for (unsigned id = 0; id < decoding::LinSettings::Ids; ++id) {
        const char c = text[id];
        if (c < '0' || c > '8') return false;
        out.length(id, unsigned(c - '0'));
    }
    return true;
}
// RS-485 / DMX512 (GitHub #163) as [threshold_mv, "diff" | "ro", inverted]: the shortest form the file's
// string budget leaves room for (settings_layout); absent at the defaults.
bool rs485Of(JsonObjectConst object, decoding::Rs485Settings &out) {
    if (!object.containsKey("rs485")) return true;
    const auto a = object["rs485"].as<JsonArrayConst>();
    if (!object["rs485"].is<JsonArrayConst>() || a.size() != 3 || !a[0].is<int32_t>() || !a[1].is<const char *>() || !a[2].is<bool>())
        return false;
    for (unsigned i = 0; i < unsigned(decoding::Rs485Source::Count); ++i)
        if (!std::strcmp(a[1].as<const char *>(), rs485Sources[i])) {
            out.thresholdMv = a[0].as<int32_t>(); out.source = decoding::Rs485Source(i); out.inverted = a[2].as<bool>();
            return true;
        }
    return false;
}
bool protocolsOf(JsonObjectConst object, decoding::Settings &d) {
    const auto part = [&](const char *name) { return object[name].as<JsonObjectConst>(); };
    for (const char *name : {"uart", "i2c", "spi", "lin", "can"})
        if (object.containsKey(name) && !object[name].is<JsonObjectConst>()) return false;
    uint32_t crsfBaud = d.crsfBaud(); // GitHub #704: kept to its step; out of range fails Settings::valid.
    if (!number(object, "crsf_baud", crsfBaud)) return false;
    d.crsfBaud(crsfBaud);
    auto uart = part("uart"), i2c = part("i2c"), spi = part("spi"), lin = part("lin"), can = part("can");
    return number(uart, "baud", d.uart.baud) && small(uart, "bits", d.uart.dataBits) && named(uart, "parity", d.uart.parity, parities) &&
           named(uart, "stop", d.uart.stopHalfBits, stops, 2) && flag(uart, "msb_first", d.uart.msbFirst) &&
           flag(uart, "inverted", d.uart.inverted) && flag(uart, "ascii", d.uart.ascii) &&
           number(uart, "rs232_threshold_mv", d.uart.rs232ThresholdMv) &&
           named(i2c, "sda", d.i2c.sdaChannel, channels) &&
           named(spi, "sclk", d.spi.clockChannel, channels) && small(spi, "mode", d.spi.mode) && small(spi, "bits", d.spi.bits) &&
           flag(spi, "msb_first", d.spi.msbFirst) && named(spi, "align", d.spi.manual, aligns) && number(spi, "gap_ns", d.spi.gapNs) &&
           number(spi, "manual_start", d.spi.manualStart) && number(lin, "baud", d.lin.baud) &&
           named(lin, "checksum", d.lin.enhanced, checksums) && lengths(lin, d.lin) && number(can, "bitrate", d.can.bitrate) &&
           small(can, "sample_point", d.can.samplePointPermille) && named(can, "source", d.can.source, canSources) &&
           number(can, "difference_mv", d.can.differenceMv) && number(can, "data_bitrate", d.can.dataBitrate) &&
           small(can, "data_sample_point", d.can.dataSamplePointPermille) && rs485Of(object, d.rs485) &&
           flag(object, "sbus_normal", d.sbusNormal) && flag(object, "dshot_bidirectional", d.dshotBidirectional) &&
           flag(object, "dcf77_inverted", d.dcf77Inverted) && flag(object, "dcf77_carrier", d.dcf77Carrier) &&
           flag(object, "sdi12_normal", d.sdi12Normal) && named(object, "smbus_pec", d.smbusPec, smbusPecs) &&
           small(object, "swd_turnaround", d.swdTurnaround) && flag(object, "swd_data_phase", d.swdDataPhase);
}
void decoder(JsonObjectConst object, decoding::Settings &output) {
    using decoding::Protocols;
    decoding::Settings d;
    uint32_t protocol = uint32_t(d.protocol), view = uint32_t(d.view), update = uint32_t(d.update);
    // A file from before the Auto hysteresis with its hysteresis_mv: that value stays in force (Manual).
    uint32_t hysteresis = uint32_t(object.containsKey("hysteresis_mv") ? decoding::Hysteresis::Manual : d.hysteresis);
    static constexpr const char *protocols[] = {"off", "uart", "i2c", "spi", "lin", "can", "rs232", "rs485", "dmx512", "onewire", "modbus", "ws2812", "ir", "mdio", "mavlink", "sbus", "crsf", "dshot", "dcf77", "sdi12", "smbus", "swd", "cjtag", "i3c", "midi"};
    static constexpr const char *views[] = {"annotations", "split", "table"}, *updates[] = {"complete", "live"};
    static constexpr const char *hysteresisModes[] = {"auto", "manual"};
    static_assert(sizeof hysteresisModes / sizeof *hysteresisModes == unsigned(decoding::Hysteresis::Count));
    static_assert(sizeof protocols / sizeof *protocols == unsigned(decoding::Protocol::Count) &&
                  sizeof views / sizeof *views == unsigned(decoding::View::Count) && sizeof updates / sizeof *updates == unsigned(decoding::Update::Count));
    bool ok = boolean(object, "enabled", d.enabled) && choice(object, "protocol", protocol, protocols) && choice(object, "view", view, views) &&
              choice(object, "update", update, updates) && choice(object, "hysteresis", hysteresis, hysteresisModes) &&
              number(object, "channel", d.channel) &&
              number(object, "hysteresis_mv", d.hysteresisMv) && number(object, "min_pulse_ns", d.minPulseNs) && protocolsOf(object, d);
    if (ok && object.containsKey("threshold_mv")) {
        const auto t = object["threshold_mv"].as<JsonArrayConst>();
        ok = t.size() == 2 && t[0].is<int32_t>() && t[1].is<int32_t>();
        if (ok) { d.thresholdMv[0] = t[0]; d.thresholdMv[1] = t[1]; }
    }
    d.protocol = decoding::Protocol(protocol); d.view = decoding::View(view); d.update = decoding::Update(update);
    d.hysteresis = decoding::Hysteresis(hysteresis);
    if (d.update == decoding::Update::Live && !Protocols::liveAvailable()) d.update = decoding::Update::Complete;
    if (!Protocols::available(d.protocol)) d.enabled = 0; // "off": nothing decoded.
    if (ok && d.valid()) output = d;
}
void encodeDecoder(JsonObject scope, const decoding::Settings &d) {
    auto object = scope.createNestedObject("decoder");
    object["enabled"] = bool(d.enabled); object["protocol"] = decoding::Protocols::key(d.protocol);
    object["view"] = decoding::Protocols::viewKey(d.view); object["update"] = decoding::Protocols::updateKey(d.update);
    object["channel"] = d.channel;
    auto t = object.createNestedArray("threshold_mv"); t.add(d.thresholdMv[0]); t.add(d.thresholdMv[1]);
    object["hysteresis"] = decoding::Protocols::hysteresisKey(d.hysteresis);
    object["hysteresis_mv"] = d.hysteresisMv; object["min_pulse_ns"] = d.minPulseNs;
    auto uart = object.createNestedObject("uart");
    uart["baud"] = d.uart.baud; uart["bits"] = d.uart.dataBits; uart["parity"] = parities[d.uart.parity];
    uart["stop"] = stops[d.uart.stopHalfBits - 2]; uart["msb_first"] = bool(d.uart.msbFirst); uart["inverted"] = bool(d.uart.inverted);
    if (d.uart.ascii) uart["ascii"] = true;
    if (d.uart.rs232ThresholdMv) uart["rs232_threshold_mv"] = d.uart.rs232ThresholdMv;
    object.createNestedObject("i2c")["sda"] = channels[d.i2c.sdaChannel];
    auto spi = object.createNestedObject("spi");
    spi["sclk"] = channels[d.spi.clockChannel]; spi["mode"] = d.spi.mode; spi["bits"] = d.spi.bits;
    spi["msb_first"] = bool(d.spi.msbFirst); spi["align"] = aligns[d.spi.manual]; spi["gap_ns"] = d.spi.gapNs;
    spi["manual_start"] = d.spi.manualStart;
    auto lin = object.createNestedObject("lin");
    lin["baud"] = d.lin.baud; lin["checksum"] = checksums[d.lin.enhanced];
    char text[decoding::LinSettings::Ids + 1];
    for (unsigned id = 0; id < decoding::LinSettings::Ids; ++id) text[id] = char('0' + d.lin.length(id));
    text[decoding::LinSettings::Ids] = 0;
    lin["lengths"] = text; // Copied by the document (a char array, not a literal).
    auto can = object.createNestedObject("can");
    can["bitrate"] = d.can.bitrate; can["sample_point"] = d.can.samplePointPermille;
    can["source"] = canSources[unsigned(d.can.source)]; can["difference_mv"] = d.can.differenceMv;
    can["data_bitrate"] = d.can.dataBitrate; can["data_sample_point"] = d.can.dataSamplePointPermille;
    if (d.sbusNormal) object["sbus_normal"] = true;
    if (d.crsfBaudUnits != decoding::Settings().crsfBaudUnits) object["crsf_baud"] = d.crsfBaud();
    if (d.dshotBidirectional) object["dshot_bidirectional"] = true;
    if (d.dcf77Inverted) object["dcf77_inverted"] = true;
    if (d.dcf77Carrier) object["dcf77_carrier"] = true;
    if (d.sdi12Normal) object["sdi12_normal"] = true;
    if (d.swdTurnaround != decoding::Settings().swdTurnaround) object["swd_turnaround"] = d.swdTurnaround;
    if (d.swdDataPhase) object["swd_data_phase"] = true;
    if (d.smbusPec != decoding::Settings().smbusPec) object["smbus_pec"] = smbusPecs[d.smbusPec % 3u];
    if (d.rs485 == decoding::Rs485Settings()) return; // Written only once changed: the file's budget.
    auto rs485 = object.createNestedArray("rs485");
    rs485.add(d.rs485.thresholdMv); rs485.add(rs485Sources[unsigned(d.rs485.source)]); rs485.add(bool(d.rs485.inverted));
}
// scope.bode (GitHub #124): the Bode setup, written only when it differs from the defaults. Each field
// stands alone (as scope.keys): a missing or damaged one keeps its default, the rest of the file kept.
// The frequencies in hertz, one of BodePreferences::Steps, or "limit" (the drive's highest sine); the
// lists by their values; the Custom drive's codes as a [low, high] pair.
constexpr const char *bodeDrives[] = {"gen", "dedicated", "low", "high", "custom"}; // ui::BodeDrive.
static_assert(sizeof bodeDrives / sizeof *bodeDrives == BodePreferences::Drives);
using BodeChoices = scope::BodeSettings;
static_assert(sizeof BodeChoices::PointsChoices / sizeof *BodeChoices::PointsChoices == BodePreferences::Densities &&
              sizeof BodeChoices::SettleChoices / sizeof *BodeChoices::SettleChoices == BodePreferences::Settles &&
              sizeof BodeChoices::AverageChoices / sizeof *BodeChoices::AverageChoices == BodePreferences::Averages);
void bodeFrequency(JsonObjectConst object, const char *name, uint8_t &index) {
    const auto value = object[name];
    if (value.is<const char *>() && !std::strcmp(value.as<const char *>(), "limit")) { index = BodePreferences::Limit; return; }
    if (!value.is<uint32_t>()) return;
    for (uint8_t i = 0; i < BodePreferences::StepCount; ++i)
        if (BodePreferences::Steps[i] == uint64_t(value.as<uint32_t>()) * 1000) { index = i; return; }
}
template<size_t N> void bodeChoice(JsonObjectConst object, const char *name, uint8_t &index, const uint32_t (&values)[N]) {
    if (!object[name].is<uint32_t>()) return;
    for (uint8_t i = 0; i < N; ++i) if (values[i] == object[name].as<uint32_t>()) { index = i; return; }
}
void bode(JsonObjectConst object, BodePreferences &output) {
    BodePreferences b;
    bodeFrequency(object, "start_hz", b.start);
    bodeFrequency(object, "stop_hz", b.stop);
    bodeChoice(object, "points_per_decade", b.density, BodeChoices::PointsChoices);
    bodeChoice(object, "settle_ms", b.settle, BodeChoices::SettleChoices);
    bodeChoice(object, "averages", b.averages, BodeChoices::AverageChoices);
    option(object, "drive", b.drive, bodeDrives);
    const auto codes = object["custom_codes"].as<JsonArrayConst>();
    if (codes.size() == 2 && codes[0].is<uint32_t>() && codes[1].is<uint32_t>() &&
        BodePreferences::codes(codes[0].as<uint32_t>(), codes[1].as<uint32_t>())) {
        b.customLow = uint16_t(codes[0].as<uint32_t>()); b.customHigh = uint16_t(codes[1].as<uint32_t>());
    }
    output = b;
}
void encodeBode(JsonObject scope, const BodePreferences &b) {
    if (b == BodePreferences{}) return;
    auto object = scope.createNestedObject("bode");
    const auto frequency = [&](const char *name, uint8_t index) {
        if (index < BodePreferences::StepCount) object[name] = uint32_t(BodePreferences::Steps[index] / 1000);
        else object[name] = "limit";
    };
    frequency("start_hz", b.start); frequency("stop_hz", b.stop);
    object["points_per_decade"] = BodeChoices::PointsChoices[b.density];
    object["settle_ms"] = BodeChoices::SettleChoices[b.settle];
    object["averages"] = BodeChoices::AverageChoices[b.averages];
    object["drive"] = bodeDrives[b.drive];
    auto codes = object.createNestedArray("custom_codes"); codes.add(b.customLow); codes.add(b.customHigh);
}
#endif
}
bool InstrumentJson::parse(JsonObjectConst scope, JsonObjectConst meter, Preferences &output) {
    auto &s = output.scope;
    // "record_points" is the total of the enabled channels. Files before it stored "samples", a
    // depth per channel (4..65536); it migrates to the smallest budget keeping at least that depth.
    uint32_t legacySamples = 0;
    const bool budget = scope.containsKey("record_points"), legacy = !budget && scope.containsKey("samples");
    if ((budget && !number(scope, "record_points", s.recordPoints)) || (legacy && !number(scope, "samples", legacySamples)) ||
        (legacy && (legacySamples < 4 || legacySamples > 65536 || (legacySamples & 3)))) return false;
    uint32_t legacyInterleave = 0;
    if (!boolean(scope, "interleave", legacyInterleave)) return false;
    // interleave_mode (InterleaveMode: 0 Off, 1 On, 2 Auto). Without it: the ZT706S Auto (its old
    // boolean was ignored), the ZT703S the old boolean (Off or On).
    s.interleave = board::Current::Features.adcInterleave ? 2 : legacyInterleave;
    if (!number(scope, "interleave_mode", s.interleave)) return false;
#ifdef OPENOSC_GD32H737
    // A replacement MCU inherits the external disk. STM32 profile IDs have different meanings here.
    s.runMode = 0;
    if (!number(scope, "run_mode_gd32", s.runMode)) return false;
    if (s.recordPoints == 262144 || s.recordPoints == 524288) s.recordPoints = scope::RecordBudget::Maximum;
#else
    if (!(scope.containsKey("run_mode") ? number(scope,"run_mode",s.runMode) : boolean(scope,"high_performance",s.runMode))) return false;
#endif
    if (!boolean(scope,"roll_auto",s.rollAuto) ||
        !boolean(scope, "longer_record", s.longerRecord) ||
        !choice(scope, "factory_record_format", s.factoryRecordFormat, factoryRecordFormats) ||
        !choice(meter, "display", output.meter.display, displays) ||
        !boolean(meter, "large_reading", output.meter.largeReading) ||
        !boolean(meter, "remember_function", output.meterRememberFunction) ||
        !choice(meter, "f2_priority", output.meter.f2Priority, f2Priorities) ||
        !boolean(meter, "statistics", output.meter.statistics) || !boolean(meter, "bar_graph", output.meter.bar) ||
        !boolean(meter, "bar_scale_unit", output.meter.barUnit) || !boolean(meter,"auto",output.meter.automatic) ||
        !number(meter,"range_index",output.meter.range) || !choice(meter, "face", output.meter.face, faces) ||
#if defined(OPENOSC_LITE)
        !choice(meter, "palette", output.meter.palette, palettes)) return false;
#else
        !choice(meter, "palette", output.meter.palette, palettes) || !choice(meter, "appearance_preset", output.meter.preset, presets)) return false;
#endif
#if !defined(OPENOSC_LITE)
    // meter.face is one of the LegacyFaces: builds before the gas-discharge faces refuse the file for any other
    // value. A tube face is written there as Segment and in the optional meter.tube, which they ignore:
    // 1 Panaplex, 2 Nixie. The number keeps the longest file within MaxBytes. The key counts only with the
    // Segment it stands for; an unknown value keeps Segment (GitHub #732).
    if (output.meter.face == MeterPreferences::LegacyFaces - 1) {
        const unsigned tube = meter["tube"] | 0u;
        if (tube <= MeterPreferences::Faces - MeterPreferences::LegacyFaces) output.meter.face = uint8_t(output.meter.face + tube);
    }
#endif
#if !defined(OPENOSC_LITE)
    // Old files and unrecognised values keep both F4 functions available.
    output.meter.f4.temperature = meter["f4_temperature"] | true;
    output.meter.f4.currentLoop = meter["f4_current_loop"] | true;
#endif
    // A Statistics display saved with the statistics on (no longer offered) opens as Primary.
    if (!MeterPreferences::displayOffered(output.meter.display, output.meter.statistics)) output.meter.display = 0;
#if !defined(OPENOSC_LITE)
    if (meter["appearance"].is<JsonObjectConst>()) appearance(meter["appearance"].as<JsonObjectConst>(), output.meter.appearance);
    // Files before the preset (GitHub #68): choosing Hybrid wrote its look over the Custom one. That exact
    // look is Hybrid, its Custom the base (the one before it is gone); any other look stays the Custom.
    // Only here: a file with the key keeps a Custom equal to Hybrid as Custom.
    auto &look = output.meter;
    if (!meter.containsKey("appearance_preset") && look.palette == MeterAppearanceCatalog::HybridPalette &&
        look.face == MeterAppearanceCatalog::HybridFace && look.appearance == MeterAppearanceCatalog::hybrid()) {
        look.preset = MeterPreferences::HybridPreset;
        look.appearance = MeterAppearance();
    }
    // meter.trend_span_s: the live trend's window in seconds, one of trendSpans (files before it: 1 min).
    // A 3..24 h window is written there as 1 h, which builds before it read (they refuse the file for
    // any other value), and exactly in the optional meter.trend_span_long_s, which they ignore. That
    // key counts only with the 1 h it stands for; an unknown value keeps the 1 h (GitHub #516).
    if (meter.containsKey("trend_span_s")) {
        if (!meter["trend_span_s"].is<uint32_t>()) return false;
        const unsigned index = trendSpanIndex(meter["trend_span_s"].as<uint32_t>(), 0, MeterPreferences::TrendSpans);
        if (index == MeterPreferences::TrendSpans) return false;
        output.meter.trendSpan = uint8_t(index);
        if (index == MeterPreferences::LegacyTrendSpans - 1 && meter["trend_span_long_s"].is<uint32_t>()) {
            const unsigned longer = trendSpanIndex(meter["trend_span_long_s"].as<uint32_t>(), MeterPreferences::LegacyTrendSpans,
                                                   MeterPreferences::TrendSpans);
            if (longer < MeterPreferences::TrendSpans) output.meter.trendSpan = uint8_t(longer);
        }
    }
    if (meter["hold"].is<JsonObjectConst>()) hold(meter["hold"].as<JsonObjectConst>(), output.meter.hold);
    if (meter["log"].is<JsonArrayConst>()) sessionLog(meter["log"].as<JsonArrayConst>(), output.meter.log);
#endif
    if (meter["voltage_warning"].is<JsonArrayConst>()) voltageWarning(meter["voltage_warning"].as<JsonArrayConst>(), output.meter);
#if !defined(OPENOSC_LITE)
    if (meter["current_loop"].is<JsonArrayConst>()) currentLoop(meter["current_loop"].as<JsonArrayConst>(), output.meter.currentLoop);
    output.meter.clamp = clamp(meter["clamp_mv_per_a"]);
    dbmReference(meter["dbm_ohms"].as<JsonArrayConst>(), output.meter);
#endif
    // meter.diode_tones (GitHub #49): only on a board with the capability; a wrong type keeps it off.
    if (board::Current::Features.diodeTones && meter["diode_tones"].is<bool>()) output.meter.diodeTones = meter["diode_tones"].as<bool>();
#if !defined(OPENOSC_LITE)
    if (const auto temperature = meter["temperature"].as<JsonObjectConst>(); !temperature.isNull()) {
        dmm::TemperatureSettings settings;
        uint32_t fahrenheit = 0, mcuSensor = 0;
        if (number(temperature, "junction_deci_c", settings.junctionDeciC) &&
            boolean(temperature, "fahrenheit", fahrenheit) && settings.valid()) {
            boolean(temperature, "mcu_sensor", mcuSensor);
            // The old MCU option followed the sensor live. A named source takes precedence.
            uint32_t source = unsigned(mcuSensor ? dmm::JunctionSource::McuLive : dmm::JunctionSource::Manual);
            uint32_t type = unsigned(dmm::ThermocoupleType::K);
            choice(temperature, "source", source, junctionSources);
            if (temperature.containsKey("type")) {
                const auto key = temperature["type"].as<JsonString>();
                char letter = key.size() == 1 ? key.c_str()[0] : '\0';
                if (letter >= 'A' && letter <= 'Z') letter = char(letter - 'A' + 'a');
                type = 0;
                while (type < unsigned(dmm::ThermocoupleType::Count) && thermocoupleTypes[type][0] != letter) ++type;
                // A damaged type must not make the saved junction active with a different curve.
                if (type == unsigned(dmm::ThermocoupleType::Count)) {
                    type = unsigned(dmm::ThermocoupleType::K);
                    source = unsigned(dmm::JunctionSource::Manual);
                    settings.junctionDeciC = dmm::TemperatureSettings::Unset;
                }
            }
            settings.fahrenheit = fahrenheit != 0;
            settings.source = dmm::JunctionSource(source);
            settings.type = dmm::ThermocoupleType(type);
            // The RTD (GitHub #641), absent in older files: an unknown sensor or lead resistance is
            // dropped (a thermocouple, no lead), the rest still loads.
            uint32_t sensor = unsigned(dmm::TemperatureSensor::Thermocouple);
            if (choice(temperature, "sensor", sensor, temperatureSensors)) settings.sensor = dmm::TemperatureSensor(sensor);
            uint8_t lead = 0;
            if (number(temperature, "lead_centi_ohm", lead)) settings.leadCentiOhms = lead;
            // The reading offset (GitHub #608): a wrong type or a value out of its range is no offset.
            int32_t offset = 0;
            if (number(temperature, "offset_deci_c", offset) && dmm::TemperatureSettings::offsetInRange(offset))
                settings.offsetDeciC = int8_t(offset);
            output.meter.temperature = settings;
        }
    }
    arrangement(meter, "arrangement_digital", output.meter.digitalArrangement);
    arrangement(meter, "arrangement_analog", output.meter.analogArrangement);
    arrangement(scope, "arrangement", s.arrangement);
#endif
    if (scope["appearance"].is<JsonObjectConst>()) ScopeAppearanceJson::parse(scope["appearance"].as<JsonObjectConst>(), s.appearance);
#if !defined(OPENOSC_LITE)
    if (scope["decoder"].is<JsonObjectConst>()) decoder(scope["decoder"].as<JsonObjectConst>(), s.decoder);
#endif
    if (scope["keys"].is<JsonObjectConst>()) keys(scope["keys"].as<JsonObjectConst>(), s.keys);
#if !defined(OPENOSC_LITE)
    if (scope["bode"].is<JsonObjectConst>()) bode(scope["bode"].as<JsonObjectConst>(), output.bode);
#endif
    // An older file without a range owner leaves it unknown.
    if (!readFunction(meter, "range_function", "range_function_exact", output.meter.rangeFunction)) return false;
    if (scope.containsKey("channels")) {
        const auto channels = scope["channels"].as<JsonArrayConst>();
        if (channels.size() != 2) return false;
        for (unsigned c = 0; c < 2; ++c) {
            if (!channels[c].is<JsonObjectConst>()) return false;
            const auto channel = channels[c].as<JsonObjectConst>();
            if (!boolean(channel, "enabled", s.enabled[c]) || !choice(channel, "coupling", s.coupling[c], couplings) ||
                !number(channel, "position", s.position[c]) || !number(channel, "probe_numerator", s.probeNumerator[c]) ||
                !number(channel, "probe_denominator", s.probeDenominator[c])) return false;
#if !defined(OPENOSC_LITE)
            auto kind = scope::ProbeKind::Voltage;
            option(channel, "probe_type", kind, probeKinds); // Unknown (a newer type): Voltage.
            s.probeKind(c, kind);
            // Older files have only the active ratio. A damaged optional pair leaves it intact.
            const auto other = channel["other_probe"].as<JsonArrayConst>();
            if (other.size() == 2 && other[0].is<uint16_t>() && other[1].is<uint16_t>()) {
                const scope::ProbeRatio ratio{other[0].as<uint16_t>(), other[1].as<uint16_t>()};
                if (ratio.valid()) s.otherProbe[c] = ratio;
            }
#endif
        }
    }
    if (scope.containsKey("trigger")) {
        if (!scope["trigger"].is<JsonObjectConst>()) return false;
        const auto trigger = scope["trigger"].as<JsonObjectConst>();
#if !defined(OPENOSC_LITE)
        uint8_t videoStandard = s.triggerVideoStandard(), videoEvent = s.triggerVideoEvent();
#endif
        if (!number(trigger, "source", s.triggerSource) || !number(trigger, "level_codes", s.triggerLevel) ||
            !number(trigger,"position_permille",s.triggerPosition) || !boolean(trigger,"noise_reject",s.triggerReject) ||
            !choice(trigger, "edge", s.triggerEdge, edges) || !choice(trigger, "mode", s.triggerMode, triggerModes) ||
#if defined(OPENOSC_LITE)
            !choice(trigger, "condition", s.triggerCondition, triggerConditions) ||
#else
            !choice(trigger, "type", s.triggerType, triggerTypes) || !choice(trigger, "condition", s.triggerCondition, triggerConditions) ||
#endif
            !number(trigger, "level_2_codes", s.triggerLevel2) || !number(trigger, "minimum_ns", s.triggerMinimumNs) ||
#if defined(OPENOSC_LITE)
            !number(trigger, "maximum_ns", s.triggerMaximumNs) || !number(trigger, "holdoff_us", s.triggerHoldoffUs))
            return false;
        option(trigger, "type", s.triggerType, triggerTypes); // The full firmware's Video: the default.
#else
            !number(trigger, "maximum_ns", s.triggerMaximumNs) || !number(trigger, "holdoff_us", s.triggerHoldoffUs) ||
            !choice(trigger, "video_standard", videoStandard, videoStandards) ||
            !choice(trigger, "video_event", videoEvent, videoEvents) || !number(trigger, "video_line", s.triggerVideoLine))
            return false;
        s.triggerVideoMode(videoStandard, videoEvent);
#endif
    }
    if (scope.containsKey("measurements")) {
        const auto measurements = scope["measurements"].as<JsonArrayConst>();
        if (measurements.size()!=2) return false;
        if (measurements[0].is<uint32_t>() && measurements[1].is<uint32_t>()) {
            for (auto &channel : s.measurements.values) {
                channel[0]=measurements[0]; channel[1]=measurements[1];
                channel[2]=channel[3]=unsigned(scope::Measurement::Off);
            }
        } else for (unsigned c=0; c<2; ++c) {
            const auto channel=measurements[c].as<JsonArrayConst>();
            if (channel.size()!=scope::ReadoutSelection::PerChannel) return false;
            for (unsigned i=0; i<scope::ReadoutSelection::PerChannel; ++i) {
                if (!channel[i].is<uint32_t>()) return false;
                s.measurements.values[c][i]=channel[i];
            }
        }
    }
    if (scope.containsKey("measure_basis")) {
        const char *basis=scope["measure_basis"] | "";
        if (!std::strcmp(basis,"screen")) s.measurements.basis=scope::ReadoutBasis::Screen;
        else if (!std::strcmp(basis,"record")) s.measurements.basis=scope::ReadoutBasis::Record;
        else return false;
    }
    if (scope.containsKey("measure_short_window_counter")) { // GitHub #171; absent (older files): Off.
        if (!scope["measure_short_window_counter"].is<bool>()) return false;
        s.measurements.shortWindowCounter=scope["measure_short_window_counter"].as<bool>();
    }
    if (legacy) s.recordPoints = scope::RecordBudget::covering(legacySamples, scope::RecordBudget::channels(s.enabled[0], s.enabled[1]));
    return s.valid() && output.meter.valid();
}
void InstrumentJson::encode(JsonObject scope, JsonObject meter, const Preferences &values, bool packed) {
    const auto &s = values.scope;
    scope["record_points"] = s.recordPoints;
#ifdef OPENOSC_GD32H737
    scope["run_mode_gd32"] = s.runMode;
#else
    scope["run_mode"] = s.runMode;
#endif
    scope["roll_auto"]=bool(s.rollAuto);
    if (!s.longerRecord) scope["longer_record"] = false;
    scope["interleave"]=s.interleave == 1;
    // Both: older ZT703S firmware reads only the boolean, so Auto reaches it as Off.
    if (board::Current::Features.interleaveControl()) scope["interleave_mode"] = s.interleave;
    if (s.factoryRecordFormat) scope["factory_record_format"] = factoryRecordFormats[s.factoryRecordFormat]; // Absent: auto.
    auto channels = scope.createNestedArray("channels");
    for (unsigned c = 0; c < 2; ++c) {
        auto channel = channels.createNestedObject();
        channel["enabled"] = bool(s.enabled[c]); channel["coupling"] = couplings[s.coupling[c]];
        channel["position"] = s.position[c]; channel["probe_numerator"] = s.probeNumerator[c];
        channel["probe_denominator"] = s.probeDenominator[c];
#if !defined(OPENOSC_LITE)
        if (s.probeKind(c) != scope::ProbeKind::Voltage) channel["probe_type"] = probeKinds[unsigned(s.probeKind(c))]; // Absent: voltage.
        if (s.otherProbe[c].numerator) {
            auto other = channel.createNestedArray("other_probe");
            other.add(s.otherProbe[c].numerator);
            other.add(s.otherProbe[c].denominator);
        }
#endif
    }
    auto trigger = scope.createNestedObject("trigger");
    trigger["source"] = s.triggerSource; trigger["edge"] = edges[s.triggerEdge];
    trigger["mode"] = triggerModes[s.triggerMode]; trigger["level_codes"] = s.triggerLevel;
    trigger["position_permille"]=s.triggerPosition;
    trigger["noise_reject"]=bool(s.triggerReject);
    trigger["type"] = triggerTypes[s.triggerType]; trigger["condition"] = triggerConditions[s.triggerCondition];
    trigger["level_2_codes"] = s.triggerLevel2;
    trigger["minimum_ns"] = s.triggerMinimumNs; trigger["maximum_ns"] = s.triggerMaximumNs;
    if (s.triggerHoldoffUs) trigger["holdoff_us"] = s.triggerHoldoffUs; // Off is not written.
#if !defined(OPENOSC_LITE)
    if (s.triggerVideo || s.triggerVideoLine != 1) { // Written only when changed from the defaults.
        trigger["video_standard"] = videoStandards[s.triggerVideoStandard()]; trigger["video_event"] = videoEvents[s.triggerVideoEvent() % 5];
        trigger["video_line"] = s.triggerVideoLine;
    }
#endif
    auto measurements = scope.createNestedArray("measurements");
    for (const auto &channel : s.measurements.values) {
        auto row=measurements.createNestedArray();
        for (auto value : channel) row.add(value);
    }
    scope["measure_basis"] = s.measurements.basis==scope::ReadoutBasis::Record ? "record" : "screen";
    if (s.measurements.shortWindowCounter) scope["measure_short_window_counter"] = true; // Only On.
#if !defined(OPENOSC_LITE)
    arrangement(scope, "arrangement", s.arrangement);
#endif
    ScopeAppearanceJson::encode(scope, s.appearance);
#if !defined(OPENOSC_LITE)
    encodeDecoder(scope, s.decoder);
#endif
    auto keys = scope.createNestedObject("keys");
    keys["auto"] = autoKeys[unsigned(s.keys.automatic)];
#if !defined(OPENOSC_LITE)
    for (unsigned key = 0; key < ScopeKeys::FunctionCount; ++key) {
        const auto shortcut = s.keys.destination(key);
        // Keep the original file layout until a new binding is actually used.
        if ((key == ScopeKeys::F1 || key == ScopeKeys::F3) && shortcut == ScopeKeys::Defaults[key]) continue;
        keys[holdNames[key]] = shortcuts[unsigned(shortcut)];
    }
#endif
    if (s.keys.keepZoom) keys["keep_zoom"] = true;
    if (s.keys.invertScale) keys["invert_scale"] = true;
    if (s.keys.keepOffset) keys["keep_offset"] = true;
    if (s.keys.channelMenuCycle) keys["channel_menu_cycle"] = true;
    if (s.keys.allScaleSteps) keys["all_scale_steps"] = true; // GitHub #649: absent while off.
#if !defined(OPENOSC_LITE)
    encodeBode(scope, values.bode);
#endif
    meter["display"] = displays[values.meter.display]; meter["statistics"] = bool(values.meter.statistics); meter["bar_graph"] = bool(values.meter.bar);
    meter["large_reading"] = values.meter.largeReading;
#if !defined(OPENOSC_LITE)
    if (!values.meter.f4.temperature) meter["f4_temperature"] = false;
    if (!values.meter.f4.currentLoop) meter["f4_current_loop"] = false;
#endif
    if (values.meterRememberFunction) meter["remember_function"] = true; // Older builds never see the key while it is off.
    if (values.meter.f2Priority && values.meter.f2Priority < MeterPreferences::F2Priorities)
        meter["f2_priority"] = f2Priorities[values.meter.f2Priority]; // Only a chosen function: Default is the key absent.
    meter["bar_scale_unit"] = values.meter.barUnit;
#if !defined(OPENOSC_LITE)
    const unsigned span = values.meter.trendSpan < MeterPreferences::TrendSpans ? values.meter.trendSpan : MeterPreferences::DefaultTrendSpan;
    if (span < MeterPreferences::LegacyTrendSpans) meter["trend_span_s"] = trendSpans[span];
    else { meter["trend_span_s"] = trendSpans[MeterPreferences::LegacyTrendSpans - 1]; meter["trend_span_long_s"] = trendSpans[span]; }
#endif
    meter["auto"] = bool(values.meter.automatic); meter["range_index"] = values.meter.range;
#if defined(OPENOSC_LITE)
    meter["face"] = faces[values.meter.face];
#else
    if (values.meter.face < MeterPreferences::LegacyFaces) meter["face"] = faces[values.meter.face];
    else { meter["face"] = faces[MeterPreferences::LegacyFaces - 1]; meter["tube"] = values.meter.face - (MeterPreferences::LegacyFaces - 1); }
#endif
    meter["palette"] = palettes[values.meter.palette];
#if !defined(OPENOSC_LITE)
    meter["appearance_preset"] = presets[values.meter.preset]; // Always: without it a Custom equal to Hybrid would migrate.
    arrangement(meter, "arrangement_digital", values.meter.digitalArrangement);
    arrangement(meter, "arrangement_analog", values.meter.analogArrangement);
#endif
    if (values.meter.rangeFunction < MeterFunctionCount) writeFunction(meter, "range_function", "range_function_exact", values.meter.rangeFunction);
#if !defined(OPENOSC_LITE)
    appearance(meter, values.meter.appearance, packed);
    hold(meter, values.meter.hold);
    sessionLog(meter, values.meter.log);
#endif
    voltageWarning(meter, values.meter);
#if !defined(OPENOSC_LITE)
    currentLoop(meter, values.meter.currentLoop);
    if (values.meter.clamp != dmm::CurrentClamp::Off) meter["clamp_mv_per_a"] = dmm::CurrentClamp::millivoltsPerAmpere(values.meter.clamp);
    dbmReference(meter, values.meter);
#endif
    if (board::Current::Features.diodeTones && values.meter.diodeTones) meter["diode_tones"] = true; // Absent while off.
#if defined(OPENOSC_LITE)
    (void)packed; // Of the per-element looks.
#else
    const auto &temperature = values.meter.temperature;
    if (!(temperature == dmm::TemperatureSettings{})) {
        auto object = meter.createNestedObject("temperature");
        object["junction_deci_c"] = temperature.junctionDeciC;
        object["fahrenheit"] = temperature.fahrenheit;
        if (temperature.source != dmm::JunctionSource::Manual)
            object["source"] = junctionSources[unsigned(temperature.source)];
        if (temperature.type != dmm::ThermocoupleType::K)
            object["type"] = thermocoupleTypes[unsigned(temperature.type)];
        if (temperature.rtd()) object["sensor"] = temperatureSensors[unsigned(temperature.sensor)];
        if (temperature.leadCentiOhms) object["lead_centi_ohm"] = temperature.leadCentiOhms;
        if (temperature.offsetDeciC) object["offset_deci_c"] = int(temperature.offsetDeciC); // Absent at 0.
    }
#endif
}
void InstrumentJson::writeFunction(JsonObject meter, const char *key, const char *exactKey, unsigned function) {
    if (function >= MeterFunctionCount) return;
#if defined(OPENOSC_LITE)
    meter[key] = MeterFunctions[function].key;
    (void)exactKey; // The 4-20 mA loop's.
#else
    const bool newer = function == unsigned(dmm::Function::CurrentLoop);
    meter[key] = MeterFunctions[newer ? unsigned(dmm::Function::MilliampsDc) : function].key;
    if (newer) meter[exactKey] = MeterFunctions[function].key;
#endif
}
bool InstrumentJson::readFunction(JsonObjectConst meter, const char *key, const char *exactKey, uint32_t &function) {
    if (!meter.containsKey(key)) return true;
    if (!meter[key].is<const char *>()) return false;
    unsigned base = 0;
    while (base < MeterFunctionCount && std::strcmp(meter[key], MeterFunctions[base].key)) ++base;
    if (base == MeterFunctionCount) return false;
#if defined(OPENOSC_LITE)
    if (MeterPreferences::functionOffered(base)) function = base; // Another one of the full firmware: the default.
    (void)exactKey;
#else
    function = base;
    // An older editor may have changed the base function and left a stale extension behind.
    if (base == unsigned(dmm::Function::MilliampsDc) && meter.containsKey(exactKey)) {
        if (!meter[exactKey].is<const char *>()) return false;
        constexpr unsigned loop = unsigned(dmm::Function::CurrentLoop);
        if (!std::strcmp(meter[exactKey], MeterFunctions[loop].key)) function = loop;
    }
#endif
    return true;
}
} // namespace openosc
