// The channel menu's Type row (GitHub #324): Voltage or Current, above Probe.
// - Current offers the clamp sensitivities 100, 10 and 1 mV/A (ratios 10, 100 and 1000 A/V);
// - each channel remembers the last ratio of each type (GitHub #828);
// - Scale and Probe show amperes for Current, volts as before for Voltage.
#include "openosc/ui/editors/scope_editor.hpp"
#include "openosc/i18n/text.hpp"
#include <cstring>
#include <unity.h>

using namespace openosc;
using Row = ui::ChannelEditor::Row;

namespace {
char text[48];

ui::ChannelEditor editor(const ScopeRequest &request = {}) {
    ui::ChannelEditor channel;
    channel.begin(request, plot::Options{}, 0);
    return channel;
}
const char *optionName(const ui::ChannelEditor &channel, unsigned row, unsigned index) {
    channel.optionName(row, index, text, sizeof text);
    return text;
}
const char *value(const ui::ChannelEditor &channel, unsigned row) {
    channel.value(row, text, sizeof text);
    return text;
}
} // namespace

void setUp() {}
void tearDown() { i18n::select(i18n::English); }

void test_type_row_stands_above_probe() {
    auto channel = editor();
    TEST_ASSERT_EQUAL_UINT(Row::Coupling + 1, Row::ProbeType);
    TEST_ASSERT_EQUAL_UINT(Row::ProbeType + 1, Row::Probe);
    TEST_ASSERT_EQUAL_UINT(unsigned(TextId::ProbeType), unsigned(channel.nameId(Row::ProbeType)));
    TEST_ASSERT_EQUAL_UINT(unsigned(TextId::Probe), unsigned(channel.nameId(Row::Probe)));
    TEST_ASSERT_EQUAL_UINT(2, channel.options(Row::ProbeType));
    TEST_ASSERT_EQUAL_STRING("Voltage", optionName(channel, Row::ProbeType, 0));
    TEST_ASSERT_EQUAL_STRING("Current", optionName(channel, Row::ProbeType, 1));
    TEST_ASSERT_EQUAL_UINT(0, channel.option(Row::ProbeType));
}

void test_current_offers_clamp_sensitivities() {
    auto channel = editor();
    TEST_ASSERT_TRUE(channel.choose(Row::ProbeType, 1));
    TEST_ASSERT_EQUAL_UINT(1, channel.option(Row::ProbeType));
    TEST_ASSERT_EQUAL_UINT(3, channel.options(Row::Probe));
    TEST_ASSERT_EQUAL_STRING("100mV/A", optionName(channel, Row::Probe, 0));
    TEST_ASSERT_EQUAL_STRING("10mV/A", optionName(channel, Row::Probe, 1));
    TEST_ASSERT_EQUAL_STRING("1mV/A", optionName(channel, Row::Probe, 2));
    TEST_ASSERT_TRUE(channel.choose(Row::Probe, 1));
    TEST_ASSERT_EQUAL_UINT32(100, channel.request().probeNumerator[0]); // 10 mV/A: 100 A/V.
    TEST_ASSERT_EQUAL_UINT32(1, channel.request().probeDenominator[0]);
    TEST_ASSERT_EQUAL_UINT(1, channel.option(Row::Probe));
    TEST_ASSERT_EQUAL_STRING("10mV/A", value(channel, Row::Probe));
}

void test_first_switch_keeps_a_preset_of_the_new_type() {
    ScopeRequest request;
    auto channel = editor(request); // 1:1 is no current preset: 100 mV/A.
    TEST_ASSERT_TRUE(channel.choose(Row::ProbeType, 1));
    TEST_ASSERT_EQUAL_UINT32(10, channel.request().probeNumerator[0]);
    TEST_ASSERT_EQUAL(scope::ProbeKind::Voltage, channel.request().probeKind[1]); // The other channel stays.
    request.probeNumerator[0] = 100; // x100 is also 10 mV/A.
    channel = editor(request);
    TEST_ASSERT_TRUE(channel.choose(Row::ProbeType, 1));
    TEST_ASSERT_EQUAL_UINT32(100, channel.request().probeNumerator[0]);
    TEST_ASSERT_TRUE(channel.choose(Row::ProbeType, 0)); // And back: x100.
    TEST_ASSERT_EQUAL(scope::ProbeKind::Voltage, channel.request().probeKind[0]);
    TEST_ASSERT_EQUAL_UINT32(100, channel.request().probeNumerator[0]);
    TEST_ASSERT_EQUAL_STRING("100:1", value(channel, Row::Probe));
}

