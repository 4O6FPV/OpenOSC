#include "openosc/ui/external_fonts/glyph_cache.hpp"
#include <cstring>

namespace openosc::fonts {
const uint8_t *GlyphCache::get(uint32_t key, uint32_t bytes, Load load, void *context) {
    ++clock_;
    for (unsigned i = 0; i < count_; ++i) {
        Entry &held = entry(i);
        if (held.key != key) continue;
        held.used = clock_;
        return memory_ + held.offset;
    }
    if (!load || bytes >= capacity_ || footprint(bytes) > capacity_) return nullptr;
    while (used_ + count_ * sizeof(Entry) + footprint(bytes) > capacity_) evict();
    uint8_t *data = memory_ + used_;
    if (!load(context, key, data, bytes)) return nullptr;
    std::memset(data + bytes, 0, room(bytes) - bytes);
    entry(count_++) = {key, clock_, uint16_t(used_), uint16_t(room(bytes))};
    used_ += room(bytes);
    return data;
}
void GlyphCache::evict() {
    unsigned oldest = 0;
    for (unsigned i = 1; i < count_; ++i)
        if (clock_ - entry(i).used > clock_ - entry(oldest).used) oldest = i;
    const Entry gone = entry(oldest);
    entry(oldest) = entry(--count_);
    used_ -= gone.room;
    std::memmove(memory_ + gone.offset, memory_ + gone.offset + gone.room, used_ - gone.offset);
    for (unsigned i = 0; i < count_; ++i)
        if (entry(i).offset > gone.offset) entry(i).offset = uint16_t(entry(i).offset - gone.room);
}
} // namespace openosc::fonts
