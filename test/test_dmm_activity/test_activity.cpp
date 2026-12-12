// Wake on measurement's DMM activity (include/openosc/measurement/dmm/activity.hpp, GitHub #169, #460, #522).
// The readings are built from the board's own range tables, so the same tests run for both models.
#include "openosc/application/measurement_wake.hpp"
#include "openosc/measurement/dmm/activity.hpp"
#include <cstdio>
#include <cstring>
#include <unity.h>

using namespace openosc;
using namespace openosc::dmm;

void setUp() {}
void tearDown() {}

namespace {
uint32_t sequence = 0;

const RangeInfo &range(Function function, unsigned index) {
    unsigned count = 0;
    const RangeInfo *ranges = Ranges::list(function, count);
    TEST_ASSERT_NOT_NULL(ranges);
    TEST_ASSERT_LESS_THAN_UINT(count, index);
    return ranges[index];
}
unsigned rangeCount(Function function) {
    unsigned count = 0;
    Ranges::list(function, count);
    return count;
}
Result packet(Kind kind, Quantity quantity, const char *unit, unsigned decimals) {
    Result result;
    result.kind = kind;
    result.sequence = ++sequence;
    result.decimals = uint8_t(decimals);
    result.primary.quantity = quantity;
    std::strncpy(result.unit, unit, sizeof result.unit - 1);
    return result;
}
// A value of `fraction` of the full scale of resistance range `index`, as that range shows it.
Result ohms(unsigned index, double fraction) {
    const RangeInfo &r = range(Function::Resistance, index);
    Result result = packet(Kind::Resistance, Quantity::Resistance, r.unit, r.decimals);
    result.primary.status = DataStatus::Ok;
    result.primary.si = r.maximumSi * fraction;
    std::snprintf(result.mainText, sizeof result.mainText, "%.*f", int(r.decimals), fraction * 100);
    return result;
}
Result ohmsOverload(unsigned index) {
    const RangeInfo &r = range(Function::Resistance, index);
    Result result = packet(Kind::Resistance, Quantity::Resistance, r.unit, r.decimals);
    result.primary.status = DataStatus::Overload;
    std::strcpy(result.mainText, "0L");
    return result;
}
Result rangeless(Kind kind, bool overload) {
    Result result = packet(kind, kind == Kind::Continuity ? Quantity::Resistance : Quantity::Voltage,
                           kind == Kind::Continuity ? "Ohm" : "V", kind == Kind::Continuity ? 1 : 3);
    result.primary.status = overload ? DataStatus::Overload : DataStatus::Ok;
    result.primary.si = overload ? 0 : kind == Kind::Continuity ? 12.3 : 0.612;
    std::strcpy(result.mainText, overload ? "0L" : kind == Kind::Continuity ? "12.3" : "0.612");
    return result;
}
}

// Probes open in Ohm (OL), then on a resistor: the issue's report.
void test_resistor_after_ol_counts() {
    ActivityDetector detector;
    const unsigned top = rangeCount(Function::Resistance) - 2; // ZT703S: not its 25 MOhm OL alias range.
    TEST_ASSERT_FALSE(detector.observe(ohmsOverload(top), true)); // The baseline.
    TEST_ASSERT_TRUE(detector.armed());
    TEST_ASSERT_FALSE(detector.observe(ohmsOverload(top), true));
    TEST_ASSERT_TRUE(detector.observe(ohms(0, 0.04), true)); // 10 Ohm of 250 (ZT703S).
}

// Open probes: OL in one range, or the controller hunting its range on OL packets, never counts.
void test_open_probes_stay_quiet() {
    ActivityDetector detector;
    const unsigned count = rangeCount(Function::Resistance);
    for (unsigned pass = 0; pass < 3; ++pass)
        for (unsigned index = 0; index + 1 < count; ++index) TEST_ASSERT_FALSE(detector.observe(ohmsOverload(index), true));
}

