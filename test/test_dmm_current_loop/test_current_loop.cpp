// 4-20 mA current-loop mode (GitHub #276): linear mapping, out-of-span vs hardware OL
// classification, custom & inverse endpoints, formatting, and 0..100% bar/dial scaling.
#include "openosc/data/csv.hpp"
#include "openosc/measurement/dmm/bar.hpp"
#include "openosc/measurement/dmm/current_loop.hpp"
#include "openosc/measurement/dmm/ranges.hpp"
#include "openosc/measurement/dmm/terminals.hpp"
#include <cstring>
#include <string>
#include <unity.h>

using namespace openosc;
using namespace openosc::dmm;

void setUp() {}
void tearDown() {}

namespace {
Result milliampsDc(double ma, DataStatus status = DataStatus::Ok) {
    Result r;
    r.kind = Kind::Dc;
    r.range = RangeMode::Auto;
    r.currentInput = true;
    r.decimals = 3;
    std::strcpy(r.unit, "mA");
    std::strcpy(r.rawUnit, "mA");
    r.primary = {ma * 1e-3, Quantity::Current, status};
    return r;
}
} // namespace

void test_default_percent_span() {
    const CurrentLoopSettings settings;
    TEST_ASSERT_TRUE(settings.valid());
    TEST_ASSERT_TRUE(settings.isDefaultPercent());

    const auto at4 = CurrentLoop::evaluate(milliampsDc(4.0), settings);
    TEST_ASSERT_EQUAL(int(LoopSpanState::InSpan), int(at4.state));
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 0.0, at4.percent);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 0.0, at4.mapped);

    const auto at12 = CurrentLoop::evaluate(milliampsDc(12.0), settings);
    TEST_ASSERT_EQUAL(int(LoopSpanState::InSpan), int(at12.state));
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 50.0, at12.percent);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 50.0, at12.mapped);

    const auto at20 = CurrentLoop::evaluate(milliampsDc(20.0), settings);
    TEST_ASSERT_EQUAL(int(LoopSpanState::InSpan), int(at20.state));
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 100.0, at20.percent);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 100.0, at20.mapped);

    char text[32];
    TEST_ASSERT_TRUE(CurrentLoop::formatMapped(at12, settings, nullptr, text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("50.0%", text);
}

void test_below_and_above_span_distinct_from_overload() {
    const CurrentLoopSettings settings;
    char text[32];

    const auto low = CurrentLoop::evaluate(milliampsDc(3.5), settings);
    TEST_ASSERT_EQUAL(int(LoopSpanState::Below), int(low.state));
    TEST_ASSERT_TRUE(low.valid());
    TEST_ASSERT_DOUBLE_WITHIN(1e-4, -3.125, low.percent);
    TEST_ASSERT_TRUE(CurrentLoop::formatMapped(low, settings, "LOW", text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("-3.1% LOW", text);

    const auto high = CurrentLoop::evaluate(milliampsDc(21.0), settings);
    TEST_ASSERT_EQUAL(int(LoopSpanState::Above), int(high.state));
    TEST_ASSERT_TRUE(high.valid());
    TEST_ASSERT_DOUBLE_WITHIN(1e-4, 106.25, high.percent);
    TEST_ASSERT_TRUE(CurrentLoop::formatMapped(high, settings, "HIGH", text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("106.3% HIGH", text);

    const auto ol = CurrentLoop::evaluate(milliampsDc(0.0, DataStatus::Overload), settings);
    TEST_ASSERT_EQUAL(int(LoopSpanState::Overload), int(ol.state));
    TEST_ASSERT_FALSE(ol.valid());
    TEST_ASSERT_FALSE(CurrentLoop::formatMapped(ol, settings, nullptr, text, sizeof text));
}

void test_custom_and_inverse_endpoints() {
    // Temperature transmitter: -40.0 to 100.0
    const CurrentLoopSettings temp{-400, 1000};
    TEST_ASSERT_TRUE(temp.valid());
    TEST_ASSERT_FALSE(temp.isDefaultPercent());
    const auto mid = CurrentLoop::evaluate(milliampsDc(12.0), temp);
    TEST_ASSERT_EQUAL(int(LoopSpanState::InSpan), int(mid.state));
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 50.0, mid.percent);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 30.0, mid.mapped);

    char mapped[32], pct[32];
    TEST_ASSERT_TRUE(CurrentLoop::formatMapped(mid, temp, nullptr, mapped, sizeof mapped));
    TEST_ASSERT_EQUAL_STRING("30.0", mapped);
    TEST_ASSERT_TRUE(CurrentLoop::formatPercent(mid, pct, sizeof pct));
    TEST_ASSERT_EQUAL_STRING("50.0%", pct);

    // Inverse loop (20-4 mA): 4 mA -> 16.0, 20 mA -> 0.0
    const CurrentLoopSettings inverse{160, 0};
    TEST_ASSERT_TRUE(inverse.valid());
    const auto at8 = CurrentLoop::evaluate(milliampsDc(8.0), inverse);
    TEST_ASSERT_EQUAL(int(LoopSpanState::InSpan), int(at8.state));
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 25.0, at8.percent);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 12.0, at8.mapped);
    TEST_ASSERT_TRUE(CurrentLoop::formatMapped(at8, inverse, nullptr, mapped, sizeof mapped));
    TEST_ASSERT_EQUAL_STRING("12.0", mapped);
}

void test_rejects_non_ma_dc_and_peer_relative() {
    const CurrentLoopSettings settings;

    auto ac = milliampsDc(12.0);
    ac.kind = Kind::Ac;
    TEST_ASSERT_EQUAL(int(LoopSpanState::Unknown), int(CurrentLoop::evaluate(ac, settings).state));

    auto rel = milliampsDc(12.0);
    rel.peerRelative = true;
    TEST_ASSERT_EQUAL(int(LoopSpanState::Unknown), int(CurrentLoop::evaluate(rel, settings).state));

    Result volts;
    volts.kind = Kind::Dc;
    std::strcpy(volts.unit, "V");
    volts.primary = {12.0, Quantity::Voltage, DataStatus::Ok};
    TEST_ASSERT_EQUAL(int(LoopSpanState::Unknown), int(CurrentLoop::evaluate(volts, settings).state));
}

void test_bar_scale_and_function_metadata() {
    TEST_ASSERT_TRUE(Ranges::selectable(Function::CurrentLoop));
    TEST_ASSERT_EQUAL(int(CommandGroup::Milliamps), int(Functions::group(Function::CurrentLoop)));
    TEST_ASSERT_EQUAL_STRING("COM+mA", Terminals::forFunction(Function::CurrentLoop));

    const CurrentLoopSettings loop;
    const auto mid = milliampsDc(12.0);
    const auto barMid = BarReading::from(mid, DataStatus::Ok, nullptr, nullptr, &loop);
    TEST_ASSERT_TRUE(barMid.scale == CurrentLoopScale);
    TEST_ASSERT_EQUAL_INT(500, barMid.counts);
    TEST_ASSERT_EQUAL_UINT(1, barMid.decimals(mid));
    TEST_ASSERT_EQUAL_STRING("%", barMid.unit(mid));

    // The 0..100 degree band has the same tick geometry as a loop. Only the loop uses percent.
    Result temperature;
    temperature.primary = {25.0, Quantity::Temperature, DataStatus::Ok};
    std::strcpy(temperature.unit, "degC");
    const auto degrees = BarReading::from(temperature, DataStatus::Ok);
    TEST_ASSERT_EQUAL_STRING("degC", degrees.unit(temperature));
    const auto current = BarReading::from(mid, DataStatus::Ok);
    TEST_ASSERT_EQUAL_STRING("mA", current.unit(mid));

    // Below 4 mA clamps to 0%, above 20 mA clamps to 100% on the bar/dial.
    const auto barLow = BarReading::from(milliampsDc(2.0), DataStatus::Ok, nullptr, nullptr, &loop);
    TEST_ASSERT_EQUAL_INT(0, barLow.counts);
    const auto barHigh = BarReading::from(milliampsDc(22.0), DataStatus::Ok, nullptr, nullptr, &loop);
    TEST_ASSERT_EQUAL_INT(1000, barHigh.counts);
}

void test_namur_ne43_states() {
    CurrentLoopSettings settings;
    // Off: under 1.0 mA is still OPEN on a 4-20 mA loop; 1.0 to 4.0 mA is LOW, over 20 mA HIGH.
    const auto openOff = CurrentLoop::evaluate(milliampsDc(0.2), settings);
    TEST_ASSERT_EQUAL(int(LoopSpanState::Open), int(openOff.state));
    TEST_ASSERT_TRUE(openOff.open());
    char number[24];
    TEST_ASSERT_FALSE(CurrentLoop::formatPercentNumber(openOff, number, sizeof number));
    TEST_ASSERT_FALSE(CurrentLoop::formatNumber(openOff, settings, number, sizeof number));
    TEST_ASSERT_EQUAL(int(LoopSpanState::Below), int(CurrentLoop::evaluate(milliampsDc(1.0), settings).state));
    TEST_ASSERT_EQUAL(int(LoopSpanState::Below), int(CurrentLoop::evaluate(milliampsDc(3.5), settings).state));
    TEST_ASSERT_EQUAL(int(LoopSpanState::Above), int(CurrentLoop::evaluate(milliampsDc(22.0), settings).state));

    settings.flag(CurrentLoopSettings::Namur, true);
    TEST_ASSERT_TRUE(settings.valid());
    const struct { double ma; LoopSpanState state; } cases[] = {
        {-12.0, LoopSpanState::Below},  {-1.0, LoopSpanState::Below},     {-0.001, LoopSpanState::Open},
        {0.0, LoopSpanState::Open},      {0.99, LoopSpanState::Open},      {1.0, LoopSpanState::FaultLow},
        {3.6, LoopSpanState::FaultLow},  {3.61, LoopSpanState::Below},     {3.99, LoopSpanState::Below},
        {4.0, LoopSpanState::InSpan},    {20.0, LoopSpanState::InSpan},    {20.5, LoopSpanState::Above},
        {20.99, LoopSpanState::Above},   {21.0, LoopSpanState::FaultHigh}, {23.0, LoopSpanState::FaultHigh},
    };
    for (const auto &c : cases) {
        const auto reading = CurrentLoop::evaluate(milliampsDc(c.ma), settings);
        TEST_ASSERT_EQUAL_MESSAGE(int(c.state), int(reading.state), "NAMUR NE43 state");
        TEST_ASSERT_TRUE(reading.valid());
        // OPEN alone hides the value (screen and CSV); FAULT LO / FAULT HI still show theirs.
        TEST_ASSERT_EQUAL(c.state == LoopSpanState::Open, reading.open());
    }
    char text[32];
    const auto faultLow = CurrentLoop::evaluate(milliampsDc(2.0), settings);
    TEST_ASSERT_TRUE(CurrentLoop::formatMapped(faultLow, settings, "FAULT LO", text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("-12.5% FAULT LO", text);
    // Hardware OL stays OL whatever NE43 says.
    TEST_ASSERT_EQUAL(int(LoopSpanState::Overload), int(CurrentLoop::evaluate(milliampsDc(0, DataStatus::Overload), settings).state));
    // NE43 is a live-zero convention: a 0-20 mA span ignores it.
    settings.flag(CurrentLoopSettings::ZeroBased, true);
    TEST_ASSERT_EQUAL(int(LoopSpanState::InSpan), int(CurrentLoop::evaluate(milliampsDc(0.5), settings).state));
}

void test_zero_based_input_span() {
    CurrentLoopSettings settings;
    settings.flag(CurrentLoopSettings::ZeroBased, true);
    const auto zero = CurrentLoop::evaluate(milliampsDc(0.0), settings);
    TEST_ASSERT_EQUAL(int(LoopSpanState::InSpan), int(zero.state));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.0, zero.percent);
    const auto mid = CurrentLoop::evaluate(milliampsDc(10.0), settings);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 50.0, mid.mapped);
    TEST_ASSERT_EQUAL(int(LoopSpanState::Above), int(CurrentLoop::evaluate(milliampsDc(20.5), settings).state));
    // 20-0 mA inverse through low > high.
    settings.lowTenths = 1000; settings.highTenths = 0;
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 75.0, CurrentLoop::evaluate(milliampsDc(5.0), settings).mapped);
    // The bar follows the 0-20 mA span.
    TEST_ASSERT_EQUAL_INT(250, BarReading::from(milliampsDc(5.0), DataStatus::Ok, nullptr, nullptr, &settings).counts);
}

