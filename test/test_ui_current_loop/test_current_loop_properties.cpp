// Measurement > 4-20 mA loop (ui::MeterCurrentLoopProperties, GitHub #276): rows, presets, units,
// resolution, input span, transfer, NAMUR NE43, large digits, stepping, clamping, inverse endpoints,
// reset, summary text, and settings.json round-trip.
#include "openosc/ui/editors/meter_current_loop_properties.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/settings/preferences_json.hpp"
#include <cstring>
#include <string>
#include <unity.h>

using namespace openosc;
using ui::MeterCurrentLoopProperties;
using Row = MeterCurrentLoopProperties::Row;
using Settings = dmm::CurrentLoopSettings;

void setUp() { i18n::select(0); }
void tearDown() {}

namespace {
std::string text(const MeterCurrentLoopProperties &list, unsigned row) {
    char output[48];
    list.value(row, output, sizeof output);
    return output;
}
std::string optionText(const MeterCurrentLoopProperties &list, unsigned row, unsigned index) {
    char output[48];
    list.optionName(row, index, output, sizeof output);
    return output;
}
std::string summary(const Settings &settings) {
    char output[48];
    MeterCurrentLoopProperties::summary(settings, output, sizeof output);
    return output;
}
} // namespace

void test_rows_and_defaults() {
    const MeterCurrentLoopProperties list;
    TEST_ASSERT_EQUAL_UINT(Row::Count, list.count());
    TEST_ASSERT_EQUAL_UINT(10, list.count());
    const ui::PropertyKind kinds[] = {ui::PropertyKind::Choice, ui::PropertyKind::Number, ui::PropertyKind::Number,
                                      ui::PropertyKind::Choice, ui::PropertyKind::Choice, ui::PropertyKind::Choice,
                                      ui::PropertyKind::Choice, ui::PropertyKind::Toggle, ui::PropertyKind::Choice,
                                      ui::PropertyKind::Action};
    for (unsigned row = 0; row < Row::Count; ++row) {
        TEST_ASSERT_EQUAL(int(kinds[row]), int(list.kind(row)));
        TEST_ASSERT_NOT_EQUAL(int(TextId::Count), int(list.nameId(row)));
    }
    TEST_ASSERT_EQUAL_STRING("0.0%", text(list, Row::Low).c_str());
    TEST_ASSERT_EQUAL_STRING("100.0%", text(list, Row::High).c_str());
    TEST_ASSERT_EQUAL_STRING("0..100%", text(list, Row::Preset).c_str());
    TEST_ASSERT_EQUAL_STRING("Auto", text(list, Row::Unit).c_str());
    TEST_ASSERT_EQUAL_STRING("0.1", text(list, Row::Resolution).c_str());
    TEST_ASSERT_EQUAL_STRING("4-20 mA", text(list, Row::Input).c_str());
    TEST_ASSERT_EQUAL_STRING("Linear", text(list, Row::Transfer).c_str());
    TEST_ASSERT_EQUAL_STRING("Off", text(list, Row::Namur).c_str());
    TEST_ASSERT_EQUAL_STRING("mA", text(list, Row::Readout).c_str());
    TEST_ASSERT_EQUAL_STRING("0..100%", summary(list.settings()).c_str());
}

void test_presets_fill_span_and_unit() {
    MeterCurrentLoopProperties list;
    TEST_ASSERT_EQUAL_UINT(1 + dmm::LoopPresetCount, list.options(Row::Preset));
    TEST_ASSERT_EQUAL_STRING("Custom", optionText(list, Row::Preset, 0).c_str());
    TEST_ASSERT_EQUAL_STRING("0..60 Hz", optionText(list, Row::Preset, 2).c_str());
    TEST_ASSERT_EQUAL_STRING("0..2000 ppm", optionText(list, Row::Preset, 3).c_str());
    TEST_ASSERT_EQUAL_STRING("0..100%RH", optionText(list, Row::Preset, 4).c_str());
    TEST_ASSERT_EQUAL_STRING("-40..100 °C", optionText(list, Row::Preset, 6).c_str());
    TEST_ASSERT_EQUAL_STRING("0..5 \"WC", optionText(list, Row::Preset, 7).c_str());
    TEST_ASSERT_EQUAL_STRING("0..500 kW", optionText(list, Row::Preset, 11).c_str());

    TEST_ASSERT_TRUE(list.choose(Row::Namur, 1));
    TEST_ASSERT_TRUE(list.choose(Row::Preset, 3)); // CO2
    TEST_ASSERT_EQUAL_UINT(3, list.option(Row::Preset));
    TEST_ASSERT_EQUAL_INT32(0, list.settings().lowTenths);
    TEST_ASSERT_EQUAL_INT32(20000, list.settings().highTenths);
    TEST_ASSERT_EQUAL(int(dmm::LoopUnit::Ppm), int(list.settings().unit));
    TEST_ASSERT_TRUE(list.settings().wholeNumbers());
    TEST_ASSERT_TRUE(list.settings().namur()); // Kept.
    TEST_ASSERT_EQUAL_STRING("2000 ppm", text(list, Row::High).c_str());
    TEST_ASSERT_EQUAL_STRING("1", text(list, Row::Resolution).c_str());

    // An edit leaves the preset: Custom.
    list.adjust(Row::High, 1);
    TEST_ASSERT_EQUAL_UINT(0, list.option(Row::Preset));
    // Custom itself changes nothing.
    const auto before = list.settings();
    TEST_ASSERT_TRUE(list.choose(Row::Preset, 0));
    TEST_ASSERT_TRUE(before == list.settings());
}

