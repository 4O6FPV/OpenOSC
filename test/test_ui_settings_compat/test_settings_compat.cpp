// Round-trip extended settings while preserving values understood by older firmware.
#include "openosc/measurement/dmm/function.hpp"
#include "openosc/settings/preferences_json.hpp"
#include "openosc/settings/plot_json.hpp"
#include "openosc/settings/setting_paths.hpp"
#include <cstdlib>
#include <initializer_list>
#include <cstring>
#include <string>
#include <unity.h>

using namespace openosc;

namespace {
char buffer[32768];

// A file with values away from the defaults, so the test sees that they were kept.
Preferences changed() {
    Preferences prefs;
    prefs.brightness = 33;
    prefs.meter.face = 2;
    prefs.meterFunction = 2; // resistance
    prefs.meter.rangeFunction = 2;
    return prefs;
}
std::string encode(const Preferences &prefs) {
    const size_t bytes = PreferencesJson::encode(prefs, buffer, sizeof buffer);
    TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
    return std::string(buffer, bytes);
}
Preferences parse(const std::string &json) {
    Preferences prefs;
    TEST_ASSERT_TRUE_MESSAGE(PreferencesJson::parse(json.data(), json.size(), prefs), "settings refused");
    TEST_ASSERT_TRUE(prefs.valid());
    return prefs;
}
std::string replaced(std::string json, const std::string &from, const std::string &to) {
    const auto at = json.find(from);
    TEST_ASSERT_TRUE_MESSAGE(at != std::string::npos, from.c_str());
    return json.replace(at, from.size(), to);
}
void assertKept(const Preferences &read) {
    TEST_ASSERT_EQUAL_UINT32(33, read.brightness);
    TEST_ASSERT_EQUAL_UINT32(2, read.meter.face);
}
} // namespace

void setUp() {}
void tearDown() {}

void test_unknown_base_function_is_rejected() {
    Preferences prefs;
    const auto json = replaced(encode(changed()), "\"function\": \"resistance\"", "\"function\": \"bad_function\"");
    TEST_ASSERT_FALSE(PreferencesJson::parse(json.data(), json.size(), prefs));
}

void test_stale_extension_cannot_override_the_base_function() {
    auto prefs = changed();
    prefs.meterFunction = unsigned(dmm::Function::CurrentLoop);
    const auto json = encode(prefs);
    const auto edited = parse(replaced(json, "milliamps_dc", "resistance"));
    assertKept(edited);
    TEST_ASSERT_EQUAL_UINT32(2, edited.meterFunction);
    const auto newer = parse(replaced(json, "current_loop", "future_view"));
    TEST_ASSERT_EQUAL_UINT32(unsigned(dmm::Function::MilliampsDc), newer.meterFunction);
}

// The 4-20 mA loop (GitHub #276) is written as mA DC, the input it reads, which builds before it have,
// and exactly under the *_exact keys they ignore: they read the file and open in mA DC.
void test_current_loop_is_written_for_older_builds() {
    const unsigned loop = unsigned(dmm::Function::CurrentLoop), milliamps = unsigned(dmm::Function::MilliampsDc);
    Preferences prefs = changed();
    prefs.meterFunction = loop;
    prefs.meter.rangeFunction = loop;
    const auto json = encode(prefs);
    TEST_ASSERT_TRUE(json.find("\"function\": \"milliamps_dc\"") != std::string::npos);
    TEST_ASSERT_TRUE(json.find("\"function_exact\": \"current_loop\"") != std::string::npos);
    TEST_ASSERT_TRUE(json.find("\"range_function\": \"milliamps_dc\"") != std::string::npos);
    TEST_ASSERT_TRUE(json.find("\"range_function_exact\": \"current_loop\"") != std::string::npos);
    const auto read = parse(json);
    assertKept(read);
    TEST_ASSERT_EQUAL_UINT32(loop, read.meterFunction);
    TEST_ASSERT_EQUAL_UINT32(loop, read.meter.rangeFunction);
    // Without the exact keys (what an older build takes from it): mA DC.
    const auto older = parse(replaced(replaced(json, "\"function_exact\": \"current_loop\"", "\"function_exact_\": 0"),
                                      "\"range_function_exact\": \"current_loop\"", "\"range_function_exact_\": 0"));
    TEST_ASSERT_EQUAL_UINT32(milliamps, older.meterFunction);
    TEST_ASSERT_EQUAL_UINT32(milliamps, older.meter.rangeFunction);
    // Other functions: the plain key alone, as before.
    const auto plain = encode(changed());
    TEST_ASSERT_TRUE(plain.find("_exact") == std::string::npos);
    // Files of the first prototypes ("function": "current_loop") still read.
    const auto proto = parse(replaced(encode(changed()), "\"function\": \"resistance\"", "\"function\": \"current_loop\""));
    TEST_ASSERT_EQUAL_UINT32(loop, proto.meterFunction);
}