void test_square_root_extraction() {
    CurrentLoopSettings settings{0, 10000, LoopUnit::Gpm, CurrentLoopSettings::SquareRoot | CurrentLoopSettings::WholeNumbers};
    TEST_ASSERT_TRUE(settings.valid());
    // 25 % DP signal (8 mA) is 50 % flow: the value and its percentage both (GitHub #276 feedback).
    const auto quarter = CurrentLoop::evaluate(milliampsDc(8.0), settings);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 50.0, quarter.percent);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 500.0, quarter.mapped);
    char text[32];
    TEST_ASSERT_TRUE(CurrentLoop::formatMapped(quarter, settings, nullptr, text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("500 GPM", text);
    TEST_ASSERT_TRUE(CurrentLoop::formatPercent(quarter, text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("50.0%", text);
    // Below zero: no flow (and no NaN); above the span: held at full scale.
    const auto below = CurrentLoop::evaluate(milliampsDc(3.0), settings), above = CurrentLoop::evaluate(milliampsDc(21.0), settings);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.0, below.mapped);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.0, below.percent);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1000.0, above.mapped);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 100.0, above.percent);
    TEST_ASSERT_EQUAL_INT(500, BarReading::from(milliampsDc(8.0), DataStatus::Ok, nullptr, nullptr, &settings).counts);
    // The same on a 0-20 mA input span: 5 mA is 25 % signal, 50 % flow.
    settings.flag(CurrentLoopSettings::ZeroBased, true);
    const auto zeroBased = CurrentLoop::evaluate(milliampsDc(5.0), settings);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 500.0, zeroBased.mapped);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 50.0, zeroBased.percent);
    // Linear is unchanged: 8 mA is 25 %.
    settings.flag(CurrentLoopSettings::ZeroBased, false);
    settings.flag(CurrentLoopSettings::SquareRoot, false);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 25.0, CurrentLoop::evaluate(milliampsDc(8.0), settings).percent);
}

