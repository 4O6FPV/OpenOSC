// The FFT waterfall's history (include/openosc/ui/scope/waterfall.hpp, GitHub #571): rows a record,
// the sweep and its repaint ranges, clearing on another axis or geometry, the bytes it may use, the
// levels and the palette. The Scope view's own checks are in test/ui_screens.
#include "openosc/ui/scope/options.hpp"
#include "openosc/ui/scope/waterfall.hpp"
#include <cmath>
#include <cstring>
#include <limits>
#include <unity.h>

using namespace openosc::plot;

void setUp() {}
void tearDown() {}

namespace {
alignas(4) uint8_t bytes[4096];
WaterfallHistory::Key key(uint32_t sequence, double binHz = 1000) { return {uint64_t(sequence) * 1000, sequence, 1025, binHz}; }
// Appends the row of `sequence` filled with `level` when the history wants it; false otherwise.
bool add(WaterfallHistory &h, uint32_t sequence, uint8_t level, unsigned width = 10, unsigned height = 4, double binHz = 1000) {
    if (!h.wants(key(sequence, binHz), width, height)) return false;
    uint8_t *row = h.append(key(sequence, binHz), width, height);
    TEST_ASSERT_NOT_NULL(row);
    std::memset(row, level, width);
    return true;
}
} // namespace

void test_zero_bytes_are_an_empty_history() {
    std::memset(bytes, 0, sizeof bytes);
    WaterfallHistory h(bytes, sizeof bytes);
    TEST_ASSERT_TRUE(h.empty());
    TEST_ASSERT_NULL(h.row(0));
    const auto change = h.take();
    TEST_ASSERT_FALSE(change.whole);
    TEST_ASSERT_EQUAL_UINT(0, change.rows);
}

void test_header_in_an_unaligned_or_short_span() {
    alignas(8) uint8_t region[96]{};
    region[0] = region[95] = 0xa5;
    WaterfallHistory unaligned(region + 1, 94);
    TEST_ASSERT_TRUE(add(unaligned, 1, 34));
    TEST_ASSERT_EQUAL_UINT8(34, unaligned.row(0)[0]);
    TEST_ASSERT_EQUAL_UINT8(0xa5, region[0]);
    TEST_ASSERT_EQUAL_UINT8(0xa5, region[95]);

    WaterfallHistory shortSpan(region, 1);
    shortSpan.clear();
    shortSpan.redraw();
    TEST_ASSERT_TRUE(shortSpan.empty());
    TEST_ASSERT_FALSE(shortSpan.wants(key(1), 10, 4));
    TEST_ASSERT_NULL(shortSpan.append(key(1), 10, 4));
    TEST_ASSERT_FALSE(shortSpan.take().whole);
    TEST_ASSERT_EQUAL_UINT8(0xa5, region[0]);
}

void test_one_row_a_record_none_for_a_repaint() {
    std::memset(bytes, 0, sizeof bytes);
    WaterfallHistory h(bytes, sizeof bytes);
    TEST_ASSERT_TRUE(add(h, 1, 10));
    TEST_ASSERT_FALSE(add(h, 1, 11)); // The same record again: a repaint.
    TEST_ASSERT_TRUE(add(h, 2, 20));
    TEST_ASSERT_EQUAL_UINT(2, h.count());
    TEST_ASSERT_EQUAL_UINT(2, h.head());
    TEST_ASSERT_EQUAL_UINT8(10, h.row(0)[9]);
    TEST_ASSERT_EQUAL_UINT8(20, h.row(1)[0]);
    TEST_ASSERT_NULL(h.row(2));
}

void test_the_sweep_wraps_and_keeps_rows_in_place() {
    std::memset(bytes, 0, sizeof bytes);
    WaterfallHistory h(bytes, sizeof bytes);
    for (uint32_t s = 1; s <= 6; ++s) TEST_ASSERT_TRUE(add(h, s, uint8_t(s)));
    TEST_ASSERT_EQUAL_UINT(4, h.count());
    TEST_ASSERT_EQUAL_UINT(2, h.head()); // Rows 5 and 6 replaced rows 1 and 2.
    const uint8_t expected[] = {5, 6, 3, 4};
    for (unsigned y = 0; y < 4; ++y) TEST_ASSERT_EQUAL_UINT8(expected[y], h.row(y)[0]);
}

