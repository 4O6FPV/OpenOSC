#include "openosc/recovery/fat_check.hpp"
#include <algorithm>
#include <cstring>

namespace openosc {
namespace {
// #298: the factory formatter submitted pairs of 4 KiB sectors, but only
// the first sector of each pair reached the NOR. These are absolute LBAs.
constexpr unsigned Bytes = BlockJournal::BlockBytes, Page = 256;
constexpr unsigned Start = 63, Sectors = BlockJournal::StockDiskBytes / Bytes - Start;
constexpr unsigned Fat = Start + 1, Root = Fat + 2;
constexpr unsigned Missing[] = {Root + 1, Root + 3, Fat + 1};
// FAT12 entry 2730 straddles the two sectors. Its low byte must already be zero.
constexpr unsigned First = Bytes * 2 / 3;

bool filled(const uint8_t* data, uint8_t value) {
    return std::all_of(data, data + Bytes, [value](uint8_t b) { return b == value; });
}

bool factoryRoot(const uint8_t* data) {
    // The factory creates five directories and the FLASH label. Application
    // also has a long-name slot. Allow user files after the factory entries.
    const auto* end = data + Bytes;
    unsigned cluster = 2;
    for (const auto* name : BlockJournal::StockDirectories) {
        if (cluster == 3) {
            // One long name with the checksum of APPLIC~1.
            if (data[0] != 0x41 || data[11] != 0x0f || data[13] != 0xce) return false;
            data += 32;
        }
        if (std::memcmp(data, name, 11) || data[11] != 0x10 || fat::Volume::u16(data + 26) != cluster) return false;
        data += 32;
        ++cluster;
    }
    if (data[11] != 8 || std::memcmp(data, "FLASH      ", 11)) return false;
    for (data += 32; data < end; data += 32) {
        if (!data[0]) return std::all_of(data, end, [](uint8_t b) { return !b; });
        if (!std::memcmp(data, "OPENOSC    ", 11)) return false;
    }
    return false;
}
} // namespace

bool FatCheckOperation::StartupGuard::read(uint32_t sector, uint8_t* data) {
    if (!VolumeGuard::read(sector, data)) return false;
    if (trial_) {
        for (auto missing : Missing) {
            if (sector != missing) continue;
            if (!filled(data, 0xff)) return false;
            std::memset(data, 0, Bytes);
            break;
        }
    }
    return true;
}

bool FatCheckOperation::StartupGuard::testStockFormat() {
    // Check the prospective tree without touching flash. Restore the original
    // report and require the same readable, damaged tree before programming.
    const auto fingerprint = checker().report().fingerprint;
    trial_ = true;
    const bool clean = check();
    trial_ = false;
    const bool stillDamaged = !check() && readable();
    return clean && stillDamaged && checker().report().fingerprint == fingerprint;
}

bool FatCheckOperation::completeStockFormat(uint8_t* buffer) {
    auto& nor = disk_.nor_;
    const auto& g = checker_.geometry();
    const auto& r = checker_.report();
    const auto end = g.clusters + 2;
    if (g.bits != 12 || g.sectorBytes != Bytes || g.clusterSectors != 1 || g.start != Start ||
        g.sectors != Sectors || g.reserved != 1 || g.copies != 1 || g.fatSectors != 2 ||
        g.rootEntries != 512 || g.media != 0xf8 || nor.geometry().eraseSize != Bytes ||
        nor.geometry().pageSize != Page || r.blocked() || r.longChains || r.directorySizes ||
        r.badClusters || r.erasedEntries != 2 * Bytes / 32 || r.lostClusters != end - First) return false;

    // Require the original single MBR partition, boot record and untouched
    // middle root sector. A matching count of lost clusters alone is unsafe.
    if (!guard_.read(0, buffer) || buffer[450] != 1 || fat::Volume::u32(buffer + 454) != Start ||
        fat::Volume::u32(buffer + 458) != Sectors) return false;
    for (unsigned i = 462; i < 510; ++i) if (buffer[i]) return false;
    if (!guard_.read(Start, buffer) || std::memcmp(buffer + 3, "MSDOS5.0", 8) ||
        fat::Volume::u32(buffer + 28) != Start) return false;
    if (!guard_.read(Root, buffer) || !factoryRoot(buffer)) return false;
    if (!guard_.read(Root + 2, buffer) || !filled(buffer, 0)) return false;
    if (!guard_.read(Fat, buffer) || std::memcmp(buffer, "\xf8\xff\xff", 3) || buffer[Bytes - 1]) return false;
    for (auto sector : Missing)
        if (!guard_.read(sector, buffer) || !filled(buffer, 0xff)) return false;

    // Even an unlinked cluster may contain recoverable data. Require the
    // entire affected range to be physically erased and unreferenced.
    for (unsigned c = First; c < end; ++c) {
        if ((c - First) % 32 == 0) screen_.progress("CHECKING FACTORY DISK", c - First, end - First);
        if (!checker_.orphaned(c) || !guard_.read(g.clusterSector(c), buffer) || !filled(buffer, 0xff)) return false;
        checkpoint();
    }

    if (!guard_.testStockFormat()) return false;

    // Program erased pages directly with normal disk writes still locked.
    // Work backwards so that FAT padding is done before the live FAT bytes.
    // A cut between any two pages still leaves a detectable allocation error.
    for (auto sector : Missing) {
        if (!guard_.read(sector, buffer) || !filled(buffer, 0xff)) return false;
        std::memset(buffer, 0, Page);
        for (unsigned offset = Bytes; offset; offset -= Page) {
            if (!nor.programPage(sector * Bytes + offset - Page, buffer, Page)) return false;
            checkpoint();
        }
    }
    screen_.progress("CHECKING FACTORY DISK", end - First, end - First);
    return true;
}
} // namespace openosc
