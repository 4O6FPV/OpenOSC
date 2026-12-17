#include "openosc/storage/volume_guard.hpp"
#include "openosc/platform/board.hpp"
#include <cstddef>
#include <cstring>

namespace openosc {
namespace {
constexpr unsigned RootBlocks = 4;
bool newStockLabel(const uint8_t* live, const uint8_t* saved, unsigned size) {
    // A previously deleted slot can receive the label again when the label block was erased.
    unsigned added = 0;
    for (unsigned p = 0; p < size; p += 32) {
        if (!std::memcmp(live + p, saved + p, 32)) continue;
        if (saved[p] != 0xe5 || std::memcmp(live + p, "FLASH      ", 11) || live[p + 11] != 8
            || fat::Volume::u16(live + p + 26) || fat::Volume::u32(live + p + 28)) return false;
        ++added;
    }
    return added == 1;
}
bool directory(const uint8_t* entry) {
    return entry[0] != 0xe5 && (entry[11] & 0x18) == 0x10;
}
bool openoscDirectory(const uint8_t* entry) {
    return directory(entry) && !std::memcmp(entry, "OPENOSC    ", 11);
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

bool VolumeGuard::apply(uint32_t sector) {
    overlay_ = sector;
    const auto lost = checker_.report().lostClusters;
    const bool clean = check();
    overlay_ = 0;
    const auto& trial = checker_.report();
    // An unrelated orphan must not prevent reattaching a valid tree. Never free it
    // here. The final check keeps the disk protected until the user confirms repair.
    if (!clean && (checker_.error() || trial.blocked() || trial.erasedEntries
        || trial.directorySizes || trial.info || trial.lostClusters > lost)) return false;
    readable_ = false;
    // A committed journal record survives a second interruption during recovery.
    return journal_.write(sector * Block, work_.candidate) && check();
}

bool VolumeGuard::prepareRoot() {
    const auto& saved = work_.saved;
    if (bank_ < 0 || saved.rootSequence != journal_.rootSequence_) return false;
    // Exactly one torn root block. A stock restart may have appended a label and
    // directories in the next block. Never overwrite that block or free its clusters.
    int torn = -1;
    bool appended = false;
    unsigned roots = 0;
    uint32_t cluster = 0;
    for (unsigned i = 0; i < RootBlocks; ++i) {
        const auto& e = saved.entries[i];
        if (!read(e.sector, work_.source) || !load(i)) return false;
        const auto* bytes = work_.source;
        if (fat::Checker::erasedTail(bytes, work_.candidate, Block)) {
            if (torn >= 0) return false;
            torn = int(i);
            bytes = work_.candidate;
        } else if (std::memcmp(bytes, work_.candidate, Block) && !newStockLabel(bytes, work_.candidate, Block)) {
            if (torn < 0 || i != unsigned(torn + 1) || !BlockJournal::stockAppend(bytes, work_.candidate)) return false;
            appended = true;
        }
        for (unsigned p = 0; p < Block && bytes[p]; p += 32) {
            if (!openoscDirectory(bytes + p)) continue;
            ++roots;
            cluster = fat::Volume::u16(bytes + p + 26);
        }
    }
    if (torn < 0 || roots != 1 || !load(torn)) return false;
    const auto& g = checker_.geometry();
    if (!g.validCluster(cluster) || !read(g.clusterSector(cluster), work_.source)) return false;
    const auto* dir = work_.source;
    if (Crc32::compute(dir, 64) != saved.identity || !directory(dir) || std::memcmp(dir, ".          ", 11) || fat::Volume::u16(dir + 26) != cluster
        || !directory(dir + 32) || std::memcmp(dir + 32, "..         ", 11) || fat::Volume::u16(dir + 58)) return false;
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
    if (!disk_.readOnly() || !journal_.active() || !checker_.report().erasedRoot) return true;
    if (!select()) return false;
    if (bank_ < 0 || work_.saved.rootSequence != journal_.rootSequence_) return true;
    if (!checker_.check() || checker_.report().fingerprint != fingerprint) return false;
    retry = true;
    return verify(true, false) || (readable_ && !checker_.report().erasedEntries && !checker_.error()
        && checker_.report().needsExplicitRepair());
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
        if (!recover || !journal_.active() || !checker_.report().erasedRoot || !prepareRoot()) return false;
    }
    if (journal_.active()) {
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
