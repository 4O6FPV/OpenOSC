#pragma once
#if OPENOSC_PLUGINS
#include <cstddef>

namespace openosc::ui {
// A plugin's number as the instrument writes its own.
struct PluginValue {
    static const char *unit(const char *unit); // "Ohm" and "degC" as the DMM's; "-": none.
    // Its decimal places, fewer where the text would be longer than `width`. False: not a number, or too long.
    static bool number(double value, unsigned decimals, char *output, size_t capacity, unsigned width);
};
} // namespace openosc::ui
#endif
