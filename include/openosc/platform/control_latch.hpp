#pragma once
#include <cstdint>

namespace openosc {
class ControlLatch {
public:
    static void holdPowerAtBoot();
    static void write(uint16_t value);
};
} // namespace openosc
