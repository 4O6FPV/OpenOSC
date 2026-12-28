// The GlyphCache behind the font pack's glyph loader (src/ui/external_fonts/glyph_cache.cpp): a glyph
// is read once and kept in the bytes it needs, the least recently used ones go when a new one needs
// their room, the others keep their bytes as they move down, glyphs that fit together are not read
// again whatever was held before, a failed read keeps nothing, a lookup never reads, the bytes after a
// glyph are zero (LVGL's RLE reader looks one ahead), a glyph larger than the memory is refused. The
// pixels through the real loader and the FAT volume: the private suite (tests/native/cjk_fonts).
#include "openosc/ui/external_fonts/glyph_cache.hpp"
#include <cstring>
#include <list>
#include <unity.h>

using openosc::fonts::GlyphCache;

namespace {
struct Source {
    unsigned reads = 0;
    bool failing = false;
} source;
uint8_t value(uint32_t key, uint32_t index) { return uint8_t(key * 31 + index * 7 + 1); }
bool load(void *, uint32_t key, uint8_t *data, uint32_t bytes) {
    ++source.reads;
    if (source.failing) return false;
    for (uint32_t i = 0; i < bytes; ++i) data[i] = value(key, i);
    return true;
}
constexpr uint32_t Glyph = GlyphCache::footprint(5); // What each glyph of the plain tests takes.
constexpr uint32_t Capacity = 6144;
alignas(4) uint8_t memory[Capacity + 4];
GlyphCache cache(uint32_t capacity) { // Memory with any content, as after a reset.
    std::memset(memory, 0xee, sizeof memory);
    return {memory, capacity};
}
void holds(const uint8_t *data, uint32_t key, uint32_t bytes = 5) {
    TEST_ASSERT_NOT_NULL(data);
    TEST_ASSERT_TRUE(data >= memory && data + bytes < memory + Capacity);
    for (uint32_t i = 0; i < bytes; ++i) TEST_ASSERT_EQUAL_UINT8(value(key, i), data[i]);
    TEST_ASSERT_EQUAL_UINT8(0, data[bytes]);
}
const uint8_t *get(GlyphCache &glyphs, uint32_t key, uint32_t bytes = 5) { return glyphs.get(key, bytes, load, nullptr); }
const uint8_t *lookup(GlyphCache &glyphs, uint32_t key, uint32_t bytes = 5) { return glyphs.get(key, bytes, nullptr, nullptr); }
} // namespace

void setUp() { source = {}; }
void tearDown() {}