void test_units_resolution_and_number() {
    char text[32];
    CurrentLoopSettings f{320, 2120, LoopUnit::Fahrenheit, 0};
    const auto mid = CurrentLoop::evaluate(milliampsDc(12.0), f);
    TEST_ASSERT_TRUE(CurrentLoop::formatMapped(mid, f, "HIGH", text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("122.0 °F HIGH", text);
    TEST_ASSERT_TRUE(CurrentLoop::formatNumber(mid, f, text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("122.0", text);

    const CurrentLoopSettings rh{0, 1000, LoopUnit::RelativeHumidity, 0};
    TEST_ASSERT_TRUE(CurrentLoop::formatMapped(CurrentLoop::evaluate(milliampsDc(12.0), rh), rh, nullptr, text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("50.0%RH", text);
    TEST_ASSERT_FALSE(rh.isDefaultPercent());

    // Auto: "%" only on the 0..100 span; % itself counts as a percentage anywhere.
    TEST_ASSERT_EQUAL_STRING("%", CurrentLoop::unitText(CurrentLoopSettings{}));
    TEST_ASSERT_EQUAL_STRING("", CurrentLoop::unitText(CurrentLoopSettings{0, 500, LoopUnit::Auto, 0}));
    TEST_ASSERT_TRUE((CurrentLoopSettings{0, 500, LoopUnit::Percent, 0}).isDefaultPercent());
    TEST_ASSERT_EQUAL_STRING("\"WC", CurrentLoop::unitName(LoopUnit::InchesWater));

    // Wide EPMS / airflow spans: whole units, no "-0".
    const CurrentLoopSettings cfm{0, 200000, LoopUnit::Cfm, CurrentLoopSettings::WholeNumbers};
    TEST_ASSERT_TRUE(cfm.valid());
    TEST_ASSERT_TRUE(CurrentLoop::formatMapped(CurrentLoop::evaluate(milliampsDc(16.0), cfm), cfm, nullptr, text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("15000 CFM", text);
    TEST_ASSERT_TRUE(CurrentLoop::formatNumber(CurrentLoop::evaluate(milliampsDc(3.9999), cfm), cfm, text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("0", text);

    // Limits and unknown bits are refused.
    TEST_ASSERT_FALSE((CurrentLoopSettings{CurrentLoopSettings::MaximumTenths + 1, 0, LoopUnit::Auto, 0}).valid());
    TEST_ASSERT_FALSE((CurrentLoopSettings{0, 1000, LoopUnit::Count, 0}).valid());
    TEST_ASSERT_FALSE((CurrentLoopSettings{0, 1000, LoopUnit::Auto, 0x80}).valid());

    // Whole-unit rounding and null/zero-capacity formatter guards.
    TEST_ASSERT_EQUAL_INT32(60, CurrentLoopSettings::roundWhole(55));
    TEST_ASSERT_EQUAL_INT32(-60, CurrentLoopSettings::roundWhole(-55));
    TEST_ASSERT_EQUAL_INT32(CurrentLoopSettings::MaximumTenths, CurrentLoopSettings::roundWhole(CurrentLoopSettings::MaximumTenths + 50));
    char sentinel = 'X';
    TEST_ASSERT_FALSE(CurrentLoop::formatMapped(mid, f, nullptr, nullptr, 0));
    TEST_ASSERT_FALSE(CurrentLoop::formatMapped(mid, f, nullptr, nullptr, 16));
    TEST_ASSERT_FALSE(CurrentLoop::formatMapped(mid, f, nullptr, &sentinel, 0));
    TEST_ASSERT_FALSE(CurrentLoop::formatPercent(mid, nullptr, 0));
    TEST_ASSERT_FALSE(CurrentLoop::formatPercent(mid, nullptr, 16));
    TEST_ASSERT_FALSE(CurrentLoop::formatPercent(mid, &sentinel, 0));
    TEST_ASSERT_EQUAL_CHAR('X', sentinel);
}

void test_presets() {
    TEST_ASSERT_EQUAL_UINT(11, LoopPresetCount);
    TEST_ASSERT_TRUE(LoopPresets[0].matches(CurrentLoopSettings{})); // 0..100 % is the default.
    for (const auto &preset : LoopPresets) {
        CurrentLoopSettings s;
        s.flag(CurrentLoopSettings::Namur | CurrentLoopSettings::ScaledPrimary, true);
        preset.apply(s);
        TEST_ASSERT_TRUE(s.valid());
        TEST_ASSERT_TRUE(preset.matches(s));
        TEST_ASSERT_TRUE(s.namur() && s.scaledPrimary()); // The rest of the settings stay.
    }
}

void test_csv_loop_columns() {
    char line[320];
    const std::string header = Csv::DmmHeader;
    TEST_ASSERT_NOT_EQUAL(std::string::npos, header.find(",peer_relative,loop_percent,loop_value,loop_unit,loop_state\r\n"));

    // Outside the loop mode: four empty columns.
    auto reading = milliampsDc(12.0);
    reading.timestampUs = 1000; reading.sequence = 7;
    std::strcpy(reading.mainText, "12.000");
    TEST_ASSERT_GREATER_THAN_UINT(0, Csv::dmm(reading, false, line, sizeof line));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, std::string(line).find(",0,0,0,,,,\r\n"));

    const CurrentLoopSettings f{320, 2120, LoopUnit::Fahrenheit, CurrentLoopSettings::Namur};
    TEST_ASSERT_GREATER_THAN_UINT(0, Csv::dmm(reading, false, line, sizeof line, &f));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, std::string(line).find(",0,0,0,50.0,122.0,\"°F\",in_span\r\n"), line);

    // An open 4-20 mA loop (< 1.0 mA): the state alone, whether NAMUR NE43 is on or off (also with residual microamps).
    const CurrentLoopSettings plainF{320, 2120, LoopUnit::Fahrenheit, 0};
    for (const auto *cfg : {&f, &plainF}) {
        for (const double ma : {0.0, 0.001}) {
            TEST_ASSERT_GREATER_THAN_UINT(0, Csv::dmm(milliampsDc(ma), false, line, sizeof line, cfg));
            TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, std::string(line).find(",0,0,0,,,,open\r\n"), line);
        }
    }

    // Between 1.0 and 4.0 mA without NAMUR: below the span, rounded to the screen's resolution (not -12.4938).
    TEST_ASSERT_GREATER_THAN_UINT(0, Csv::dmm(milliampsDc(2.001), false, line, sizeof line, &plainF));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, std::string(line).find(",-12.5,9.5,\"°F\",low\r\n"), line);

    // Whole units: the value without a decimal; a hair under 4 mA rounds to 0.0 %, not -0.0.
    CurrentLoopSettings ppm{0, 20000, LoopUnit::Ppm, CurrentLoopSettings::WholeNumbers};
    TEST_ASSERT_GREATER_THAN_UINT(0, Csv::dmm(milliampsDc(3.9999), false, line, sizeof line, &ppm));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, std::string(line).find(",0.0,0,\"ppm\",low\r\n"), line);

    // Square root: loop_percent is the flow's, as the value (8 mA on 0..1000 GPM: 50.0 %, 500 GPM).
    const CurrentLoopSettings flow{0, 10000, LoopUnit::Gpm, CurrentLoopSettings::SquareRoot | CurrentLoopSettings::WholeNumbers};
    TEST_ASSERT_GREATER_THAN_UINT(0, Csv::dmm(milliampsDc(8.0), false, line, sizeof line, &flow));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, std::string(line).find(",50.0,500,\"GPM\",in_span\r\n"), line);

    const auto ol = milliampsDc(0.0, DataStatus::Overload);
    TEST_ASSERT_GREATER_THAN_UINT(0, Csv::dmm(ol, false, line, sizeof line, &f));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, std::string(line).find(",,,,overload\r\n"), line);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_default_percent_span);
    RUN_TEST(test_below_and_above_span_distinct_from_overload);
    RUN_TEST(test_custom_and_inverse_endpoints);
    RUN_TEST(test_rejects_non_ma_dc_and_peer_relative);
    RUN_TEST(test_bar_scale_and_function_metadata);
    RUN_TEST(test_namur_ne43_states);
    RUN_TEST(test_zero_based_input_span);
    RUN_TEST(test_square_root_extraction);
    RUN_TEST(test_units_resolution_and_number);
    RUN_TEST(test_presets);
    RUN_TEST(test_csv_loop_columns);
    return UNITY_END();
}
