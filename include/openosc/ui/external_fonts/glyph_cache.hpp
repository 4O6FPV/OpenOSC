#pragma once
#include <cstddef>
#include <cstdint>

namespace openosc::fonts {
// Raw glyph bitmaps of external faces in one memory block, each in the bytes it needs. The bitmaps lie
// end to end from the block's start and their entries from its end; the least recently used glyphs go
// when a new one needs room, and the bitmaps after a gap move down to close it. Glyphs that fit the
// block together are therefore read once, whatever their sizes and the glyphs held before. A glyph's
// bytes stay valid until the next one is asked for (LVGL's loader contract).
class GlyphCache {
public:
    // Reads `bytes` of the glyph `key` names into `data`. False: not read (nothing is kept).
    using Load = bool (*)(void *context, uint32_t key, uint8_t *data, uint32_t bytes);
    // `memory`: 4-byte aligned, with any content, `capacity` bytes of it (a multiple of 4, up to 64 KiB).
    constexpr GlyphCache(uint8_t *memory, uint32_t capacity) : memory_(memory), capacity_(capacity) {}
    // What a glyph of `bytes` takes of the memory.
    static constexpr uint32_t footprint(uint32_t bytes) { return room(bytes) + sizeof(Entry); }
    void clear() { count_ = used_ = 0; }
    // The glyph's bytes and at least one zero byte after them (LVGL's RLE reader looks one ahead), read
    // through `load` when not held; without `load` only a lookup.
    const uint8_t *get(uint32_t key, uint32_t bytes, Load load, void *context);
private:
    struct Entry { uint32_t key, used; uint16_t offset, room; };
    static constexpr uint32_t room(uint32_t bytes) { return (bytes + sizeof(uint32_t)) & ~uint32_t(sizeof(uint32_t) - 1); }
    Entry &entry(unsigned index) { return reinterpret_cast<Entry *>(memory_ + capacity_)[-1 - int(index)]; }
    void evict();
    uint8_t *memory_;
    uint32_t capacity_;
    uint32_t used_ = 0;  // Bytes of bitmaps.
    uint32_t clock_ = 0; // Requests so far: an entry's age is its distance from this.
    unsigned count_ = 0;
};
} // namespace openosc::fonts
