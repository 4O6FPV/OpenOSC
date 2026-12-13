#pragma once
#include <cstdint>

namespace openosc {
class ControlLatch {
public:
    static void holdPowerAtBoot();
    static void write(uint16_t value);
    static uint16_t applied(); // The word last shifted in (0 before the first).
};
} // namespace openosc