void test_choices_set_flags_and_unit() {
    MeterCurrentLoopProperties list;
    TEST_ASSERT_EQUAL_UINT(unsigned(dmm::LoopUnit::Count), list.options(Row::Unit));
    TEST_ASSERT_EQUAL_STRING("°F", optionText(list, Row::Unit, unsigned(dmm::LoopUnit::Fahrenheit)).c_str());
    TEST_ASSERT_EQUAL_STRING("kW", optionText(list, Row::Unit, unsigned(dmm::LoopUnit::Kilowatts)).c_str());
    TEST_ASSERT_TRUE(list.choose(Row::Unit, unsigned(dmm::LoopUnit::Psi)));
    TEST_ASSERT_EQUAL_STRING("100.0 psi", text(list, Row::High).c_str());
    TEST_ASSERT_EQUAL_STRING("0..100 psi", summary(list.settings()).c_str());

    TEST_ASSERT_TRUE(list.choose(Row::Input, 1));
    TEST_ASSERT_TRUE(list.settings().zeroBased());
    TEST_ASSERT_EQUAL_STRING("0-20 mA", text(list, Row::Input).c_str());
    TEST_ASSERT_EQUAL_STRING("0 mA value", tr(list.nameId(Row::Low)));
    TEST_ASSERT_NOT_NULL(std::strstr(list.title(), "0-20 mA"));
    TEST_ASSERT_NOT_NULL(std::strstr(list.notice(), "0 mA"));
    TEST_ASSERT_TRUE(list.choose(Row::Transfer, 1));
    TEST_ASSERT_TRUE(list.settings().squareRoot());
    TEST_ASSERT_EQUAL_STRING("Square root", text(list, Row::Transfer).c_str());
    TEST_ASSERT_TRUE(list.choose(Row::Readout, 1));
    TEST_ASSERT_TRUE(list.settings().scaledPrimary());
    TEST_ASSERT_EQUAL_STRING("Scaled", text(list, Row::Readout).c_str());
    TEST_ASSERT_TRUE(list.choose(Row::Namur, 1));
    TEST_ASSERT_TRUE(list.settings().namur());
    TEST_ASSERT_TRUE(list.settings().valid());
    TEST_ASSERT_FALSE(list.choose(Row::Input, 2)); // Off the list.

    list.reset();
    TEST_ASSERT_TRUE(list.settings() == Settings{});
}

void test_stepping_clamping_and_inverse() {
    MeterCurrentLoopProperties list;
    TEST_ASSERT_EQUAL_INT(10, list.coarseStep(Row::Low));
    list.setNumber(Row::Low, -400);  // -40.0
    list.adjust(Row::High, 500);     // 150.0
    TEST_ASSERT_EQUAL_INT32(-400, list.settings().lowTenths);
    TEST_ASSERT_EQUAL_INT32(1500, list.settings().highTenths);
    TEST_ASSERT_EQUAL_STRING("-40.0", text(list, Row::Low).c_str());
    TEST_ASSERT_EQUAL_STRING("150.0", text(list, Row::High).c_str());
    TEST_ASSERT_EQUAL_STRING("-40..150", summary(list.settings()).c_str());

    // Clamping at limits.
    list.setNumber(Row::Low, -99999999);
    TEST_ASSERT_EQUAL_INT32(Settings::MinimumTenths, list.settings().lowTenths);
    list.setNumber(Row::High, 99999999);
    TEST_ASSERT_EQUAL_INT32(Settings::MaximumTenths, list.settings().highTenths);
    list.adjust(Row::High, 10);
    TEST_ASSERT_EQUAL_INT32(Settings::MaximumTenths, list.settings().highTenths);

    // Inverse loop allowed (low > high), then reset restores 0..100%.
    list.setNumber(Row::Low, 165);
    list.setNumber(Row::High, 0);
    TEST_ASSERT_EQUAL_STRING("16.5..0", summary(list.settings()).c_str());
    list.reset();
    TEST_ASSERT_TRUE(list.settings().isDefaultPercent());
    TEST_ASSERT_EQUAL_STRING("0.0%", text(list, Row::Low).c_str());
}

