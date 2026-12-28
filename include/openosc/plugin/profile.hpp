#pragma once
#include "openosc/plugin/manifest.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/storage/open_readers.hpp"
#include "openosc/update/crc32.hpp"
#include "ff.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace openosc::plugin {
// Only the user's numeric settings and preferred channel. Loading this file never enables a
// package, grants a permission, selects a capture preset or turns the generator on.
class Profile {
public:
    using Values = double[OSC_BLOCK_PARAMS];
    explicit Profile(uint32_t package) {
        std::snprintf(path_, sizeof path_, "%s/P%08lX.CFG", storage::Layout::Settings, (unsigned long)package);
        data_.package = package;
    }
    bool save(const Values &values, uint8_t source) {
        if (storage::openReaders || storage::ensureDirectory(storage::Layout::Settings) != FR_OK) return false;
        data_.source = source;
        std::copy_n(values, OSC_BLOCK_PARAMS, data_.values);
        data_.check = checksum();
        FIL file{};
        if (f_open(&file, path_, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) return false;
        UINT size = 0;
        const bool ok = f_write(&file, &data_, sizeof data_, &size) == FR_OK && size == sizeof data_;
        return f_close(&file) == FR_OK && ok;
    }
    void restore(const Manifest &m, Values &values, uint8_t &source) {
        FIL file{};
        if (f_open(&file, path_, FA_READ) != FR_OK) return;
        const uint32_t package = data_.package;
        UINT size = 0;
        const bool ok = f_size(&file) == sizeof data_ && f_read(&file, &data_, sizeof data_, &size) == FR_OK;
        if (f_close(&file) != FR_OK || !ok || size != sizeof data_ || data_.package != package || data_.check != checksum()) return;
        if (data_.source != source && !(m.scope() && (data_.source == OSC_SOURCE_SCOPE_CH1 || data_.source == OSC_SOURCE_SCOPE_CH2))) return;
        for (unsigned i = 0; i < m.paramCount; ++i) {
            const double value = data_.values[i];
            if (!std::isfinite(value) || value < m.params[i].low || value > m.params[i].high) return;
        }
        source = uint8_t(data_.source);
        std::copy_n(data_.values, m.paramCount, values);
    }
private:
    struct Data {
        Values values;
        uint32_t package, source, check, reserved;
    } data_{};
    uint32_t checksum() const { return Crc32::compute(&data_, offsetof(Data, check)); }
    char path_[40];
};
} // namespace openosc::plugin
