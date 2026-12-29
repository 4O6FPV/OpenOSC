#pragma once

namespace openosc {
// The optional third function of F4 on the voltage and current inputs.
struct MeterF4 {
#if defined(OPENOSC_LITE)
    bool temperature = false, currentLoop = false; // LITE has neither function.
#else
    bool temperature = true;
    bool currentLoop = true;
#endif
};
} // namespace openosc
