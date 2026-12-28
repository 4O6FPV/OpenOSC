// Wireless Module beeper (include/openosc/companion/beeper.hpp, GitHub #730):
// - pitches run 1000 to 5000 Hz in 100 Hz steps, the default 2700 Hz; duties 10 to 50 %, the default 25 %;
// - a saved 0 (older files) or a value not offered reads as the default, and the default saves as 0;
// - a tone written for 2700 Hz keeps its interval at another pitch, rests stay rests, within the module's range;
// - the module's LEDC counts for a duty (25 % of a 10-bit timer: 256, as before the setting).
#include "openosc/companion/beeper.hpp"
#include <unity.h>

using openosc::companion::Beeper;
using openosc::companion::BuzzerNote;

namespace {
void test_choices() {
    TEST_ASSERT_EQUAL_UINT(41, Beeper::PitchCount);
    TEST_ASSERT_EQUAL_UINT16(1000, Beeper::pitchAt(0));
    TEST_ASSERT_EQUAL_UINT16(5000, Beeper::pitchAt(Beeper::PitchCount - 1));
    TEST_ASSERT_EQUAL_UINT16(2700, Beeper::pitchAt(Beeper::pitchIndex(2700)));
    TEST_ASSERT_EQUAL_UINT16(Beeper::DefaultHz, Beeper::pitchAt(Beeper::PitchCount));
    TEST_ASSERT_EQUAL_UINT(9, Beeper::DutyCount);
    TEST_ASSERT_EQUAL_UINT8(25, Beeper::Duties[Beeper::dutyIndex(25)]);
    TEST_ASSERT_EQUAL_UINT8(25, Beeper::Duties[Beeper::dutyIndex(33)]); // Not offered: the default's row.
    TEST_ASSERT_FALSE(Beeper::pitchValid(2750));
    TEST_ASSERT_FALSE(Beeper::pitchValid(900));
    TEST_ASSERT_FALSE(Beeper::dutyValid(55));
}
void test_saved_values() {
    TEST_ASSERT_EQUAL_UINT16(2700, Beeper::pitch(0));
    TEST_ASSERT_EQUAL_UINT16(2400, Beeper::pitch(24));
    TEST_ASSERT_EQUAL_UINT16(2700, Beeper::pitch(51)); // 5100 Hz: not offered.
    TEST_ASSERT_EQUAL_UINT8(0, Beeper::storedPitch(2700));
    TEST_ASSERT_EQUAL_UINT8(24, Beeper::storedPitch(2400));
    TEST_ASSERT_EQUAL_UINT8(0, Beeper::storedPitch(2450));
    TEST_ASSERT_EQUAL_UINT8(25, Beeper::duty(0));
    TEST_ASSERT_EQUAL_UINT8(40, Beeper::duty(40));
    TEST_ASSERT_EQUAL_UINT8(25, Beeper::duty(42));
    TEST_ASSERT_EQUAL_UINT8(0, Beeper::storedDuty(25));
    TEST_ASSERT_EQUAL_UINT8(50, Beeper::storedDuty(50));
}
void test_scaled_tones() {
    const BuzzerNote pass{2700, 120}, fail{1400, 300}, rest{0, 80};
    TEST_ASSERT_EQUAL_UINT16(2700, Beeper::scaled(pass, 2700).frequencyHz);
    TEST_ASSERT_EQUAL_UINT16(2000, Beeper::scaled(pass, 2000).frequencyHz);
    TEST_ASSERT_EQUAL_UINT16(120, Beeper::scaled(pass, 2000).durationMs);
    TEST_ASSERT_EQUAL_UINT16(1037, Beeper::scaled(fail, 2000).frequencyHz); // 1400 x 2000 / 2700, rounded.
    TEST_ASSERT_EQUAL_UINT16(0, Beeper::scaled(rest, 4000).frequencyHz);
    TEST_ASSERT_EQUAL_UINT16(80, Beeper::scaled(rest, 4000).durationMs);
    TEST_ASSERT_TRUE(openosc::companion::validBuzzerNote(Beeper::scaled(fail, 1000))); // 519 Hz: in range.
    TEST_ASSERT_TRUE(Beeper::scaled({8000, 50}, 5000).frequencyHz <= openosc::companion::MaxBuzzerHz);
}
void test_module_counts() {
    TEST_ASSERT_EQUAL_UINT(256, Beeper::counts(25, 10)); // The module's fixed duty before the setting.
    TEST_ASSERT_EQUAL_UINT(512, Beeper::counts(50, 10));
    TEST_ASSERT_EQUAL_UINT(102, Beeper::counts(10, 10));
    TEST_ASSERT_EQUAL_UINT(256, Beeper::counts(0, 10)); // Not a duty: the default.
}
} // namespace

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_choices);
    RUN_TEST(test_saved_values);
    RUN_TEST(test_scaled_tones);
    RUN_TEST(test_module_counts);
    return UNITY_END();
}