// A reading near the top of its range that flickers to OL is not activity: OL stands for the full scale.
void test_flicker_to_ol_at_the_top_of_a_range_does_not_count() {
    ActivityDetector detector;
    TEST_ASSERT_FALSE(detector.observe(ohms(1, 0.96), true));
    for (unsigned pass = 0; pass < 3; ++pass) {
        TEST_ASSERT_FALSE(detector.observe(ohmsOverload(1), true));
        TEST_ASSERT_FALSE(detector.observe(ohms(1, 0.95), true));
    }
}

// Open probes hunting on OL, then a part just above the lower range's full scale on the next range:
// contact, although OL taken as that range's full scale would be only 0.4 % away. OL and a value
// compare in SI only when both name the same range; an OL whose range is unknown stays a state.
void test_contact_after_an_ol_hunt_over_a_range_boundary_counts() {
    const double ratio = range(Function::Resistance, 0).maximumSi / range(Function::Resistance, 1).maximumSi;
    ActivityDetector detector;
    TEST_ASSERT_FALSE(detector.observe(ohmsOverload(1), true));
    TEST_ASSERT_FALSE(detector.observe(ohmsOverload(0), true));
    TEST_ASSERT_TRUE(detector.observe(ohms(1, 1.004 * ratio), true)); // 251 Ohm on 2.5 kOhm (ZT703S).
    TEST_ASSERT_TRUE(detector.observe(ohmsOverload(0), true));        // Off again, OL in the lower range.

    Result unknown = ohmsOverload(1);
    unknown.decimals = 255; // No range named.
    detector.reset();
    TEST_ASSERT_FALSE(detector.observe(ohms(1, 0.96), true)); // The baseline.
    TEST_ASSERT_FALSE(detector.observe(ohms(1, 0.97), true)); // Same range, under the threshold.
    TEST_ASSERT_TRUE(detector.observe(unknown, true));
    TEST_ASSERT_TRUE(detector.observe(ohms(1, 0.96), true));
}

// Taking the probes off a resistor (a value, then OL) counts as moving the reading does.
void test_ol_after_a_low_reading_counts() {
    ActivityDetector detector;
    TEST_ASSERT_FALSE(detector.observe(ohms(0, 0.04), true));
    TEST_ASSERT_TRUE(detector.observe(ohmsOverload(0), true));
}

// AUTO moves to another range: the readings compare in SI against 10 % of the larger full scale.
void test_resistor_change_across_ranges_counts() {
    ActivityDetector detector;
    TEST_ASSERT_FALSE(detector.observe(ohms(0, 0.04), true));
    TEST_ASSERT_TRUE(detector.observe(ohms(1, 0.4), true)); // 10 Ohm to 1 kOhm (ZT703S).
    TEST_ASSERT_TRUE(detector.observe(ohms(0, 0.04), true)); // And back.
}

void test_small_move_over_a_range_boundary_does_not_count() {
    ActivityDetector detector;
    const double ratio = range(Function::Resistance, 0).maximumSi / range(Function::Resistance, 1).maximumSi;
    TEST_ASSERT_FALSE(detector.observe(ohms(0, 0.98), true));
    TEST_ASSERT_FALSE(detector.observe(ohms(1, 1.02 * ratio), true));
    TEST_ASSERT_FALSE(detector.observe(ohms(0, 0.98), true));
}

// In one range nothing changed: the threshold is 10 % of its full scale in counts, from the reference.
void test_moves_within_a_range() {
    ActivityDetector detector;
    TEST_ASSERT_FALSE(detector.observe(ohms(2, 0.10), true));
    TEST_ASSERT_FALSE(detector.observe(ohms(2, 0.15), true));
    TEST_ASSERT_TRUE(detector.observe(ohms(2, 0.21), true));
    TEST_ASSERT_FALSE(detector.observe(ohms(2, 0.25), true)); // The reference moved to 0.21.
}

