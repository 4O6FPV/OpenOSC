#pragma once
#include "openosc/storage/fat/volume.hpp"
#include "openosc/update/crc32.hpp"

namespace openosc::fat {
struct Report {
    uint32_t files = 0, directories = 0, erasedEntries = 0, directorySizes = 0;
    uint32_t lostClusters = 0, freeClusters = 0, badClusters = 0;
    uint32_t chainErrors = 0, invalidEntries = 0, mirrorErrors = 0;
    // Mismatching FAT sector pairs with an erased tail on exactly one side.
    uint32_t erasedFatSectors = 0;
    uint32_t fingerprint = 0;
    uint8_t bits = 0;
    bool dirty = false, label = false, info = false, erasedRoot = false;
    // Checker::restoreMirror may copy the intact side over each erased sector (see there). The mismatch
    // still blocks every other repair until that restore is done.
    bool mirrorRestorable = false;
    bool blocked() const { return chainErrors || invalidEntries || mirrorErrors; }
    bool needsExplicitRepair() const { return blocked() || erasedEntries || directorySizes || lostClusters || info; }
    uint32_t fixes() const { return erasedEntries + directorySizes + lostClusters + dirty + label + info; }
};
class Observer {
public:
    virtual void checkpoint() {} // Progress without redrawing between the scan's reported phases.
    virtual void progress(const char* phase, uint32_t done, uint32_t total) = 0;
protected:
    ~Observer() = default;
};
class Checker {
public:
    static constexpr uint32_t MaxClusters = 262144;
    // FAT sectors a mirror restore can map: a FAT32 table of MaxClusters in 512-byte sectors.
    static constexpr uint32_t MaxFatSectors = ((MaxClusters + 2) * 4 + 511) / 512;
    Checker(SectorDevice& disk, Observer& observer) : volume_(disk), observer_(observer) {}
    static bool erasedTail(const uint8_t* target, const uint8_t* source, uint32_t bytes);
    bool check();
    bool repair(uint32_t expectedFingerprint);
    // Host FAT drivers leave the dirty flag after a session ended without unmount, and the factory boot
    // renames the volume in the root entry only (f_setlabel), so BPB and root labels disagree. Repairs
    // exactly these two after a full check found nothing else (nothing blocked, no entries, sizes,
    // clusters or FSInfo to fix); otherwise writes nothing and leaves the volume to an explicit repair.
    // A volume that cannot be checked is left to the mount. False only when the repair failed (error()).
    bool reconcileMetadata();
    // Two mirrored FAT copies that differ only where one copy has erased sector tails: the check reads the
    // tree twice, once through each copy. It offers restore only when the intact copy is structurally
    // valid, the erased copy fails those checks, and every target erase block lies inside the erased
    // copy. This keeps one intact copy available through another power cut. After confirmation this
    // checks again, requires the same fingerprint, copies each intact sector over its erased partner with
    // a verified write, and checks the whole volume once more. Other fixes then follow the normal repair.
    bool restoreMirror(uint32_t expectedFingerprint);
    // Read the checked allocation map while the volume is exclusively owned.
    const Geometry& geometry() const { return volume_.geometry(); }
    bool next(uint32_t cluster, uint32_t& next) { return volume_.entry(cluster, next); }
    const Report& report() const { return report_; }
    const char* error() const { return error_ ? error_ : volume_.error(); }
private:
    bool metadata();
    bool reserved();
    bool traverse();
    bool trial(FatSource source, const Report& raw, bool& blocked);
    bool mirrorCandidate() const;
    bool allocation();
    bool directory(uint32_t cluster, bool root, unsigned depth, bool repair);
    bool directorySector(uint32_t sector, unsigned entries, bool root, unsigned depth, bool repair, bool& ended);
    bool claim(uint32_t cluster, uint32_t& count);
    bool repairAllocation();
    bool repairMetadata();
    bool fail(const char* message);
    bool marked(uint32_t c) const { return bitmap_[c / 8] & (1U << (c & 7)); }
    void mark(uint32_t c, bool set);
    Volume volume_;
    Observer& observer_;
    Report report_{};
    Crc32 fingerprint_;
    const char* error_ = nullptr;
    bool hasLabel_ = false;
    uint8_t label_[11]{};
    alignas(4) uint8_t buffer_[4096];
    uint8_t bitmap_[(MaxClusters + 2 + 7) / 8];
    uint8_t mismatch_[(MaxFatSectors + 7) / 8], erasedActive_[(MaxFatSectors + 7) / 8]; // Per FAT sector.
};
}
