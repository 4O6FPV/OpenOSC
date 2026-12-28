#pragma once
#include "openosc/plugin/runtime.hpp"

namespace openosc::plugin {
// One interpreter. WAMR clears the page at instantiation and Runtime clears the pool on load.
struct alignas(32) InterpreterStorage {
    uint8_t page[Runtime::PageBytes];
    uint8_t payload[Runtime::PayloadBytes];
    uint8_t pool[24 * 1024];
    char error[96];
};
#ifdef OPENOSC_GD32H737
// Valid from opening the browser until both the browser and the module are closed.
inline InterpreterStorage *interpreter = nullptr;
#endif
} // namespace openosc::plugin
