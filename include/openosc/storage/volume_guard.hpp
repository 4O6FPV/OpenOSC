#pragma once
#include "openosc/storage/fat/checker.hpp"
#include "openosc/storage/local_sectors.hpp"

namespace openosc {
// Foreground only, with FatFs unmounted and MSC stopped. A proposed sector is visible only
// to the checker until the complete tree (including all allocation chains) has passed.
class VolumeGuard : public LocalSectors {
    static constexpr unsigned Block = BlockJournal::BlockBytes;
    static constexpr unsigned Capacity = BlockJournal::BankBytes / Block - 1;
    // The original v1 journal occupies only pages zero and one of the format marker.
    static constexpr uint32_t SealAddress = BlockJournal::MarkerAddress + 512;
    static constexpr uint32_t Seal = 0x3142434f; // OCB1
    static constexpr uint32_t Magic = 0x3147534f; // OSG1
    // Filling one bank takes up to 15 s (222 blocks), more than half of an ordinary pass (WatchdogPolicy).
    static constexpr uint32_t BothBanksMs = 60000;
    struct Entry { uint32_t sector, crc; };
    struct Manifest {
        uint32_t magic, volume, generation, sequence, rootSequence, fingerprint, identity, count, fonts;
        Entry entries[Capacity];
        uint32_t crc;
        // Grow optional fonts from the other end. Adding a small settings file must
        // not shift (and erase) an unchanged multi-sector font pack.
        uint32_t offset(unsigned i) const { return (i < fonts ? i + 1 : Capacity - (i - fonts)) * Block; }
    };
    static_assert(sizeof(Manifest) <= Block);
public:
    struct Workspace {
        Manifest saved, current;
        alignas(4) uint8_t source[Block], candidate[Block];
    };
    VolumeGuard(BlockDevice& disk, fat::Observer& observer, Workspace& work)
        : LocalSectors(disk), disk_(disk), journal_(disk.journal_), work_(work), checker_(*this, observer) {}
    fat::Checker& checker() { return checker_; }
    bool read(uint32_t sector, uint8_t* data) override;
    // Recovery is allowed only on initial entry, never while committing host or local edits.
    bool verify(bool recover, bool bounded = true);
    bool readable() const { return readable_; }
    bool retryRoot(uint32_t fingerprint, bool& retry);
protected:
    bool check();
private:
    bool select();
    bool stockGeometry() const;
    static bool rootDirectory(const uint8_t* data, uint32_t cluster);
    bool zeroedRoot(unsigned& prefix) const;
    bool mergeRoot(unsigned prefix);
    bool prepareRoot();
    bool repairName();
    bool restoreFile();
    bool apply(uint32_t sector);
    bool checkpoint(); // False: the tree cannot be indexed. A bank that cannot be written is no failure.
    bool store();
    bool collect();
    bool add(uint32_t sector);
    bool files(uint32_t cluster, bool fonts);
    bool load(unsigned index);
    bool save(unsigned bank);
    bool valid(const Manifest& manifest) const;
    BlockDevice& disk_;
    BlockJournal& journal_;
    Workspace& work_;
    fat::Checker checker_;
    bool readable_ = false, limit_ = true;
    bool bounded_ = false, indexed_ = false, sealed_ = false;
    uint32_t started_ = 0, overlay_ = 0;
    int bank_ = -1;
};
} // namespace openosc
