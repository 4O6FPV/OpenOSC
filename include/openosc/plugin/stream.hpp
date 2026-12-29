#pragma once
#include "openosc/plugin/abi.h"

namespace openosc::plugin {
// The live view owns the otherwise idle trace history and the ordinary plugin canvas.
// Each bank ends on a row boundary. No guest address or native pointer crosses the ABI.
struct StreamFrame {
    static constexpr unsigned RowBytes = OSC_STREAM_WIDTH * sizeof(uint16_t);
    static constexpr unsigned TailBytes = OSC_CANVAS_WIDTH * OSC_CANVAS_HEIGHT;
    static constexpr unsigned Split = OSC_STREAM_HEIGHT - TailBytes / RowBytes;
    static constexpr unsigned HistoryBytes = Split * RowBytes;
    static_assert(TailBytes % RowBytes == 0 && Split < OSC_STREAM_HEIGHT);
    uint8_t *history = nullptr, *tail = nullptr;
    uint8_t *row(unsigned y) const {
        return y < Split ? history + y * RowBytes : tail + (y - Split) * RowBytes;
    }
};
} // namespace openosc::plugin
