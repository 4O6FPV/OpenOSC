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
    uint8_t abiMinor, features; // OSC_FEATURE_* for Scope or OSC_METER_INDICATOR for continuity.
    uint32_t revision;
    Param params[OSC_BLOCK_PARAMS];
    bool scope() const { return kind == OSC_KIND_BLOCK && (source == OSC_SOURCE_SCOPE_CH1 || source == OSC_SOURCE_SCOPE_CH2); }
    bool face() const { return kind == OSC_KIND_BLOCK && source == OSC_SOURCE_FACE; }
    bool meter() const { return kind == OSC_KIND_SCALAR || face(); }
    bool indicator() const { return kind == OSC_KIND_SCALAR && (features & OSC_METER_INDICATOR); }
};
} // namespace openosc::plugin
