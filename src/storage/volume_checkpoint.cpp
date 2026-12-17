#include "openosc/storage/volume_guard.hpp"
#include "openosc/platform/watchdog.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>

namespace openosc {
bool VolumeGuard::add(uint32_t sector) {
    auto& m = work_.current;
    if (m.count >= Capacity || sector >= disk_.sectorCount()) return false;
    m.entries[m.count++].sector = sector;
    return true;
}

// Index complete files only. The checked FAT supplies the chain, including fragmentation.
// Settings and calibration take priority over optional external fonts.
bool VolumeGuard::files(uint32_t cluster, bool fonts) {
    const auto& g = checker_.geometry();
    while (g.validCluster(cluster)) {
        if (!read(g.clusterSector(cluster), work_.source)) return false;
        for (unsigned p = 0; p < Block; p += 32) {
            const auto* entry = work_.source + p;
            if (!entry[0]) return true;
            if (entry[0] == 0xe5 || (entry[11] & 0x18)) continue;
            if (std::memcmp(entry + 8, fonts ? "FNT" : "JSO", 3)) continue;
            if (fonts && std::memcmp(entry, "LNG-", 4) && std::memcmp(entry, "CJK-", 4)) continue;
            const uint32_t size = fat::Volume::u32(entry + 28);
            if (!size || size > (Capacity - work_.current.count) * Block) continue;
            uint32_t file = fat::Volume::u16(entry + 26);
            for (unsigned n = 0; n < size; n += Block) {
                if (!g.validCluster(file) || !add(g.clusterSector(file)) || !checker_.next(file, file)) return false;
            }
            if (file < g.eoc()) return false;
        }
        if (!checker_.next(cluster, cluster)) return false;
    }
    return cluster >= g.eoc();
}

bool VolumeGuard::collect() {
    const auto& g = checker_.geometry();
    if (g.start || g.bits != 12 || g.clusterSectors != 1 || g.rootSectors != 4
        || g.sectorBytes != Block || g.rootSector * Block != journal_.volume_.root) return false;
    auto& m = work_.current;
    m = {};
    m.magic = Magic;
    m.volume = journal_.volume_.fingerprint;
    m.sequence = journal_.record_.sequence;
    m.rootSequence = journal_.rootSequence_;
    m.fingerprint = checker_.report().fingerprint;
    uint32_t root = 0;
    bool end = false;
    for (unsigned i = 0; i < g.rootSectors; ++i) {
        const auto sector = g.rootSector + i;
        if (!add(sector) || !read(sector, work_.source)) return false;
        for (unsigned p = 0; p < Block && !end; p += 32) {
            const auto* entry = work_.source + p;
            if (!entry[0]) end = true;
            if (std::memcmp(entry, "OPENOSC    ", 11)) continue;
            if (root || (entry[11] & 0x18) != 0x10) return false;
            root = fat::Volume::u16(entry + 26);
        }
    }
    if (root) {
        if (!g.validCluster(root) || !read(g.clusterSector(root), work_.source)) return false;
        // The dot entries include the directory creation time, its own cluster and its parent.
        m.identity = Crc32::compute(work_.source, 64);
    }
    uint32_t dirs[4]{};
    end = false;
    while (!end && g.validCluster(root)) {
        if (!read(g.clusterSector(root), work_.source)) return false;
        for (unsigned p = 0; p < Block; p += 32) {
            const auto* entry = work_.source + p;
            if (!entry[0]) { end = true; break; }
            if ((entry[11] & 0x18) != 0x10) continue;
            const auto cluster = fat::Volume::u16(entry + 26);
            if (!std::memcmp(entry, "SETTINGS   ", 11)) dirs[0] = cluster;
            if (!std::memcmp(entry, "SETCOPY    ", 11)) dirs[1] = cluster;
            if (!std::memcmp(entry, "CALIBR~", 7)) dirs[2] = cluster;
            if (!std::memcmp(entry, "FONTS      ", 11)) dirs[3] = cluster;
        }
        if (!checker_.next(root, root)) return false;
    }
    for (unsigned i = 0; i < 3; ++i) if (dirs[i] && !files(dirs[i], false)) return false;
    m.fonts = m.count;
    if (dirs[3] && !files(dirs[3], true)) return false;
    for (unsigned i = 0; i < m.count; ++i) {
        auto& e = m.entries[i];
        if (!read(e.sector, work_.source)) return false;
        e.crc = Crc32::compute(work_.source, Block);
        Watchdog::progress();
    }
    indexed_ = true;
    return true;
}

bool VolumeGuard::save(unsigned bank) {
    const auto base = BlockJournal::bank(bank);
    auto& nor = disk_.nor_;
    auto& m = work_.current;
    m.generation = bank_ < 0 ? 1 : work_.saved.generation + 1;
    m.crc = Crc32::compute(&m, offsetof(Manifest, crc));
    // Keep the previous bank intact. Invalidate the target first, then publish the
    // checksummed index only after every payload block has been read back.
    if (!journal_.clearMetadata(base)) return false;
    for (unsigned i = 0; i < m.count; ++i) {
        const auto& e = m.entries[i];
        if (!read(e.sector, work_.source) || Crc32::compute(work_.source, Block) != e.crc
            || !nor.writeSector(base + m.offset(i), work_.source)) return false;
        Watchdog::progress();
    }
    const auto* bytes = reinterpret_cast<const uint8_t*>(&m);
    for (unsigned p = 256; p < sizeof m; p += 256)
        if (!nor.programPage(base + p, bytes + p, std::min<unsigned>(256, sizeof m - p))) return false;
    // The first page, containing the magic and generation, is the commit marker.
    return nor.programPage(base, bytes, 256);
}

bool VolumeGuard::checkpoint() {
    auto& m = work_.current;
    if ((!indexed_ || m.sequence != journal_.record_.sequence || m.fingerprint != checker_.report().fingerprint)
        && !collect()) return false;
    const auto& old = work_.saved;
    if (bank_ >= 0 && old.rootSequence == m.rootSequence && old.sequence == m.sequence
        && old.fingerprint == m.fingerprint && old.fonts == m.fonts && old.count == m.count
        && !std::memcmp(m.entries, old.entries, m.count * sizeof(Entry))) return true;
    if (!sealed_) {
        for (unsigned i = 0; i < 2; ++i) {
            const auto address = BlockJournal::bank(i);
            uint32_t magic;
            if (!disk_.nor_.read(address, &magic, sizeof magic)) return false;
            if (magic != 0xffffffffU && !journal_.clearMetadata(address)) return false;
        }
        if (!disk_.nor_.programPage(SealAddress, reinterpret_cast<const uint8_t*>(&Seal), sizeof Seal)) return false;
    }
    return save(bank_ == 0 ? 1 : 0);
}
} // namespace openosc
