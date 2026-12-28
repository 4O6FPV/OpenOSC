#pragma once
#include "openosc/plugin/abi.h"

namespace openosc::plugin {
// What a plugin file says about itself, checked whole (Package). The texts are printable ASCII with a NUL:
// plain labels, never a path or a format string.
struct Param {
    char label[16];
    double initial, low, high; // Finite, low <= initial <= high.
};
struct Manifest {
    char id[32], name[24], unit[8];
    uint8_t kind, source; // abi.h: OSC_KIND_*, OSC_SOURCE_*.
    uint8_t paramCount, decimals;
    uint32_t revision;
    Param params[OSC_MAX_PARAMS];
};
} // namespace openosc::plugin
