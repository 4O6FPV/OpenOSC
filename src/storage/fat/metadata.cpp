#include "openosc/storage/fat/checker.hpp"
#include <algorithm>
#include <cstring>

namespace openosc::fat {
bool Checker::erasedTail(const uint8_t* target, const uint8_t* source, uint32_t bytes) {
    constexpr uint32_t NorPageBytes = 256;
    // NOR programs pages in ascending order. Accept an identical prefix followed only by erased pages.
    for (uint32_t offset = 0; offset < bytes; offset += NorPageBytes) {
        if (std::memcmp(target + offset, source + offset, NorPageBytes))
            return std::all_of(target + offset, target + bytes, [](uint8_t byte) { return byte == 0xff; });
    }
    return false;
}
bool Checker::metadata() {
    const auto& g = volume_.geometry();
    if (!volume_.read(g.start, buffer_)) return false;
    fingerprint_.update(buffer_, g.sectorBytes);
    report_.dirty = buffer_[g.bits == 32 ? 65 : 37] & 1;
    std::memset(mismatch_, 0, sizeof mismatch_);
    std::memset(erasedActive_, 0, sizeof erasedActive_);
    // traverse() initializes this bitmap only after the raw copy comparison.
    static_assert(sizeof bitmap_ >= sizeof buffer_);
    auto* other = bitmap_;
    for (uint32_t sector = 0; sector < g.fatSectors; ++sector) {
        if (!volume_.read(g.fatStart(g.activeFat) + sector, buffer_)) return false;
        fingerprint_.update(buffer_, g.sectorBytes);
        if (g.mirrored) for (unsigned copy = 1; copy < g.copies; ++copy) {
            if (!volume_.read(g.fatStart(copy) + sector, other)) return false;
            fingerprint_.update(other, g.sectorBytes);
            if (!std::memcmp(buffer_, other, g.sectorBytes)) continue;
            ++report_.mirrorErrors;
            const bool active = erasedTail(buffer_, other, g.sectorBytes);
            if (!active && !erasedTail(other, buffer_, g.sectorBytes)) continue;
            ++report_.erasedFatSectors;
            if (sector >= MaxFatSectors) continue;  // Beyond the maps: never restorable (mirrorCandidate).
            mismatch_[sector / 8] |= 1U << (sector & 7);
            if (active) erasedActive_[sector / 8] |= 1U << (sector & 7);
        }
        observer_.progress("COMPARING FAT COPIES", sector + 1, g.fatSectors);
    }
    if (g.bits == 32 && g.backupSector && g.backupSector != 0xffff) {
        if (!volume_.read(g.start, buffer_) || !volume_.read(g.start + g.backupSector, other)) return false;
        fingerprint_.update(other, g.sectorBytes);
        if (other[510] != 0x55 || other[511] != 0xaa) ++report_.invalidEntries;
        for (unsigned i = 11; i < 90; ++i) {
            if (i == 65 || (i >= 71 && i < 82)) continue;
            if (buffer_[i] != other[i]) { ++report_.invalidEntries; break; }
        }
        if ((other[65] & 1) || std::memcmp(buffer_ + 71, other + 71, 11)) report_.dirty = true;
    }
    return true;
}
// FAT[0] (media) and FAT[1] (end of chain, clean and error bits) as entry() reads them (Volume::source).
bool Checker::reserved() {
    const auto& g = volume_.geometry();
    uint32_t first, second;
    if (!volume_.entry(0, first) || !volume_.entry(1, second)) return false;
    const uint32_t flags = g.bits == 16 ? 0xc000 : g.bits == 32 ? 0x0c000000 : 0;
    if ((first & 255) != g.media || (first | 7U) < g.eoc() || (second | flags) < g.eoc())
        ++report_.invalidEntries;
    if (flags) {
        if (!(second & (flags & (flags << 1)))) report_.dirty = true;
        if (!(second & (flags & (flags >> 1)))) ++report_.invalidEntries;
    }
    return true;
}
}