void test_a_glyph_is_read_once_and_kept() {
    GlyphCache glyphs = cache(2 * Glyph);
    holds(get(glyphs, 10), 10);
    holds(get(glyphs, 10), 10);
    TEST_ASSERT_EQUAL(1, source.reads);
    glyphs.clear();
    TEST_ASSERT_NULL(lookup(glyphs, 10));
    holds(get(glyphs, 10), 10);
    TEST_ASSERT_EQUAL(2, source.reads);
}
void test_the_least_recently_used_glyph_goes() {
    GlyphCache glyphs = cache(2 * Glyph);
    get(glyphs, 10); get(glyphs, 11); get(glyphs, 10); // 10 is the more recent: 11 goes for 12.
    TEST_ASSERT_EQUAL(2, source.reads);
    holds(get(glyphs, 12), 12);
    holds(get(glyphs, 10), 10);
    TEST_ASSERT_EQUAL(3, source.reads);
    holds(get(glyphs, 11), 11); // Now 12 goes.
    holds(get(glyphs, 10), 10);
    TEST_ASSERT_EQUAL(4, source.reads);
    holds(get(glyphs, 12), 12);
    TEST_ASSERT_EQUAL(5, source.reads);
}
void test_room_for_one_still_gives_every_glyph() {
    GlyphCache glyphs = cache(Glyph);
    for (uint32_t key = 1; key < 40; ++key) holds(get(glyphs, key), key);
    TEST_ASSERT_EQUAL(39, source.reads);
}
void test_a_large_glyph_takes_the_room_of_several() {
    GlyphCache glyphs = cache(4 * Glyph);
    for (uint32_t key = 1; key <= 4; ++key) get(glyphs, key);
    const uint32_t large = Glyph + 5; // The room of two: the two oldest go, the others move down.
    TEST_ASSERT_EQUAL(2 * Glyph, GlyphCache::footprint(large));
    holds(get(glyphs, 20, large), 20, large);
    TEST_ASSERT_NULL(lookup(glyphs, 1));
    TEST_ASSERT_NULL(lookup(glyphs, 2));
    holds(lookup(glyphs, 3), 3);
    holds(lookup(glyphs, 4), 4);
    holds(lookup(glyphs, 20, large), 20, large);
    TEST_ASSERT_EQUAL(5, source.reads);
}
void test_a_failed_read_keeps_nothing() {
    GlyphCache glyphs = cache(2 * Glyph);
    holds(get(glyphs, 10), 10);
    source.failing = true;
    TEST_ASSERT_NULL(get(glyphs, 11));
    holds(get(glyphs, 10), 10); // The cached glyph still there, no read.
    TEST_ASSERT_EQUAL(2, source.reads);
    source.failing = false;
    holds(get(glyphs, 11), 11); // Read again when asked again.
    TEST_ASSERT_EQUAL(3, source.reads);
}
void test_a_lookup_never_reads() {
    GlyphCache glyphs = cache(2 * Glyph);
    holds(get(glyphs, 10), 10);
    holds(lookup(glyphs, 10), 10);
    TEST_ASSERT_NULL(lookup(glyphs, 11));
    TEST_ASSERT_EQUAL(1, source.reads);
}
void test_the_memory_bounds_a_glyph() {
    const uint32_t largest = 251, capacity = GlyphCache::footprint(largest);
    GlyphCache glyphs = cache(capacity);
    holds(get(glyphs, 1, largest), 1, largest);
    TEST_ASSERT_NULL(get(glyphs, 2, largest + 1));
    TEST_ASSERT_NULL(get(glyphs, 3, ~0U));
    TEST_ASSERT_EQUAL(1, source.reads);
    holds(lookup(glyphs, 1, largest), 1, largest); // A refused glyph takes nobody's room.
    for (uint32_t i = capacity; i < sizeof memory; ++i) TEST_ASSERT_EQUAL_UINT8(0xee, memory[i]);
    GlyphCache none(nullptr, 0); // A build without a pack.
    TEST_ASSERT_NULL(get(none, 1, 0));
}
// Screens of random glyphs against a plain list in order of use: the same glyphs held after each
// request, with their bytes. A screen whose glyphs fit together reads none when it is drawn again.
void test_any_sizes_as_a_list_in_order_of_use() {
    GlyphCache glyphs = cache(Capacity);
    struct Held { uint32_t key, bytes; };
    std::list<Held> held; // The least recently used first.
    uint32_t used = 0, random = 1;
    const auto next = [&random](uint32_t below) { return (random = random * 1664525 + 1013904223) / 65536 % below; };
    const auto size = [](uint32_t key) { return key % 5 ? 5 + key * 37 % 120 : 130 + key * 37 % 122; };
    for (unsigned screen = 0; screen < 400; ++screen) {
        uint32_t keys[60], together = 0;
        for (uint32_t &key : keys) key = 1 + next(300);
        for (unsigned i = 0; i < 60; ++i) {
            bool first = true;
            for (unsigned k = 0; k < i; ++k) first = first && keys[k] != keys[i];
            if (first) together += GlyphCache::footprint(size(keys[i]));
        }
        for (unsigned pass = 0; pass < 2; ++pass) {
            const unsigned before = source.reads;
            for (const uint32_t key : keys) {
                const unsigned reads = source.reads;
                holds(get(glyphs, key, size(key)), key, size(key));
                auto found = held.begin();
                while (found != held.end() && found->key != key) ++found;
                TEST_ASSERT_EQUAL(found == held.end(), source.reads - reads);
                if (found != held.end()) used -= GlyphCache::footprint(found->bytes), held.erase(found);
                for (used += GlyphCache::footprint(size(key)); used > Capacity; held.pop_front())
                    used -= GlyphCache::footprint(held.front().bytes);
                held.push_back({key, size(key)});
            }
            if (pass && together <= Capacity) TEST_ASSERT_EQUAL(before, source.reads);
        }
        for (const Held &glyph : held) holds(lookup(glyphs, glyph.key, glyph.bytes), glyph.key, glyph.bytes);
    }
    for (uint32_t i = Capacity; i < sizeof memory; ++i) TEST_ASSERT_EQUAL_UINT8(0xee, memory[i]);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_glyph_is_read_once_and_kept);
    RUN_TEST(test_the_least_recently_used_glyph_goes);
    RUN_TEST(test_room_for_one_still_gives_every_glyph);
    RUN_TEST(test_a_large_glyph_takes_the_room_of_several);
    RUN_TEST(test_a_failed_read_keeps_nothing);
    RUN_TEST(test_a_lookup_never_reads);
    RUN_TEST(test_the_memory_bounds_a_glyph);
    RUN_TEST(test_any_sizes_as_a_list_in_order_of_use);
    return UNITY_END();
}
