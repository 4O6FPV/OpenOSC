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
    uint32_t revision, ports; // 0.3: required ports and the optional ones available here.
    bool stream() const { return abiMinor == 4; }
    bool extension() const { return kind == OSC_KIND_EXTENSION; }
    bool has(uint32_t mask) const { return (ports & mask) != 0; }
    bool controls() const { return has(OSC_PORT_CAPTURE | OSC_PORT_SINGLE | OSC_PORT_RANGE | OSC_PORT_GENERATOR); }
    Param params[OSC_BLOCK_PARAMS];
    bool scope() const { return extension() ? has(OSC_PORT_RECORD) : kind == OSC_KIND_BLOCK && (source == OSC_SOURCE_SCOPE_CH1 || source == OSC_SOURCE_SCOPE_CH2); }
    bool face() const { return kind == OSC_KIND_BLOCK && source == OSC_SOURCE_FACE; }
    bool meter() const { return kind == OSC_KIND_SCALAR || face() || has(OSC_PORT_METER); }
    bool meterKeys() const { return abiMinor == 5 && meter() && has(OSC_PORT_KEY); }
    bool indicator() const { return kind == OSC_KIND_SCALAR && (features & OSC_METER_INDICATOR); }
};
} // namespace openosc::plugin