void test_whole_units_step_faster() {
    MeterCurrentLoopProperties list;
    list.setNumber(Row::High, 1234); // 123.4
    TEST_ASSERT_TRUE(list.choose(Row::Resolution, 1));
    TEST_ASSERT_TRUE(list.settings().wholeNumbers());
    TEST_ASSERT_EQUAL_INT32(1230, list.settings().highTenths); // Rounded to a whole unit.
    TEST_ASSERT_EQUAL_INT(100, list.coarseStep(Row::High));
    list.adjust(Row::High, 1);
    TEST_ASSERT_EQUAL_INT32(1240, list.settings().highTenths); // 124
    list.adjust(Row::High, list.coarseStep(Row::High));
    TEST_ASSERT_EQUAL_INT32(2240, list.settings().highTenths); // 224
    TEST_ASSERT_EQUAL_STRING("224", text(list, Row::High).c_str());
    // 0..20000 CFM in a few presses.
    TEST_ASSERT_TRUE(list.choose(Row::Unit, unsigned(dmm::LoopUnit::Cfm)));
    list.setNumber(Row::High, 0);
    for (int i = 0; i < 200; ++i) list.adjust(Row::High, list.coarseStep(Row::High));
    TEST_ASSERT_EQUAL_STRING("20000 CFM", text(list, Row::High).c_str());
    TEST_ASSERT_EQUAL_STRING("0..20000 CFM", summary(list.settings()).c_str());
    // Whole-unit resolution keeps endpoints on whole multiples of 10 (SCPI off-grid tenths snap/reject).
    list.setNumber(Row::Low, 55);
    TEST_ASSERT_EQUAL_INT32(60, list.settings().lowTenths);
    list.adjust(Row::Low, -1);
    TEST_ASSERT_EQUAL_INT32(50, list.settings().lowTenths);
}

void test_preferences_json_round_trip() {
    Preferences prefs;
    char json[PreferencesJson::MaxBytes + 1];

    // Defaults omit "current_loop".
    const size_t defaultBytes = PreferencesJson::encode(prefs, json, sizeof json);
    TEST_ASSERT_GREATER_THAN_UINT(0, defaultBytes);
    TEST_ASSERT_NULL(std::strstr(json, "\"current_loop\""));

    // Every field round-trips.
    prefs.meter.currentLoop = {-400, 200000, dmm::LoopUnit::InchesWater,
                               uint8_t(Settings::SquareRoot | Settings::Namur | Settings::ScaledPrimary | Settings::WholeNumbers)};
    prefs.meterFunction = unsigned(dmm::Function::CurrentLoop);
    const size_t customBytes = PreferencesJson::encode(prefs, json, sizeof json);
    TEST_ASSERT_GREATER_THAN_UINT(0, customBytes);
    TEST_ASSERT_NOT_NULL(std::strstr(json, "\"current_loop\""));

    Preferences parsed;
    TEST_ASSERT_TRUE(PreferencesJson::parse(json, customBytes, parsed));
    TEST_ASSERT_TRUE(prefs.meter.currentLoop == parsed.meter.currentLoop);
    TEST_ASSERT_EQUAL_UINT32(unsigned(dmm::Function::CurrentLoop), parsed.meterFunction);

    // The first prototype's two-element form still reads, with the other fields at their defaults; bad
    // elements keep their defaults.
    auto withLoop = [&](const char *array, Preferences &out) {
        Preferences base;
        base.meter.currentLoop = {1, 2, dmm::LoopUnit::Auto, 0};
        const size_t bytes = PreferencesJson::encode(base, json, sizeof json, false);
        std::string file(json, bytes);
        const size_t at = file.find("\"current_loop\":[");
        TEST_ASSERT_NOT_EQUAL(std::string::npos, at);
        const size_t open = file.find('[', at), close = file.find(']', open);
        file.replace(open, close - open + 1, array);
        return PreferencesJson::parse(file.c_str(), file.size(), out);
    };
    Preferences old;
    TEST_ASSERT_TRUE(withLoop("[-400,1000]", old));
    TEST_ASSERT_EQUAL_INT32(-400, old.meter.currentLoop.lowTenths);
    TEST_ASSERT_EQUAL_INT32(1000, old.meter.currentLoop.highTenths);
    TEST_ASSERT_EQUAL(int(dmm::LoopUnit::Auto), int(old.meter.currentLoop.unit));
    TEST_ASSERT_EQUAL_UINT8(0, old.meter.currentLoop.flags);

    Preferences rejected;
    TEST_ASSERT_TRUE(withLoop("[0,1000,99,255]", rejected));
    TEST_ASSERT_EQUAL(int(dmm::LoopUnit::Auto), int(rejected.meter.currentLoop.unit));
    TEST_ASSERT_EQUAL_UINT8(0, rejected.meter.currentLoop.flags);

    // Whole-unit resolution snaps off-grid endpoints on load so editor, summary and evaluation agree.
    Preferences snapped;
    TEST_ASSERT_TRUE(withLoop("[55,-124,0,16]", snapped));
    TEST_ASSERT_TRUE(snapped.meter.currentLoop.wholeNumbers());
    TEST_ASSERT_EQUAL_INT32(60, snapped.meter.currentLoop.lowTenths);
    TEST_ASSERT_EQUAL_INT32(-120, snapped.meter.currentLoop.highTenths);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_rows_and_defaults);
    RUN_TEST(test_presets_fill_span_and_unit);
    RUN_TEST(test_choices_set_flags_and_unit);
    RUN_TEST(test_stepping_clamping_and_inverse);
    RUN_TEST(test_whole_units_step_faster);
    RUN_TEST(test_preferences_json_round_trip);
    return UNITY_END();
}
