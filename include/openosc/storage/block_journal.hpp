#pragma once
#include <cstdint>

namespace openosc {
class NorFlash;

class BlockJournal {
public:
    static constexpr uint32_t BlockBytes = 4096;
    static constexpr uint32_t StockDiskBytes = 14 * 1024 * 1024;
    static constexpr const char* StockDirectories[] = {"FIRMWARE   ", "APPLIC~1   ", "LOG        ", "PIC        ", "DATA       "};
    explicit BlockJournal(NorFlash& nor) : nor_(nor) {}
    bool supported() const;
    bool open(uint8_t* scratch);
    // Only after checking the whole volume with exclusive local ownership.
    bool housekeeping(uint8_t* scratch);
    bool prepareFormat();
    bool enable();
    bool discard(); // Leave the medium without a journal.
    bool write(uint32_t target, const uint8_t* data);
    bool writeBoot(const uint8_t* data);
    void presentBootState(uint32_t address, uint8_t* data, uint32_t size) const;
    bool active() const { return active_; }
    const char* error() const { return error_; }

private:
    friend class VolumeGuard;
    struct Volume {
        uint32_t fingerprint = 0, root = 0, rootBytes = 0;
        uint8_t bootState = 0;
    };
    struct Record {
        uint32_t magic, sequence, target, dataCrc, bootState, crc;
    };
    // The stock 16 MiB bootloader exports the first 14 MiB. Keep journal blocks out of that view.
    static constexpr uint32_t ChipBytes = 16 * 1024 * 1024;
    static constexpr uint32_t SlotCount = 32;
    static constexpr uint32_t SlotBytes = 2 * BlockBytes;
    static constexpr uint32_t MarkerAddress = ChipBytes - (SlotCount * SlotBytes + BlockBytes);
    // Two independent banks, each with a commit block followed by its payload.
    static constexpr uint32_t BankBytes = 223 * BlockBytes;
    static constexpr uint32_t bank(unsigned index) { return StockDiskBytes + index * BankBytes; }
    static_assert(StockDiskBytes + 2 * BankBytes <= MarkerAddress);
    static constexpr uint32_t CompleteOffset = 256;
    static constexpr uint32_t slotAddress(uint32_t slot) { return MarkerAddress + BlockBytes + slot * SlotBytes; }
    bool scan();
    enum class EntryHistory { Missing, Original, Changed, Error };
    EntryHistory entryHistory(uint32_t target, unsigned offset, const uint8_t* expected,
                              const uint8_t* name, uint8_t* scratch);
    uint32_t rootSequence_ = 0;
    Volume volume_{};
    static constexpr uint32_t SlotSearchMs = 2000;
    bool finish(const uint8_t* data);
    bool append(uint32_t target, const uint8_t* data, uint32_t bootState);
    bool publish(uint32_t slot, Record& record);
    bool saveBootState(uint32_t state);
    bool readVolume(Volume& volume);
    static unsigned stockItem(const uint8_t* entry, unsigned available);
    static bool stockAdditions(const uint8_t* live, const uint8_t* saved);
    bool reconcileStockRoot(const Volume& volume, uint8_t* scratch);
    bool removeStockLongName(uint32_t address, uint32_t entry, uint8_t* scratch);
    bool clearMetadata(uint32_t address);
    bool fail(const char* error);
    NorFlash& nor_;
    const char* error_ = nullptr;
    Record record_{};
    uint32_t slot_ = SlotCount - 1;
    bool active_ = false, pending_ = false, rescan_ = false;
};
} // namespace openosc