// Older firmware accepts at most 120 s and ignores the optional extension.
void test_long_backlight_timeout_is_written_for_older_builds() {
    Preferences prefs = changed();
    prefs.idle.backlightSeconds = 600;
    const auto json = encode(prefs);
    TEST_ASSERT_TRUE(json.find("\"backlight_timeout_s\": 120") != std::string::npos);
    TEST_ASSERT_TRUE(json.find("\"backlight_timeout_exact_s\": 600") != std::string::npos);
    const auto read = parse(json);
    assertKept(read);
    TEST_ASSERT_EQUAL_UINT32(600, read.idle.backlightSeconds);
    // What an older build takes from it: 120 s.
    const auto older = parse(replaced(json, "\"backlight_timeout_exact_s\"", "\"backlight_timeout_exact_\""));
    TEST_ASSERT_EQUAL_UINT32(120, older.idle.backlightSeconds);
    // An older editor changed the timeout and left the exact key: its choice stands.
    const auto edited = parse(replaced(json, "\"backlight_timeout_s\": 120", "\"backlight_timeout_s\": 30"));
    TEST_ASSERT_EQUAL_UINT32(30, edited.idle.backlightSeconds);
    // A newer build's timeout that this one does not offer: 120 s, the rest of the file kept.
    const auto newer = parse(replaced(json, "\"backlight_timeout_exact_s\": 600", "\"backlight_timeout_exact_s\": 3600"));
    assertKept(newer);
    TEST_ASSERT_EQUAL_UINT32(120, newer.idle.backlightSeconds);
    // Up to 120 s: the plain key alone, as before.
    prefs.idle.backlightSeconds = 120;
    TEST_ASSERT_TRUE(encode(prefs).find("backlight_timeout_exact_s") == std::string::npos);
    for (const char *invalid : {"\"600\"", "null", "600.5", "-1", "30"}) {
        const auto fallback = parse(replaced(json, "\"backlight_timeout_exact_s\": 600",
                                             std::string("\"backlight_timeout_exact_s\": ") + invalid));
        assertKept(fallback);
        TEST_ASSERT_EQUAL_UINT32(120, fallback.idle.backlightSeconds);
    }
}

// The gas-discharge digits (GitHub #732) are written as Segment, which older builds have, and by number
// under a key they ignore: builds before them refuse a file with an unknown "face".
void test_tube_face_is_written_for_older_builds() {
    for (unsigned i = 0; i < 2; ++i) {
        const unsigned face = MeterPreferences::LegacyFaces + i;
        const auto key = "\"tube\": " + std::to_string(i + 1);
        Preferences prefs = changed();
        prefs.meter.face = uint8_t(face);
        prefs.meter.appearance[MeterRole::Reading].font = uint8_t(MeterAppearanceCatalog::ReadingPanaplex + i);
        const auto json = encode(prefs);
        TEST_ASSERT_TRUE(json.find("\"face\": \"segment\"") != std::string::npos);
        const auto read = parse(replaced(json, key, key)); // The key is there.
        TEST_ASSERT_EQUAL_UINT32(face, read.meter.face);
        TEST_ASSERT_EQUAL_UINT32(face, read.meter.appearance[MeterRole::Reading].font);
        TEST_ASSERT_EQUAL_UINT32(33, read.brightness);
        // An older editor chose another face and left the key: its choice stands.
        TEST_ASSERT_EQUAL_UINT32(1, parse(replaced(json, "\"face\": \"segment\"", "\"face\": \"mono\"")).meter.face);
        // Without the key, or with a newer build's value: Segment, the rest of the file kept.
        assertKept(parse(replaced(json, key, "\"tube_\": 0")));
        for (const char *unknown : {"\"numitron\"", "0", "3", "-1", "null"}) assertKept(parse(replaced(json, key, std::string("\"tube\": ") + unknown)));
    }
    TEST_ASSERT_TRUE(encode(changed()).find("\"tube\"") == std::string::npos); // Other faces: the plain key alone.
}