// Continuity and the diode have no range: OL to a value and back counts, a value after a value does not.
void test_continuity_and_diode() {
    for (const Kind kind : {Kind::Continuity, Kind::Diode}) {
        ActivityDetector detector;
        TEST_ASSERT_FALSE(detector.observe(rangeless(kind, true), true));
        TEST_ASSERT_FALSE(detector.observe(rangeless(kind, true), true));
        TEST_ASSERT_TRUE(detector.observe(rangeless(kind, false), true));
        TEST_ASSERT_FALSE(detector.observe(rangeless(kind, false), true));
        TEST_ASSERT_TRUE(detector.observe(rangeless(kind, true), true));
    }
}

// Another function or an unusable reading is a new baseline, never activity. A blank in the Ohm group
// (no number yet, as while ranging or measuring a capacitor) keeps the reference (GitHub #460).
void test_baseline_rules_stay() {
    ActivityDetector detector;
    TEST_ASSERT_FALSE(detector.observe(rangeless(Kind::Continuity, true), true));
    TEST_ASSERT_FALSE(detector.observe(ohms(0, 0.04), true)); // Another function.
    Result blank = packet(Kind::Resistance, Quantity::Resistance, "Ohm", 255);
    blank.primary.status = DataStatus::NoReading;
    TEST_ASSERT_FALSE(detector.observe(blank, true));
    TEST_ASSERT_TRUE(detector.armed());
    TEST_ASSERT_TRUE(detector.observe(ohms(1, 0.5), true)); // 10 Ohm to 1.25 kOhm (ZT703S) across the blank.
    TEST_ASSERT_FALSE(detector.observe(ohmsOverload(1), false)); // Unusable: dropped.
    TEST_ASSERT_FALSE(detector.armed());
    TEST_ASSERT_FALSE(detector.observe(ohms(0, 0.04), true));
}

// The millivolt functions stay out, OL included.
void test_millivolts_stay_excluded() {
    ActivityDetector detector;
    const RangeInfo &r = range(Function::MillivoltsDc, 0);
    Result overload = packet(Kind::Dc, Quantity::Voltage, r.unit, r.decimals);
    overload.primary.status = DataStatus::Overload;
    std::strcpy(overload.mainText, "0L");
    Result value = packet(Kind::Dc, Quantity::Voltage, r.unit, r.decimals);
    value.primary.status = DataStatus::Ok;
    value.primary.si = r.maximumSi * 0.01;
    TEST_ASSERT_FALSE(detector.observe(overload, true));
    TEST_ASSERT_FALSE(detector.observe(value, true));
    TEST_ASSERT_FALSE(detector.armed());
}

// Through MeasurementWake, as the controller polls it with OL now passed as usable.
void test_wake_from_ol_through_the_poll() {
    MeasurementWake wake;
    MeasurementWake::Pass pass;
    pass.wake = IdleSettings::Wake::Meter;
    pass.mode = MeasurementMode::Multimeter;
    pass.instrument = true;
    pass.usable = true;
    const Result open = ohmsOverload(rangeCount(Function::Resistance) - 2);
    pass.reading = &open;
    TEST_ASSERT_FALSE(wake.poll(pass));
    const Result shorted = ohms(0, 0.001);
    pass.reading = &shorted;
    TEST_ASSERT_TRUE(wake.poll(pass));
    TEST_ASSERT_FALSE(wake.poll(pass)); // The same packet again.
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_resistor_after_ol_counts);
    RUN_TEST(test_open_probes_stay_quiet);
    RUN_TEST(test_flicker_to_ol_at_the_top_of_a_range_does_not_count);
    RUN_TEST(test_contact_after_an_ol_hunt_over_a_range_boundary_counts);
    RUN_TEST(test_ol_after_a_low_reading_counts);
    RUN_TEST(test_resistor_change_across_ranges_counts);
    RUN_TEST(test_small_move_over_a_range_boundary_does_not_count);
    RUN_TEST(test_moves_within_a_range);
    RUN_TEST(test_continuity_and_diode);
    RUN_TEST(test_baseline_rules_stay);
    RUN_TEST(test_millivolts_stay_excluded);
    RUN_TEST(test_wake_from_ol_through_the_poll);
    return UNITY_END();
}
