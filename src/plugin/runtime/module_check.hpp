#pragma once
#include <cstdint>

namespace openosc::plugin {
// Compares a WebAssembly module with the plugin profile (abi.h) before the interpreter sees it: its sections,
// what it exports, its memory, and the sizes that decide how long one instruction may take. The instructions
// themselves are for the interpreter's own loader, which validates every function. nullptr: the profile holds;
// otherwise what does not, in English. Reads nothing outside `bytes`.
const char *checkModule(const uint8_t *module, uint32_t bytes, bool block);
} // namespace openosc::plugin