// SYST:SET reads and writes a backlight timeout in minutes as itself, never as older builds' 120 s.
// The packed layout (PreferencesJson::Form::Packed) keeps every DMM look; a file that fits is saved in the
// layout older builds read.
void test_packed_dmm_looks_round_trip() {
    auto prefs = changed();
    for (unsigned i = 0; i < MeterAppearance::Roles; ++i) {
        const auto &info = MeterAppearanceCatalog::role(MeterRole(i));
        auto &look = prefs.meter.appearance.roles[i];
        look.setColor(i & 1 ? ColorValue::named(ColorCatalog::Graphite) : ColorValue::custom(0x12ab00 + i));
        if (info.fonts) look.font = uint8_t(info.fonts - 1);
        if (info.styles) look.style = uint8_t(info.styles - 1);
    }
    const std::string packed(buffer, PreferencesJson::encode(prefs, buffer, sizeof buffer, false, nullptr, PreferencesJson::Form::Packed));
    TEST_ASSERT_TRUE(packed.find("\"reading\":\"graphite,nixie\"") != std::string::npos);
    TEST_ASSERT_TRUE(packed.find("{\"color\"") == std::string::npos);
    const auto read = parse(packed);
    assertKept(read);
    TEST_ASSERT_TRUE(read.meter.appearance == prefs.meter.appearance);

    const std::string saved(buffer, PreferencesJson::encodeFile(prefs, buffer, sizeof buffer));
    TEST_ASSERT_TRUE(saved.find("\"color\"") != std::string::npos);
    TEST_ASSERT_TRUE(parse(saved).meter.appearance == prefs.meter.appearance);
}

void test_long_backlight_timeout_through_setting_paths() {
    using Status = SettingPaths::Status;
    const auto *setting = SettingPaths::find("display.backlight_timeout_s");
    TEST_ASSERT_NOT_NULL(setting);
    Preferences prefs = changed();
    prefs.idle.backlightSeconds = 600;
    char out[64];
    TEST_ASSERT_EQUAL(int(Status::Ok), int(SettingPaths::read(prefs, *setting, out, sizeof out)));
    TEST_ASSERT_EQUAL_STRING("600", out);
    uint32_t count = 0, total = 0;
    TEST_ASSERT_EQUAL(int(Status::Ok), int(SettingPaths::keys(prefs, "display.backlight_timeout_s", 0, out, sizeof out, count, total)));
    TEST_ASSERT_EQUAL_STRING("0,30,60,120,300,600,1800", out);
    TEST_ASSERT_EQUAL_UINT32(7, total);
    TEST_ASSERT_EQUAL_UINT32(7, count);
    Preferences chosen;
    bool changes = false;
    TEST_ASSERT_EQUAL(int(Status::Ok), int(SettingPaths::choose(prefs, *setting, "600", chosen, changes)));
    TEST_ASSERT_FALSE(changes);
    for (const char *value : {"300", "1800", "120", "600", "60", "0"}) {
        TEST_ASSERT_EQUAL(int(Status::Ok), int(SettingPaths::choose(prefs, *setting, value, chosen, changes)));
        TEST_ASSERT_TRUE(changes);
        TEST_ASSERT_EQUAL_UINT32(std::strtoul(value, nullptr, 10), chosen.idle.backlightSeconds);
        assertKept(chosen);
        const auto saved = encode(chosen);
        TEST_ASSERT_EQUAL(chosen.idle.backlightSeconds > 120, saved.find("backlight_timeout_exact_s") != std::string::npos);
        prefs = parse(saved);
        TEST_ASSERT_EQUAL_UINT32(chosen.idle.backlightSeconds, prefs.idle.backlightSeconds);
    }
    TEST_ASSERT_EQUAL(int(Status::Range), int(SettingPaths::choose(prefs, *setting, "3600", chosen, changes)));
}

