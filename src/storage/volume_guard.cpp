#include "openosc/storage/volume_guard.hpp"
#include "openosc/platform/board.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>

namespace openosc {
namespace {
constexpr unsigned RootBlocks = 4;
bool directory(const uint8_t* entry) {
    return entry[0] != 0xe5 && (entry[11] & 0x18) == 0x10;
}
bool openoscDirectory(const uint8_t* entry) {
    return directory(entry) && !std::memcmp(entry, "OPENOSC    ", 11);
}

// A partially erased FAT12 slot must be impossible as a normal edit. In particular, a
// plausible rename, timestamp change or deletion in the same block vetoes the restore.
bool brokenSlot(const uint8_t* entry, const fat::Geometry& g) {
    if (!entry[0] || entry[0] == 0xe5) return false;
    const unsigned attr = entry[11];
    const auto cluster = fat::Volume::u16(entry + 26);
    const auto size = fat::Volume::u32(entry + 28);
    if (attr == 0x0f) return entry[12] || cluster;
    if ((attr & 0xc0) || (attr & 0x18) == 0x18) return true;
    if (attr & 8) return cluster || size;
    if (attr & 16) return !g.validCluster(cluster) || size;
    return size > g.clusters * g.clusterBytes() || (cluster ? !g.validCluster(cluster) : size != 0);
}

bool tornRoot(const uint8_t* live, const uint8_t* saved, const fat::Geometry& g) {
    const auto* end = live + BlockJournal::BlockBytes;
    const auto* first = std::mismatch(live, end, saved).first;
    if (first == end) return false;
    // The last page programmed by the stock loader can stop at any byte. This rule is
    // specific to the versioned root. FAT mirrors and file data keep their page guard.
    if (std::all_of(first, end, [](uint8_t b) { return b == 0xff; })) return true;
    // An interrupted erase can leave scattered zero-to-one transitions. Require both
    // the NOR bit direction and independent structural evidence in every changed slot.
    for (unsigned offset = 0; offset < BlockJournal::BlockBytes; offset += 32) {
        const auto* entry = live + offset;
        const auto* original = saved + offset;
        if (!std::memcmp(entry, original, 32)) continue;
        if (!brokenSlot(entry, g)) return false;
        for (unsigned i = 0; i < 32; ++i)
            if ((entry[i] & original[i]) != original[i]) return false;
    }
    return true;
}
} // namespace

bool VolumeGuard::read(uint32_t sector, uint8_t* data) {
    if (bounded_ && Board::milliseconds() - started_ >= 2500) return false;
    if (!overlay_ || sector != overlay_) return LocalSectors::read(sector, data);
    std::memcpy(data, work_.candidate, Block);
    return true;
}

bool VolumeGuard::valid(const Manifest& m) const {
    if (m.magic != Magic || m.volume != journal_.volume_.fingerprint || m.count < RootBlocks
        || m.fonts < RootBlocks || m.fonts > m.count || m.count > Capacity
        || Crc32::compute(&m, offsetof(Manifest, crc)) != m.crc) return false;
    const auto root = journal_.volume_.root / Block;
    for (unsigned i = 0; i < m.count; ++i) {
        const auto sector = m.entries[i].sector;
        if (i < RootBlocks ? sector != root + i : sector < root + RootBlocks || sector >= disk_.sectorCount()) return false;
    }
    return true;
}

bool VolumeGuard::select() {
    bank_ = -1;
    // An older Recovery clears the format marker, but knows nothing about these banks.
    // Even a byte-for-byte identical BPB after that format must not revive an old bank.
    uint32_t seal;
    if (!disk_.nor_.read(SealAddress, &seal, sizeof seal)) return false;
    sealed_ = seal == Seal;
    if (!sealed_) return true;
    for (unsigned i = 0; i < 2; ++i) {
        auto& m = work_.current;
        if (!disk_.nor_.read(BlockJournal::bank(i), &m, sizeof m)) return false;
        if (!valid(m) || (bank_ >= 0 && int32_t(m.generation - work_.saved.generation) <= 0)) continue;
        bank_ = int(i);
        work_.saved = m;
    }
    return true;
}

bool VolumeGuard::load(unsigned index) {
    const auto address = BlockJournal::bank(bank_) + work_.saved.offset(index);
    return disk_.nor_.read(address, work_.candidate, Block)
        && Crc32::compute(work_.candidate, Block) == work_.saved.entries[index].crc;
}

bool VolumeGuard::check() {
    started_ = Board::milliseconds();
    bounded_ = limit_;
    const bool ok = checker_.check();
    bounded_ = false;
    if (!overlay_) readable_ = ok && !checker_.report().blocked();
    return ok && !checker_.report().needsExplicitRepair();
}

bool VolumeGuard::stockGeometry() const {
    const auto& g = checker_.geometry();
    return !g.start && g.bits == 12 && g.sectorBytes == Block && g.clusterSectors == 1
        && g.rootSectors == RootBlocks && g.rootSector * Block == journal_.volume_.root;
}

bool VolumeGuard::rootDirectory(const uint8_t* dir, uint32_t cluster) {
    return directory(dir) && !std::memcmp(dir, ".          ", 11) && fat::Volume::u16(dir + 26) == cluster
        && directory(dir + 32) && !std::memcmp(dir + 32, "..         ", 11) && !fat::Volume::u16(dir + 58);
}

bool VolumeGuard::apply(uint32_t sector) {
    const auto lost = checker_.report().lostClusters;
    // A smaller orphan count alone could hide a newly orphaned file. The raw sector
    // buffer is free during the trial and holds one byte per cluster on this volume.
    const auto limit = checker_.geometry().clusters + 2;
    if (limit > sizeof work_.source) return false;
    if (lost) {
        for (uint32_t c = 2; c < limit; ++c) work_.source[c] = checker_.orphaned(c);
    }
    overlay_ = sector;
    const bool clean = check();
    overlay_ = 0;
    const auto& trial = checker_.report();
    // An unrelated orphan must not prevent reattaching a valid tree. Never free it
    // here. The final check keeps the disk protected until the user confirms repair.
    if (!clean && (checker_.error() || trial.blocked() || trial.erasedEntries
        || trial.directorySizes || trial.longChains || trial.info || trial.lostClusters > lost)) return false;
    if (trial.lostClusters) {
        for (uint32_t c = 2; c < limit; ++c)
            if (checker_.orphaned(c) && !work_.source[c]) return false;
    }
    readable_ = false;
    // A committed journal record survives a second interruption during recovery.
    return journal_.write(sector * Block, work_.candidate) && check();
}

// A cut erase can leave zeros with a few stray bits. On the next boot the factory
// loader may have started a fresh directory at offset zero. Require the saved
// OPENOSC cluster to be allocated but unreachable, even if the loader took its slot.
bool VolumeGuard::zeroedRoot(unsigned& prefix) const {
    if (!checker_.report().lostClusters) return false;
    const auto* live = work_.source;
    const auto* saved = work_.candidate;
    bool missing = false;
    for (unsigned p = 0; p < Block && saved[p]; p += 32) {
        if (openoscDirectory(saved + p) && checker_.orphaned(fat::Volume::u16(saved + p + 26))) missing = true;
    }
    if (!missing) return false;

    prefix = 0;
    while (prefix < Block) {
        const unsigned size = BlockJournal::stockItem(live + prefix, Block - prefix);
        if (!size) break;
        prefix += size;
    }
    // A legal short name has no NUL bytes. Never replace a plausible host entry,
    // deletion or long name, even behind an early directory terminator.
    bool blank = false;
    for (unsigned p = prefix; p < Block; p += 32) {
        const auto* e = live + p;
        if (e[0] == 0xe5 || e[11] == 0x0f || !std::memchr(e, 0, 11)) return false;
        if (std::all_of(e, e + 32, [](uint8_t b) { return !b; })) blank = true;
    }
    return blank;
}

// Preserve the newly allocated factory directories together with their long names.
// Only use a run of deleted entries or the unused tail of the checkpoint.
bool VolumeGuard::mergeRoot(unsigned prefix) {
    const auto& g = checker_.geometry();
    for (unsigned p = 0; p < prefix; p += 32) {
        const auto* e = work_.source + p;
        if (e[11] != 0x10) continue;
        const auto cluster = fat::Volume::u16(e + 26);
        uint8_t dots[64];
        if (!g.validCluster(cluster) || !disk_.nor_.read(g.clusterSector(cluster) * Block, dots, sizeof dots)
            || !rootDirectory(dots, cluster)) return false;
    }
    unsigned run = 0;
    bool end = false;
    for (unsigned p = 0; p < Block; p += 32) {
        const auto first = work_.candidate[p];
        if (!first) end = true;
        // Never expose stale records behind the old end marker.
        if (end && first && first != 0xe5) return false;
        run = !first || first == 0xe5 ? run + 32 : 0;
        if (run == prefix) {
            if (end && p + 32 < Block && work_.candidate[p + 32]) return false;
            std::memcpy(work_.candidate + p + 32 - prefix, work_.source, prefix);
            return true;
        }
    }
    return false;
}

bool VolumeGuard::prepareRoot() {
    const auto& saved = work_.saved;
    if (bank_ < 0 || saved.rootSequence != journal_.rootSequence_) return false;
    const auto& g = checker_.geometry();
    if (!stockGeometry()) return false;
    // All changes outside the one damaged block must be factory additions in free slots.
    int torn = -1;
    bool appended = false, ended = false, zeroed = false;
    unsigned roots = 0;
    uint32_t cluster = 0;
    for (unsigned i = 0; i < RootBlocks; ++i) {
        const auto& e = saved.entries[i];
        if (!read(e.sector, work_.source) || !load(i)) return false;
        const auto* bytes = work_.source;
        if (std::memcmp(bytes, work_.candidate, Block)) {
            unsigned prefix;
            if (BlockJournal::stockAdditions(bytes, work_.candidate)) {
                if (torn >= 0 && i == unsigned(torn + 1) && !work_.candidate[0]) appended = true;
            } else {
                if (torn >= 0 || ended) return false;
                zeroed = zeroedRoot(prefix);
                if (!zeroed && !tornRoot(bytes, work_.candidate, g)) return false;
                torn = int(i);
                bytes = work_.candidate;
            }
        }
        for (unsigned p = 0; p < Block && !ended; p += 32) {
            if (!bytes[p]) { ended = true; break; }
            if (!openoscDirectory(bytes + p)) continue;
            ++roots;
            cluster = fat::Volume::u16(bytes + p + 26);
        }
    }
    if (torn < 0 || roots != 1 || !load(torn)) return false;
    if (!g.validCluster(cluster) || !read(g.clusterSector(cluster), work_.source)) return false;
    const auto* dir = work_.source;
    if (Crc32::compute(dir, 64) != saved.identity || !rootDirectory(dir, cluster)) return false;
    if (zeroed) {
        unsigned prefix;
        if (!read(saved.entries[torn].sector, work_.source) || !zeroedRoot(prefix)
            || (prefix && !mergeRoot(prefix))) return false;
    }
    // The old end marker must not hide the newly allocated stock directories.
    if (appended) {
        bool end = false;
        for (unsigned p = 0; p < Block; p += 32) {
            auto* entry = work_.candidate + p;
            if (!entry[0]) end = true;
            if (end) {
                if (entry[0] && entry[0] != 0xe5) return false;
                entry[0] = 0xe5;
            }
        }
    }
    return apply(saved.entries[torn].sector);
}

// Before an explicit repair can reclaim unreachable clusters, retry a compatible
// checkpoint without the startup deadline. Reconfirm any remaining repairs separately.
bool VolumeGuard::retryRoot(uint32_t fingerprint, bool& retry) {
    retry = false;
    if (!disk_.readOnly() || !journal_.active()) return true;
    if (!select()) return false;
    const auto sequence = journal_.rootSequence_;
    if (bank_ < 0 || work_.saved.rootSequence != sequence) return true;
    if (!checker_.check() || checker_.report().fingerprint != fingerprint) return false;
    if (!stockGeometry()) return true;
    // A partial erase need not leave a single fully erased slot. Only intercept an
    // unrelated explicit repair if the root itself shows evidence of an interrupted write.
    retry = checker_.report().erasedRoot;
    bool ended = false;
    for (unsigned i = 0; i < RootBlocks && !retry && !ended; ++i) {
        const auto& entry = work_.saved.entries[i];
        if (!read(entry.sector, work_.source)) return false;
        // Differences entirely beyond the end of the directory cannot hide a file.
        // They must not block an explicit repair of an unrelated allocation problem.
        unsigned used = 0;
        while (used < Block && work_.source[used]) used += 32;
        ended = used < Block;
        if (Crc32::compute(work_.source, Block) == entry.crc) continue;
        if (!load(i)) return false;
        // An empty first slot can itself be the damage hiding the entire tree.
        unsigned prefix;
        retry = zeroedRoot(prefix) || (std::memcmp(work_.source, work_.candidate, used)
            && tornRoot(work_.source, work_.candidate, checker_.geometry()));
    }
    if (!retry) return true;
    return verify(true, false) || (journal_.rootSequence_ != sequence && readable_ && !checker_.error()
        && !checker_.report().erasedEntries && checker_.report().needsExplicitRepair());
}

bool VolumeGuard::verify(bool recover, bool bounded) {
    limit_ = bounded;
    readable_ = false;
    if (disk_.owner() != MediaOwner::Local) return false;
    if (!disk_.sync()) { disk_.protect(); return false; }
    disk_.protect();
    disk_.cacheValid_ = false;
    indexed_ = false;
    const bool clean = check();
    if (!clean && checker_.error()) return false;
    if (journal_.active() && !select()) return false;
    if (!clean) {
        if (!recover || !journal_.active() || !prepareRoot()) return false;
    }
    if (journal_.active()) {
        if (recover && !repairName()) return false;
        if (recover && !restoreFile()) return false;
        // No automatic label or directory cleanup before a successful allocation check.
        const auto sequence = journal_.record_.sequence;
        if (!journal_.housekeeping(work_.source) || (sequence != journal_.record_.sequence && !check())) return false;
        if (!checkpoint()) return false;
    }
    disk_.changed_ = false;
    disk_.readOnly_ = false;
    return true;
}

// A visible file can only be restored in place. A rename, deletion, cluster reuse,
// intervening journal write or changed directory disqualifies the whole generation.
bool VolumeGuard::restoreFile() {
    const auto& saved = work_.saved;
    if (bank_ < 0 || saved.sequence != journal_.record_.sequence
        || saved.fingerprint != checker_.report().fingerprint) return true;
    if (!collect()) return false;
    const auto& live = work_.current;
    if (live.count != saved.count || live.identity != saved.identity) return false;
    int torn = -1;
    bool changed = false;
    for (unsigned i = 0; i < saved.count; ++i) {
        const auto& e = live.entries[i];
        if (e.sector != saved.entries[i].sector) return false;
        if (e.crc == saved.entries[i].crc) continue;
        if (i < RootBlocks || !read(e.sector, work_.source) || !load(i)) return false;
        if (!fat::Checker::erasedTail(work_.source, work_.candidate, Block)) {
            // An unjournaled edit alongside a torn file makes the generation ambiguous.
            changed = true;
            continue;
        }
        if (torn >= 0) return false;
        torn = int(i);
    }
    return torn < 0 || (!changed && apply(saved.entries[torn].sector));
}
} // namespace openosc
