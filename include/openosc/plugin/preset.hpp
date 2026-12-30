#pragma once
#include "openosc/plugin/abi.h"
#include "openosc/decode/settings.hpp"
#include "openosc/plugin/text.hpp"
#include "openosc/update/crc32.hpp"
#include "ff.h"
#include <cstring>

namespace openosc::plugin {
// A separate, bounded data file. Only the selected UART fields are imported.
class Presets {
public:
    static constexpr char Path[] = "/openosc/PLUGINS/UART.OPR";
    unsigned count() const { return count_; }
    const OscUartPreset &operator[](unsigned i) const { return entries_[i]; }
    bool load() {
        count_ = 0;
        FIL file;
        if (f_open(&file, Path, FA_READ) != FR_OK) return false;
        const auto size = f_size(&file);
        UINT got = 0;
        const bool ok = size && size <= sizeof entries_ && !(size % sizeof(OscUartPreset)) &&
                        f_read(&file, entries_, size, &got) == FR_OK && got == size;
        f_close(&file);
        if (!ok) return false;
        const unsigned n = got / sizeof(OscUartPreset);
        for (unsigned i = 0; i < n; ++i)
            if (!valid(entries_[i])) return false;
        count_ = n;
        return true;
    }
    static bool valid(const OscUartPreset &p) {
        return !std::memcmp(p.magic, "UAR1", 4) && p.crc == Crc32::compute(&p, offsetof(OscUartPreset, crc)) &&
               *p.name && text(p.name) && p.baud >= 50 && p.baud <= 20000000 &&
               p.bits >= 5 && p.bits <= 9 && p.parity <= 4 && p.stop_half_bits >= 2 && p.stop_half_bits <= 4 &&
               p.msb_first <= 1 && p.inverted <= 1 && p.ascii <= 1 && p.channel <= 1 && !p.reserved;
    }
    static void apply(const OscUartPreset &p, decoding::Settings &s) {
        s.protocol = decoding::Protocol::Uart;
        s.enabled = 1;
        s.channel = p.channel;
        auto &u = s.uart;
        u.baud = p.baud;
        u.dataBits = p.bits;
        u.parity = p.parity;
        u.stopHalfBits = p.stop_half_bits;
        u.msbFirst = p.msb_first;
        u.inverted = p.inverted;
        u.ascii = p.ascii;
    }
private:
    unsigned count_ = 0;
    OscUartPreset entries_[OSC_UART_PRESETS]{};
};
} // namespace openosc::plugin