void test_wrong_type_still_refuses_the_file() {
    Preferences prefs;
    const auto json = replaced(encode(changed()), "\"function\": \"resistance\"", "\"function\": 7");
    TEST_ASSERT_FALSE(PreferencesJson::parse(json.data(), json.size(), prefs));
}

// Both two-line decoders must keep their own source and JSON key after a restart.
void test_two_line_decoder_round_trip() {
    using decoding::Protocol;
    for (const auto protocol : {Protocol::Cjtag, Protocol::I3c}) {
        Preferences prefs = changed();
        auto &decoder = prefs.scope.decoder;
        decoder.protocol = protocol;
        decoder.enabled = 1;
        decoder.channel = protocol == Protocol::Cjtag;
        decoder.i2c.sdaChannel = protocol == Protocol::I3c;
        const std::string json = encode(prefs);
        const auto key = protocol == Protocol::Cjtag ? "\"cjtag\"" : "\"i3c\"";
        TEST_ASSERT_TRUE_MESSAGE(json.find(key) != std::string::npos, json.c_str());
        const Preferences read = parse(json);
        TEST_ASSERT_EQUAL_UINT(unsigned(protocol), unsigned(read.scope.decoder.protocol));
        TEST_ASSERT_EQUAL_UINT(1, read.scope.decoder.enabled);
        TEST_ASSERT_EQUAL_UINT(decoder.channel, read.scope.decoder.channel);
        TEST_ASSERT_EQUAL_UINT(decoder.i2c.sdaChannel, read.scope.decoder.i2c.sdaChannel);
        assertKept(read);
    }
}

// MIDI keeps its key, channel and Idle level (the shared UART polarity) after a restart.
void test_midi_decoder_round_trip() {
    Preferences prefs = changed();
    auto &decoder = prefs.scope.decoder;
    decoder.protocol = decoding::Protocol::Midi;
    decoder.enabled = 1;
    decoder.channel = 1;
    decoder.uart.inverted = 1;
    const std::string json = encode(prefs);
    TEST_ASSERT_TRUE_MESSAGE(json.find("\"midi\"") != std::string::npos, json.c_str());
    const Preferences read = parse(json);
    TEST_ASSERT_EQUAL_UINT(unsigned(decoding::Protocol::Midi), unsigned(read.scope.decoder.protocol));
    TEST_ASSERT_EQUAL_UINT(1, read.scope.decoder.channel);
    TEST_ASSERT_EQUAL_UINT(1, read.scope.decoder.uart.inverted); // The shared UART polarity.
    assertKept(read);
}