void test_take_reports_the_new_rows_or_the_whole_plot() {
    std::memset(bytes, 0, sizeof bytes);
    WaterfallHistory h(bytes, sizeof bytes);
    add(h, 1, 1);
    TEST_ASSERT_TRUE(h.take().whole); // The first row replaces the empty plot.
    add(h, 2, 2);
    auto change = h.take();
    TEST_ASSERT_FALSE(change.whole);
    TEST_ASSERT_EQUAL_UINT(1, change.first);
    TEST_ASSERT_EQUAL_UINT(1, change.rows);
    TEST_ASSERT_EQUAL_UINT(0, h.take().rows); // Taken.
    add(h, 3, 3);
    add(h, 4, 4);
    add(h, 5, 5); // Two rows before the next take: rows 2, 3 then 0 (wrapped).
    change = h.take();
    TEST_ASSERT_FALSE(change.whole);
    TEST_ASSERT_EQUAL_UINT(2, change.first);
    TEST_ASSERT_EQUAL_UINT(3, change.rows);
    for (uint32_t s = 6; s <= 10; ++s) add(h, s, 1); // More rows than the plot holds.
    TEST_ASSERT_TRUE(h.take().whole);
    h.redraw();
    TEST_ASSERT_TRUE(h.take().whole);
}

void test_another_axis_or_geometry_clears_the_rows() {
    std::memset(bytes, 0, sizeof bytes);
    WaterfallHistory h(bytes, sizeof bytes);
    add(h, 1, 7);
    add(h, 2, 7);
    h.take();
    TEST_ASSERT_TRUE(add(h, 3, 9, 10, 4, 500)); // Another bin spacing.
    TEST_ASSERT_EQUAL_UINT(1, h.count());
    TEST_ASSERT_TRUE(h.take().whole);
    TEST_ASSERT_EQUAL_UINT8(9, h.row(0)[0]);
    TEST_ASSERT_TRUE(add(h, 3, 4, 12, 4, 500)); // Another width: the same record makes the first row again.
    TEST_ASSERT_EQUAL_UINT(1, h.count());
    TEST_ASSERT_EQUAL_UINT(12, h.width());
    TEST_ASSERT_TRUE(add(h, 3, 4, 12, 6, 500)); // Another height.
    TEST_ASSERT_EQUAL_UINT(6, h.height());
    TEST_ASSERT_EQUAL_UINT(1, h.count());
}

void test_clear_zeroes_rows_and_asks_for_the_whole_plot() {
    std::memset(bytes, 0, sizeof bytes);
    WaterfallHistory h(bytes, sizeof bytes);
    add(h, 1, 33);
    h.take();
    h.clear();
    TEST_ASSERT_TRUE(h.empty());
    TEST_ASSERT_TRUE(h.take().whole);
    TEST_ASSERT_EQUAL_UINT8(0, bytes[0]);
    TEST_ASSERT_TRUE(add(h, 1, 1)); // The shown record makes the first row again.
}

void test_rows_never_reach_the_header() {
    std::memset(bytes, 0xa5, sizeof bytes); // Any content outside the history: clear() makes it zero.
    WaterfallHistory h(bytes, sizeof bytes);
    h.clear();
    const unsigned width = 300;
    TEST_ASSERT_TRUE(add(h, 1, 63, width, 100));
    TEST_ASSERT_TRUE(h.height() < 100 && h.height() * width + 40 <= sizeof bytes);
    for (uint32_t s = 2; s < 40; ++s) add(h, s, 63, width, 100);
    TEST_ASSERT_EQUAL_UINT(h.height(), h.count());
    TEST_ASSERT_FALSE(h.wants(key(39), width, 100)); // The header survived the rows: the newest record is known.
    TEST_ASSERT_NULL(h.append(key(40), 70000, 4)); // A row wider than the bytes fits nowhere.
}

void test_levels_span_the_scale() {
    TEST_ASSERT_EQUAL_UINT8(0, WaterfallHistory::level(0));
    TEST_ASSERT_EQUAL_UINT8(0, WaterfallHistory::level(-1));
    TEST_ASSERT_EQUAL_UINT8(0, WaterfallHistory::level(NAN));
    TEST_ASSERT_EQUAL_UINT8(32, WaterfallHistory::level(.5f));
    TEST_ASSERT_EQUAL_UINT8(63, WaterfallHistory::level(1));
    TEST_ASSERT_EQUAL_UINT8(63, WaterfallHistory::level(7));
    TEST_ASSERT_EQUAL_UINT8(63, WaterfallHistory::level(std::numeric_limits<float>::max()));
    TEST_ASSERT_EQUAL_UINT8(63, WaterfallHistory::level(INFINITY));
}