void test_switching_back_restores_each_voltage_preset_and_clamp() {
    for (auto voltage : scope::ProbeAttenuation::Values) {
        ScopeRequest request;
        request.probeNumerator[0] = voltage;
        auto channel = editor(request);
        channel.adjust(Row::ProbeType, 1);
        channel.adjust(Row::ProbeType, 1);
        TEST_ASSERT_EQUAL_UINT(voltage, channel.request().probeNumerator[0]);
        TEST_ASSERT_EQUAL_UINT(1, channel.request().probeDenominator[0]);
        if (voltage == 1) TEST_ASSERT_EQUAL_STRING("500mV", value(channel, Row::Scale));
        for (unsigned i = 0; i < scope::ProbeAttenuation::CurrentCount; ++i) {
            TEST_ASSERT_TRUE(channel.choose(Row::ProbeType, 1));
            TEST_ASSERT_TRUE(channel.choose(Row::Probe, i));
            TEST_ASSERT_TRUE(channel.choose(Row::ProbeType, 0));
            TEST_ASSERT_EQUAL_UINT(voltage, channel.request().probeNumerator[0]);
            TEST_ASSERT_TRUE(channel.choose(Row::ProbeType, 1));
            TEST_ASSERT_EQUAL_UINT(i, channel.option(Row::Probe));
            TEST_ASSERT_TRUE(channel.choose(Row::ProbeType, 0));
        }
    }
}

void test_channels_keep_non_preset_ratios_and_reselecting_type_does_nothing() {
    ScopeRequest request;
    request.probeNumerator[0] = 5; request.probeDenominator[0] = 2;
    request.probeKind[1] = scope::ProbeKind::Current;
    request.probeNumerator[1] = 1000; request.probeDenominator[1] = 185;
    auto channel = editor(request);
    TEST_ASSERT_TRUE(channel.choose(Row::ProbeType, 0));
    TEST_ASSERT_TRUE(channel.request().same(request));
    channel.adjust(Row::ProbeType, 1);
    channel.adjust(Row::Channel, 1);
    channel.adjust(Row::ProbeType, 1);
    channel.adjust(Row::ProbeType, 1);
    TEST_ASSERT_EQUAL_STRING("185mV/A", value(channel, Row::Probe));
    channel.adjust(Row::Channel, 1);
    channel.adjust(Row::ProbeType, 1);
    TEST_ASSERT_EQUAL_UINT(5, channel.request().probeNumerator[0]);
    TEST_ASSERT_EQUAL_UINT(2, channel.request().probeDenominator[0]);
    TEST_ASSERT_EQUAL_UINT(1000, channel.request().probeNumerator[1]);
    TEST_ASSERT_EQUAL_UINT(185, channel.request().probeDenominator[1]);
}

void test_scale_follows_the_unit() {
    ScopeRequest request;
    request.probeNumerator[0] = 10;
    auto channel = editor(request); // 500 mV at the input (range 5) x10.
    TEST_ASSERT_EQUAL_STRING("5V", optionName(channel, Row::Scale, 5));
    request.probeKind[0] = scope::ProbeKind::Current; // At 100 mV/A, 500 mV is 5 A.
    channel = editor(request);
    TEST_ASSERT_EQUAL_STRING("5A", optionName(channel, Row::Scale, 5));
    TEST_ASSERT_EQUAL_STRING("200mA", optionName(channel, Row::Scale, 0)); // 20 mV.
}

void test_a_ratio_outside_the_presets_shows_its_sensitivity() {
    ScopeRequest request;
    request.probeKind[0] = scope::ProbeKind::Current;
    request.probeNumerator[0] = 1000; request.probeDenominator[0] = 185; // An ACS712 at 185 mV/A.
    auto channel = editor(request);
    TEST_ASSERT_EQUAL_UINT(3, channel.option(Row::Probe)); // None of the options.
    TEST_ASSERT_EQUAL_STRING("185mV/A", value(channel, Row::Probe));
}

void test_type_names_are_translated() {
    i18n::select(i18n::find("uk"));
    auto channel = editor();
    TEST_ASSERT_EQUAL_STRING("Напруга", optionName(channel, Row::ProbeType, 0));
    TEST_ASSERT_EQUAL_STRING("Струм", optionName(channel, Row::ProbeType, 1));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_type_row_stands_above_probe);
    RUN_TEST(test_current_offers_clamp_sensitivities);
    RUN_TEST(test_first_switch_keeps_a_preset_of_the_new_type);
    RUN_TEST(test_switching_back_restores_each_voltage_preset_and_clamp);
    RUN_TEST(test_channels_keep_non_preset_ratios_and_reselecting_type_does_nothing);
    RUN_TEST(test_scale_follows_the_unit);
    RUN_TEST(test_a_ratio_outside_the_presets_shows_its_sensitivity);
    RUN_TEST(test_type_names_are_translated);
    return UNITY_END();
}