void test_math_settings_round_trip() {
    StaticJsonDocument<16384> doc;
    for (unsigned op = 0; op < unsigned(plot::Math::Count); ++op) {
        plot::Options saved, loaded;
        saved.math = plot::Math(op);
        saved.mathInput = 1;
        saved.mathCutoff(plot::MathFilter::CutoffCount - 1);
        saved.mathPoints(plot::MathFilter::PointsCount - 1);
        PlotJson::encode(doc.to<JsonObject>(), saved);
        TEST_ASSERT_FALSE(doc.overflowed());
        TEST_ASSERT_TRUE(PlotJson::parse(doc.as<JsonObjectConst>(), loaded));
        TEST_ASSERT_TRUE(loaded.math == saved.math);
        TEST_ASSERT_EQUAL_UINT(saved.mathInput, loaded.mathInput);
        TEST_ASSERT_EQUAL_UINT(saved.mathFilter, loaded.mathFilter);
    }
    plot::Options loaded;
    loaded.mathInput = 1;
    loaded.mathFilter = 0;
    doc.to<JsonObject>()["math"] = "subtract";
    TEST_ASSERT_TRUE(PlotJson::parse(doc.as<JsonObjectConst>(), loaded));
    TEST_ASSERT_TRUE(loaded.math == plot::Math::Subtract);
    TEST_ASSERT_EQUAL_UINT(0, loaded.mathInput);
    TEST_ASSERT_EQUAL_UINT(plot::MathFilter::DefaultPacked, loaded.mathFilter);
    for (auto key : {"input", "cutoff_hz", "points"}) {
        doc.to<JsonObject>().createNestedObject("math_filter")[key] = 3;
        TEST_ASSERT_FALSE(PlotJson::parse(doc.as<JsonObjectConst>(), loaded));
    }
}

// Settings > Wireless Module > Beeper (GitHub #730): written under companion only away from the defaults,
// read back, and a value not offered keeps the default.
void test_beeper_round_trip() {
    Preferences prefs = changed();
    const auto plain = encode(prefs);
    TEST_ASSERT_TRUE(plain.find("beeper_") == std::string::npos);
    prefs.scope.beeperPitch = 24;
    prefs.scope.beeperDuty = 40;
    const auto json = encode(prefs);
    const auto at = json.find("\"companion\"");
    TEST_ASSERT_TRUE(at != std::string::npos);
    TEST_ASSERT_TRUE(json.find("\"beeper_hz\"", at) != std::string::npos);
    TEST_ASSERT_TRUE(json.find("\"beeper_duty\"", at) != std::string::npos);
    const auto read = parse(json);
    assertKept(read);
    TEST_ASSERT_EQUAL_UINT8(24, read.scope.beeperPitch);
    TEST_ASSERT_EQUAL_UINT8(40, read.scope.beeperDuty);
    const auto sep = json.find("\"beeper_hz\": ") != std::string::npos ? std::string(": ") : std::string(":");
    const auto odd = parse(replaced(replaced(json, "\"beeper_hz\"" + sep + "2400", "\"beeper_hz\"" + sep + "2450"),
                                    "\"beeper_duty\"" + sep + "40", "\"beeper_duty\"" + sep + "99"));
    TEST_ASSERT_EQUAL_UINT8(0, odd.scope.beeperPitch);
    TEST_ASSERT_EQUAL_UINT8(0, odd.scope.beeperDuty);
    // Narrowing first would make these invalid values look like 2400 Hz and 40%.
    const auto overflow = parse(replaced(replaced(json, "\"beeper_hz\"" + sep + "2400", "\"beeper_hz\"" + sep + "67936"),
                                         "\"beeper_duty\"" + sep + "40", "\"beeper_duty\"" + sep + "296"));
    TEST_ASSERT_EQUAL_UINT8(0, overflow.scope.beeperPitch);
    TEST_ASSERT_EQUAL_UINT8(0, overflow.scope.beeperDuty);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_beeper_round_trip);
    RUN_TEST(test_unknown_base_function_is_rejected);
    RUN_TEST(test_stale_extension_cannot_override_the_base_function);
    RUN_TEST(test_current_loop_is_written_for_older_builds);
    RUN_TEST(test_long_backlight_timeout_is_written_for_older_builds);
    RUN_TEST(test_tube_face_is_written_for_older_builds);
    RUN_TEST(test_packed_dmm_looks_round_trip);
    RUN_TEST(test_long_backlight_timeout_through_setting_paths);
    RUN_TEST(test_wrong_type_still_refuses_the_file);
    RUN_TEST(test_two_line_decoder_round_trip);
    RUN_TEST(test_midi_decoder_round_trip);
    RUN_TEST(test_math_settings_round_trip);
    return UNITY_END();
}
