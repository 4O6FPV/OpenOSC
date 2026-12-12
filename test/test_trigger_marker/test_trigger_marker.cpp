// The trigger marker's column over consecutive records a few points apart at a fixed pan (issue #526):
// the panned window moves with the record length by a fraction of a pixel.
#include "openosc/ui/scope/viewport.hpp"
#include <unity.h>

using namespace openosc;
using namespace openosc::plot;

void setUp() {}
void tearDown() {}

namespace {
constexpr unsigned Square = 291, Plain = 300; // Square grid: ten 29-pixel divisions.
scope::FrameMetadata record(uint32_t samples) {
    scope::FrameMetadata m;
    m.samples = m.ring = samples;
    m.timebaseNs = 1000;
    m.samplesPerSecond = {140000000, 1};
    m.channels[0].enabled = true;
    m.triggered = m.pretriggerKnown = true;
    m.triggerIndex = m.pretrigger = (samples - 1) / 2; // Pretrigger 50 %, rounded down to a point.
    return m;
}
Viewport window(const scope::FrameMetadata &m, int32_t pan, unsigned width = Square) {
    Options o;
    o.panPpb = pan;
    Viewport v;
    TEST_ASSERT_TRUE(v.calculate(m, o, width, 200));
    return v;
}
int32_t division(const scope::FrameMetadata &m) { // TraceMove::panStep, coarse.
    const auto span = window(m, 0).spanQ16;
    return int32_t(double(span) / 65536 * Options::PanFull / (m.samples - 1) / 10 + .5);
}
} // namespace

void test_marker_keeps_column_across_record_lengths() {
    const auto full = record(65536), shorter = record(65528);
    const int32_t pan = 2 * division(full);
    const auto a = window(full, pan), b = window(shorter, pan);
    const int64_t pa = int64_t(full.triggerIndex) * 65536, pb = int64_t(shorter.triggerIndex) * 65536;
    TEST_ASSERT_NOT_EQUAL(a.positionX(pa), b.positionX(pb)); // Truncated, the marker flips a column.
    int x = a.positionX(pa);
    for (int i = 0; i < 6; ++i) {
        const bool odd = i & 1;
        x = (odd ? b : a).keptX(odd ? pb : pa, x);
        TEST_ASSERT_EQUAL_INT(a.positionX(pa), x);
    }
}

void test_marker_follows_a_pixel_step() {
    const auto m = record(65536);
    const auto before = window(m, 0, Plain);
    const int64_t at = int64_t(m.triggerIndex) * 65536;
    const int x = before.positionX(at); // Mid-column (149.5).
    const auto pixel = int32_t(double(before.spanQ16) / (Plain - 1) * Options::PanFull / (double(m.samples - 1) * 65536) + .5);
    TEST_ASSERT_EQUAL_INT(x - 1, window(m, pixel, Plain).keptX(at, x));
    TEST_ASSERT_EQUAL_INT(x + 1, window(m, -pixel, Plain).keptX(at, x));
    TEST_ASSERT_EQUAL_INT(x, before.keptX(at, x));
    TEST_ASSERT_EQUAL_INT(x, before.keptX(at, x + 1)); // Not within a quarter column of x + 1.
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_marker_keeps_column_across_record_lengths);
    RUN_TEST(test_marker_follows_a_pixel_step);
    return UNITY_END();
}
