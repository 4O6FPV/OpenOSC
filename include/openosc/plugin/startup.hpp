#pragma once
#include "openosc/plugin/catalog.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/storage/open_readers.hpp"
#include "openosc/update/crc32.hpp"
#include <cstring>
#if defined(__arm__) || defined(__thumb__)
#include "stm32h7xx_hal.h"
#endif

namespace openosc::plugin {
// One explicit startup choice for this instrument, separate from the settings a plugin can save.
// Like profiles, this assumes trusted storage. The checksum detects damage and accidental copies.
class Startup {
public:
    static constexpr const char *Path = "/openosc/SETTINGS/PLUGBOOT.CFG";
    const char *name() const { return data_.name; }
    bool matches(const char *file, uint32_t crc, uint32_t bytes) const {
        return *name() && data_.package == crc && data_.bytes == bytes && !std::strcmp(name(), file);
    }
    void load() {
        data_ = {};
        FIL file{};
        if (f_open(&file, Path, FA_READ) != FR_OK) return;
        UINT got = 0;
        const bool ok = f_size(&file) == sizeof data_ && f_read(&file, &data_, sizeof data_, &got) == FR_OK &&
                        got == sizeof data_ && !data_.name[sizeof data_.name - 1] && data_.check == checksum(data_);
        if (f_close(&file) != FR_OK || !ok) data_ = {};
    }
    bool save(const char *file, uint32_t crc, uint32_t bytes) {
        if (storage::openReaders || storage::ensureDirectory(storage::Layout::Settings) != FR_OK) return false;
        Record next{};
        const size_t length = std::strlen(file);
        if (!length || length >= sizeof next.name) return false;
        std::memcpy(next.name, file, length);
        next.package = crc;
        next.bytes = bytes;
        next.check = checksum(next);
        FIL out{};
        if (f_open(&out, Path, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) return false;
        UINT put = 0;
        const bool ok = f_write(&out, &next, sizeof next, &put) == FR_OK && put == sizeof next;
        if (f_close(&out) != FR_OK || !ok) { data_ = {}; return false; }
        data_ = next;
        return true;
    }
    bool clear() {
        if (storage::openReaders) return false;
        const auto result = f_unlink(Path);
        if (result != FR_OK && result != FR_NO_FILE && result != FR_NO_PATH) return false;
        data_ = {};
        return true;
    }
private:
    struct Record {
        char name[Catalog::NameBytes];
        uint32_t package, bytes, check;
    } data_{};
    static uint32_t checksum(const Record &record) {
        Crc32 crc;
#if defined(__arm__) || defined(__thumb__)
        crc.update(reinterpret_cast<const void *>(UID_BASE), 12);
#endif
        crc.update(&record, offsetof(Record, check));
        return crc.value();
    }
};
} // namespace openosc::plugin