void test_the_palette_rises_from_black_to_white() {
    TEST_ASSERT_EQUAL_HEX16(0x0000, WaterfallPalette[0]);
    TEST_ASSERT_EQUAL_HEX16(0xffff, WaterfallPalette[WaterfallHistory::Levels - 1]);
    // Each step brightens (the sum of the 5/6/5-bit channels never falls) and no two levels share a colour.
    const auto luma = [](uint16_t c) { return (c >> 11) * 2 + ((c >> 5) & 63) + (c & 31) * 2; };
    for (unsigned i = 1; i < WaterfallHistory::Levels; ++i) {
        TEST_ASSERT_NOT_EQUAL(WaterfallPalette[i - 1], WaterfallPalette[i]);
        TEST_ASSERT_TRUE_MESSAGE(luma(WaterfallPalette[i]) + 8 >= luma(WaterfallPalette[i - 1]), "a level much darker than the one below");
    }
}

void test_the_view_is_stored_last_and_keeps_rows_for_trace_settings() {
    Options o;
    o.mode = Mode::Waterfall;
    TEST_ASSERT_TRUE(o.valid());
    TEST_ASSERT_TRUE(o.showsSpectrum() && o.spectrumOnly() && !o.showsMath());
    Options stored = o;
    stored.mode = Mode(unsigned(Mode::Waterfall) + 1);
    TEST_ASSERT_FALSE(stored.valid());
    TEST_ASSERT_EQUAL_UINT(4, unsigned(Mode::Waterfall)); // Stored and listed after Y-T+FFT.
    Options kept = o;
    kept.channels[0].gainPercent = 200;
    kept.persistenceMs = 1000;
    kept.spectrum.averages = 16;
    kept.spectrum.thd = true;
    TEST_ASSERT_TRUE(o.sameWaterfall(kept));
    TEST_ASSERT_FALSE(o.sameTransform(kept));
    const auto differs = [&](void (*change)(Options &)) { Options c = o; change(c); return !o.sameWaterfall(c); };
    TEST_ASSERT_TRUE(differs([](Options &c) { c.zoom = 2; }));
    TEST_ASSERT_TRUE(differs([](Options &c) { c.panPpb = 1; }));
    TEST_ASSERT_TRUE(differs([](Options &c) { c.squareGrid = true; }));
    TEST_ASSERT_TRUE(differs([](Options &c) { c.spectrum.channel = 1; }));
    TEST_ASSERT_TRUE(differs([](Options &c) { c.spectrum.window = openosc::scope::SpectrumWindow::Blackman; }));
    TEST_ASSERT_TRUE(differs([](Options &c) { c.spectrum.scale = openosc::scope::SpectrumScale::Linear; }));
    TEST_ASSERT_TRUE(differs([](Options &c) { c.spectrum.removeDc = false; }));
    TEST_ASSERT_TRUE(differs([](Options &c) { c.spectrum.fullRate = true; }));
    TEST_ASSERT_TRUE(differs([](Options &c) { c.mode = Mode::Spectrum; }));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_zero_bytes_are_an_empty_history);
    RUN_TEST(test_header_in_an_unaligned_or_short_span);
    RUN_TEST(test_one_row_a_record_none_for_a_repaint);
    RUN_TEST(test_the_sweep_wraps_and_keeps_rows_in_place);
    RUN_TEST(test_take_reports_the_new_rows_or_the_whole_plot);
    RUN_TEST(test_another_axis_or_geometry_clears_the_rows);
    RUN_TEST(test_clear_zeroes_rows_and_asks_for_the_whole_plot);
    RUN_TEST(test_rows_never_reach_the_header);
    RUN_TEST(test_levels_span_the_scale);
    RUN_TEST(test_the_palette_rises_from_black_to_white);
    RUN_TEST(test_the_view_is_stored_last_and_keeps_rows_for_trace_settings);
    return UNITY_END();
}
