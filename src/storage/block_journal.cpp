#include "openosc/platform/board.hpp"
#include "openosc/platform/watchdog.hpp"
#include "openosc/storage/block_journal.hpp"
#include "openosc/storage/nor_flash.hpp"
#include "openosc/update/crc32.hpp"
#include <cstddef>
#include <cstring>

namespace openosc {
namespace {
constexpr uint32_t VolumeMagic = 0x4a53434f; // OCSJ
constexpr uint32_t FormatMagic = 0x31464a4f; // OJF1
constexpr uint32_t RecordMagic = 0x3152434a; // JCR1
constexpr uint32_t DoneMagic = 0x31444e4a;   // JND1
constexpr uint32_t FatBootState = 37;
constexpr uint8_t FatBootFlags = 3;
constexpr unsigned PhysicalStateShift = 8;
constexpr uint32_t DirectoryEntryBytes = 32;
constexpr uint32_t AliasCount = 1024;
constexpr const char* StockDirectories[] = {"FIRMWARE   ", "APPLIC~1   ", "LOG        ", "PIC        ", "DATA       "};

int aliasIndex(const uint8_t* name) {
    if (std::memcmp(name, "OSCR", 4) || std::memcmp(name + 8, "DIR", 3)) return -1;
    unsigned value = 0;
    for (unsigned i = 4; i < 8; ++i) {
        const auto c = name[i];
        if (c >= '0' && c <= '9') value = 16 * value + c - '0';
        else if (c >= 'A' && c <= 'F') value = 16 * value + c - 'A' + 10;
        else return -1;
    }
    return value < AliasCount ? int(value) : -1;
}

uint8_t shortNameChecksum(const uint8_t* entry) {
    uint8_t sum = 0;
    for (unsigned i = 0; i < 11; ++i) sum = uint8_t(((sum & 1) << 7) + (sum >> 1) + entry[i]);
    return sum;
}

bool stockLongName(const uint8_t* entry, uint8_t checksum) {
    // The factory names fit in one long-name entry, including "Application".
    return entry[0] == 0x41 && entry[11] == 0x0f && entry[13] == checksum;
}

struct VolumeMarker {
    uint32_t magic, version, bootCrc, crc;
};

// Old readers use the original record prefix. A write by an older build invalidates
// the root checkpoint until a clean check has recorded that build's changes.
struct RootRevision {
    uint32_t recordCrc, sequence, crc;
};

struct Complete {
    uint32_t magic, sequence, recordCrc, crc;
};

template<typename T> uint32_t recordCrc(const T& record) {
    static_assert(offsetof(T, crc) + sizeof(uint32_t) == sizeof(T));
    return Crc32::compute(&record, offsetof(T, crc));
}

uint32_t little16(const uint8_t* bytes) { return bytes[0] | uint32_t(bytes[1]) << 8; }
} // namespace

bool BlockJournal::supported() const {
    const auto& geometry = nor_.geometry();
    return geometry.capacity == ChipBytes && geometry.eraseSize == BlockBytes && geometry.pageSize == 256;
}

bool BlockJournal::fail(const char* error) {
    error_ = error;
    return false;
}

bool BlockJournal::readVolume(Volume& volume) {
    alignas(4) uint8_t boot[512];
    if (!nor_.read(0, boot, sizeof boot)) return fail("CANNOT READ JOURNAL VOLUME");
    volume = {};
    const auto reserved = little16(boot + 14), fat = little16(boot + 22);
    // Recovery creates a stock-compatible FAT12/16 superfloppy; the stock label write only changes the root.
    if (boot[510] != 0x55 || boot[511] != 0xaa || little16(boot + 11) != BlockBytes
        || little16(boot + 19) != StockDiskBytes / BlockBytes || !reserved || !fat
        || boot[16] != 1 || little16(boot + 17) != 512) return true;
    const auto root = (reserved + fat) * BlockBytes;
    constexpr uint32_t rootBytes = 512 * 32;
    if (root <= StockDiskBytes - rootBytes) {
        const auto physical = uint8_t(boot[FatBootState] & FatBootFlags);
        boot[FatBootState] &= ~FatBootFlags;
        volume = {Crc32::compute(boot, sizeof boot), root, rootBytes, physical};
    }
    return true;
}

bool BlockJournal::open(uint8_t* scratch) {
    active_ = pending_ = rescan_ = false;
    error_ = nullptr;
    if (!supported()) return true;
    VolumeMarker preparing{}, marker{};
    if (!nor_.read(MarkerAddress, &preparing, sizeof preparing)
        || !nor_.read(MarkerAddress + CompleteOffset, &marker, sizeof marker)) return fail("CANNOT READ JOURNAL MARKER");
    if (marker.magic != VolumeMagic || marker.version != 1 || marker.crc != recordCrc(marker)) {
        if (preparing.magic == FormatMagic && preparing.version == 1 && preparing.crc == recordCrc(preparing))
            return fail("FORMAT INTERRUPTED. FORMAT DISK AGAIN");
        return true;
    }
    Volume volume;
    if (!readVolume(volume)) return false;
    if (!volume.root || volume.fingerprint != marker.bootCrc) return true;
    volume_ = volume;
    active_ = true;
    if (!scan()) return false;
    if (pending_) {
        if (!nor_.read(slotAddress(slot_) + BlockBytes, scratch, BlockBytes)) return fail("CANNOT READ JOURNAL DATA");
        if (!finish(scratch)) return false;
    }
    return true;
}

bool BlockJournal::housekeeping(uint8_t* scratch) {
    if (!active_) return true;
    const auto& volume = volume_;
    // A computer attached through stock USB may have updated the physical bits outside the journal.
    if (volume.bootState != (record_.bootState >> PhysicalStateShift)
        && !saveBootState(volume.bootState | (uint32_t(volume.bootState) << PhysicalStateShift))) return false;
    return reconcileStockRoot(volume, scratch);
}

bool BlockJournal::removeStockLongName(uint32_t address, uint32_t entry, uint8_t* scratch) {
    const auto checksum = shortNameChecksum(scratch + entry);
    if (entry) {
        auto* previous = scratch + entry - DirectoryEntryBytes;
        if (stockLongName(previous, checksum)) previous[0] = 0xe5;
        return true;
    }
    alignas(4) uint8_t previous[DirectoryEntryBytes];
    if (!nor_.read(address - DirectoryEntryBytes, previous, sizeof previous)) return false;
    if (!stockLongName(previous, checksum)) return true;
    // Entry zero has no preceding edits in this scratch block. Journal the long entry first so a cut
    // leaves the stock short name visible for the next reconciliation pass.
    const auto previousBlock = address - BlockBytes;
    if (!nor_.read(previousBlock, scratch, BlockBytes)) return false;
    scratch[BlockBytes - DirectoryEntryBytes] = 0xe5;
    return write(previousBlock, scratch) && nor_.read(address, scratch, BlockBytes);
}

// Length of a complete factory entry, including its optional preceding long name.
// A restart can reuse deleted slots before the lost block or refill the block itself.
unsigned BlockJournal::stockItem(const uint8_t* entry, unsigned available) {
    const bool longName = entry[11] == 0x0f;
    if (longName) {
        if (available < 2 * DirectoryEntryBytes || entry[12] || little16(entry + 26)
            || !stockLongName(entry, shortNameChecksum(entry + DirectoryEntryBytes))) return 0;
        entry += DirectoryEntryBytes;
    }
    if (little16(entry + 20) || little16(entry + 28) || little16(entry + 30)) return 0;
    const auto cluster = little16(entry + 26);
    if (!longName && entry[11] == 8 && !cluster && !std::memcmp(entry, "FLASH      ", 11)) return DirectoryEntryBytes;
    if (entry[11] != 0x10 || cluster < 2) return 0;
    for (const auto* name : StockDirectories)
        if (!std::memcmp(entry, name, 11)) return longName ? 2 * DirectoryEntryBytes : DirectoryEntryBytes;
    return 0;
}

bool BlockJournal::stockAdditions(const uint8_t* live, const uint8_t* saved) {
    bool end = false;
    for (unsigned p = 0; p < BlockBytes;) {
        if (!live[p]) end = true;
        if (!std::memcmp(live + p, saved + p, DirectoryEntryBytes)) { p += DirectoryEntryBytes; continue; }
        const unsigned size = stockItem(live + p, BlockBytes - p);
        if (end || !size) return false;
        for (unsigned i = 0; i < size; i += DirectoryEntryBytes)
            if (saved[p + i] && saved[p + i] != 0xe5) return false;
        p += size;
    }
    return true;
}

bool BlockJournal::reconcileStockRoot(const Volume& volume, uint8_t* scratch) {
    // The factory can recreate its label and directories while the original root block is torn.
    // Keep the first live directory and preserve any later copies under unique short names.
    uint32_t aliases[AliasCount / 32]{};
    for (uint32_t offset = 0; offset < volume.rootBytes; offset += BlockBytes) {
        if (!nor_.read(volume.root + offset, scratch, BlockBytes)) return fail("CANNOT READ FAT ROOT");
        for (uint32_t entry = 0; entry < BlockBytes; entry += DirectoryEntryBytes) {
            const int alias = aliasIndex(scratch + entry);
            if (alias >= 0) aliases[alias / 32] |= 1UL << (alias % 32);
        }
    }
    bool label = false, end = false;
    bool directories[sizeof StockDirectories / sizeof *StockDirectories]{};
    unsigned alias = 0;
    for (uint32_t offset = 0; offset < volume.rootBytes; offset += BlockBytes) {
        const auto address = volume.root + offset;
        if (!nor_.read(address, scratch, BlockBytes)) return fail("CANNOT READ FAT ROOT");
        bool changed = false;
        for (uint32_t entry = 0; entry < BlockBytes; entry += DirectoryEntryBytes) {
            auto* item = scratch + entry;
            if (item[0] == 0) { end = true; continue; }
            if ((item[11] & 0x1f) == 0x08 && !std::memcmp(item, "FLASH      ", 11)) {
                if (label) { item[0] = 0xe5; changed = true; }
                else if (!end) label = true;
                continue;
            }
            if ((item[11] & 0x18) != 0x10) continue;
            for (unsigned directory = 0; directory < sizeof directories / sizeof *directories; ++directory) {
                if (std::memcmp(item, StockDirectories[directory], 11)) continue;
                if (directories[directory]) {
                    while (alias < AliasCount && (aliases[alias / 32] & (1UL << (alias % 32)))) ++alias;
                    if (alias == AliasCount) return fail("NO FREE STOCK DIRECTORY ALIAS");
                    if (!removeStockLongName(address, entry, scratch)) return fail("CANNOT REPAIR STOCK DIRECTORY NAME");
                    std::memcpy(item, "OSCR0000DIR", 11);
                    constexpr char Hex[] = "0123456789ABCDEF";
                    for (unsigned digit = 0; digit < 4; ++digit) item[7 - digit] = Hex[(alias >> (digit * 4)) & 15];
                    ++alias;
                    changed = true;
                } else if (!end) directories[directory] = true;
                break;
            }
        }
        if (changed && !write(address, scratch)) return false;
    }
    return true;
}

bool BlockJournal::clearMetadata(uint32_t address) {
    uint8_t erased[sizeof(Record)]{};
    for (auto& byte : erased) byte = 0xff;
    bool cleanHeader, cleanDone;
    if (!nor_.eraseSector(address) || !nor_.matches(address, erased, sizeof erased, cleanHeader)
        || !nor_.matches(address + CompleteOffset, erased, sizeof erased, cleanDone)
        || !cleanHeader || !cleanDone) return fail("CANNOT ERASE JOURNAL METADATA");
    Watchdog::progress();
    return true;
}

bool BlockJournal::discard() {
    active_ = pending_ = rescan_ = false;
    return clearMetadata(MarkerAddress);
}

bool BlockJournal::prepareFormat() {
    if (!discard()) return false;
    VolumeMarker marker{FormatMagic, 1, 0, 0};
    marker.crc = recordCrc(marker);
    if (!nor_.programPage(MarkerAddress, reinterpret_cast<const uint8_t*>(&marker), sizeof marker))
        return fail("CANNOT MARK FAT FORMAT");
    // The checkpoint seal went with the marker: VolumeGuard discards both generations before it seals
    // the banks again, even when a new format happens to produce an identical BPB.
    error_ = nullptr;
    return true;
}

bool BlockJournal::enable() {
    if (!supported()) return false;
    Volume volume;
    if (!readVolume(volume)) return false;
    if (!volume.root) return fail("UNSUPPORTED JOURNAL VOLUME");
    for (uint32_t slot = 0; slot < SlotCount; ++slot) {
        uint32_t magic;
        if (!nor_.read(slotAddress(slot), &magic, sizeof magic)) return fail("CANNOT READ JOURNAL SLOT");
        if (magic != 0xffffffffU) clearMetadata(slotAddress(slot));
    }
    volume_ = volume;
    // A slot that cannot be erased may keep a valid record of the previous format: supersede it before
    // the marker makes the ring count.
    if (!scan() || (record_.magic && !append(0, nullptr, 0))) return false;
    VolumeMarker marker{VolumeMagic, 1, volume.fingerprint, 0};
    marker.crc = recordCrc(marker);
    if (!nor_.programPage(MarkerAddress + CompleteOffset, reinterpret_cast<const uint8_t*>(&marker), sizeof marker))
        return fail("CANNOT ENABLE JOURNAL");
    pending_ = rescan_ = false;
    active_ = true;
    error_ = nullptr;
    return true;
}

// A host rename recorded anywhere in the ring must survive recovery. Otherwise
// compare the entire entry in the most recent payload for this particular block.
BlockJournal::EntryHistory BlockJournal::entryHistory(uint32_t target, unsigned offset,
        const uint8_t* expected, const uint8_t* name, uint8_t* scratch) {
    auto result = EntryHistory::Missing;
    uint32_t newest = 0;
    if (!record_.magic) return result;
    for (uint32_t slot = 0; slot < SlotCount; ++slot) {
        Record record;
        const auto address = slotAddress(slot);
        if (!nor_.read(address, &record, sizeof record)) return EntryHistory::Error;
        if (record.magic != RecordMagic || record.target != target || record.crc != recordCrc(record)) continue;
        if (!nor_.read(address + BlockBytes, scratch, BlockBytes)) return EntryHistory::Error;
        if (Crc32::compute(scratch, BlockBytes) != record.dataCrc) return EntryHistory::Changed;
        for (unsigned p = 0; p < BlockBytes; p += DirectoryEntryBytes)
            if (!std::memcmp(scratch + p, name, 11)) return EntryHistory::Changed;
        if (result == EntryHistory::Missing || int32_t(record.sequence - newest) > 0) {
            newest = record.sequence;
            result = std::memcmp(scratch + offset, expected, DirectoryEntryBytes)
                ? EntryHistory::Changed : EntryHistory::Original;
        }
    }
    return result;
}

bool BlockJournal::scan() {
    bool found = false;
    record_ = {};
    slot_ = SlotCount - 1;
    pending_ = false;
    for (uint32_t slot = 0; slot < SlotCount; ++slot) {
        Record candidate;
        if (!nor_.read(slotAddress(slot), &candidate, sizeof candidate)) return fail("CANNOT READ JOURNAL RECORD");
        if (candidate.magic != RecordMagic || candidate.crc != recordCrc(candidate)) continue;
        // Retain the newest completed record as a fence while erasing or reusing old slots.
        if (found && int32_t(candidate.sequence - record_.sequence) <= 0) continue;
        record_ = candidate;
        slot_ = slot;
        found = true;
    }
    rootSequence_ = 0;
    if (!found) return true;
    RootRevision revision;
    if (!nor_.read(slotAddress(slot_) + sizeof(Record), &revision, sizeof revision)) return fail("CANNOT READ ROOT REVISION");
    rootSequence_ = revision.recordCrc == record_.crc && revision.crc == recordCrc(revision)
        ? revision.sequence : record_.sequence;
    constexpr auto flags = uint32_t(FatBootFlags) | (uint32_t(FatBootFlags) << PhysicalStateShift);
    if (record_.target >= StockDiskBytes || record_.target % BlockBytes || (record_.bootState & ~flags))
        return fail("INVALID JOURNAL TARGET");
    if (!record_.target) return true; // A boot-state record is complete at the header.
    Complete done;
    if (!nor_.read(slotAddress(slot_) + CompleteOffset, &done, sizeof done)) return fail("CANNOT READ JOURNAL STATE");
    pending_ = !(done.magic == DoneMagic && done.sequence == record_.sequence
                 && done.recordCrc == record_.crc && done.crc == recordCrc(done));
    return true;
}

bool BlockJournal::finish(const uint8_t* data) {
    if (record_.dataCrc != Crc32::compute(data, BlockBytes)) return fail("JOURNAL DATA CHECKSUM FAILED");
    // A torn erase/program may read correctly. Replay forces a fresh erase even in that case.
    if (!nor_.writeSector(record_.target, data, true)) return fail("CANNOT APPLY JOURNAL DATA");
    Complete done{DoneMagic, record_.sequence, record_.crc, 0};
    done.crc = recordCrc(done);
    // The block is in place. When its slot cannot take the mark, an empty newer record ends the replay.
    if (!nor_.programPage(slotAddress(slot_) + CompleteOffset, reinterpret_cast<const uint8_t*>(&done), sizeof done)
        && !append(0, nullptr, record_.bootState)) return fail("CANNOT COMPLETE JOURNAL RECORD");
    Watchdog::progress();
    pending_ = rescan_ = false;
    error_ = nullptr;
    return true;
}

bool BlockJournal::write(uint32_t target, const uint8_t* data) {
    if (!active_ || !target || target >= StockDiskBytes || target % BlockBytes)
        return fail("INVALID JOURNAL TARGET");
    if (rescan_ && !scan()) return false;
    if (pending_) return target == record_.target ? finish(data) : fail("OTHER JOURNAL WRITE PENDING");
    bool identical;
    if (!nor_.matches(target, data, BlockBytes, identical)) return fail("CANNOT COMPARE NOR BLOCK");
    if (identical) {
        rescan_ = false;
        error_ = nullptr;
        return true;
    }
    if (!append(target, data, record_.bootState)) return false;
    pending_ = true;
    return finish(data);
}

// Publish a record, with the block it describes, in the next slot that verifies. The search passes over
// worn slots, never reaches the newest record and ends early on a chip that answers with timeouts.
// Every try takes a new sequence: a record that was stored but failed its readback stays older than the
// one that follows it.
bool BlockJournal::append(uint32_t target, const uint8_t* data, uint32_t bootState) {
    rescan_ = true;
    const uint32_t start = Board::milliseconds(), last = slot_, sequence = record_.sequence;
    const uint32_t dataCrc = data ? Crc32::compute(data, BlockBytes) : 0;
    for (uint32_t step = 1; step < SlotCount; ++step) {
        const auto slot = (last + step) % SlotCount;
        Record record{RecordMagic, sequence + step, target, dataCrc, bootState, 0};
        if (clearMetadata(slotAddress(slot)) && (!data || nor_.writeSector(slotAddress(slot) + BlockBytes, data, true))
            && publish(slot, record)) return true;
        if (uint32_t(Board::milliseconds() - start) >= SlotSearchMs) break;
    }
    return fail("NO USABLE JOURNAL SLOT");
}

bool BlockJournal::publish(uint32_t slot, Record& record) {
    record.crc = recordCrc(record);
    const bool root = record.target >= volume_.root && record.target - volume_.root < volume_.rootBytes;
    struct Header { Record record; RootRevision revision; };
    Header header{record, {record.crc, root ? record.sequence : rootSequence_, 0}};
    header.revision.crc = recordCrc(header.revision);
    if (!nor_.programPage(slotAddress(slot), reinterpret_cast<const uint8_t*>(&header), sizeof header))
        return fail("CANNOT COMMIT JOURNAL RECORD");
    rootSequence_ = header.revision.sequence;
    record_ = record;
    slot_ = slot;
    return true;
}

bool BlockJournal::writeBoot(const uint8_t* data) {
    // Linux writes the extended FAT12/16 BPB dirty bit at mount and unmount. Keep the physical BPB
    // valid during that write: the stock loader mounts it before OpenOSC can replay anything.
    uint8_t physicalState;
    bool prefix, suffix;
    if (!nor_.read(FatBootState, &physicalState, 1) || !nor_.matches(0, data, FatBootState, prefix)
        || !nor_.matches(FatBootState + 1, data + FatBootState + 1, BlockBytes - FatBootState - 1, suffix))
        return fail("CANNOT READ FAT BOOT SECTOR");
    if (!prefix || !suffix || ((physicalState ^ data[FatBootState]) & ~FatBootFlags))
        return fail("FORMAT PROTECTED FAT IN RECOVERY");
    if (rescan_ && !scan()) return false;
    if (pending_) return fail("OTHER JOURNAL WRITE PENDING");
    const auto state = (data[FatBootState] & FatBootFlags) | (uint32_t(physicalState & FatBootFlags) << PhysicalStateShift);
    return saveBootState(state);
}

bool BlockJournal::saveBootState(uint32_t state) {
    if (state != record_.bootState && !append(0, nullptr, state)) return false;
    rescan_ = false;
    error_ = nullptr;
    return true;
}

void BlockJournal::presentBootState(uint32_t address, uint8_t* data, uint32_t size) const {
    if (!active_ || address > FatBootState || size <= FatBootState - address) return;
    auto& state = data[FatBootState - address];
    if ((state & FatBootFlags) != (record_.bootState >> PhysicalStateShift)) return;
    state = uint8_t((state & ~FatBootFlags) | (record_.bootState & FatBootFlags));
}
} // namespace openosc
