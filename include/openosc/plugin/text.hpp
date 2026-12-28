#pragma once
#include <cstddef>

namespace openosc::plugin {
// A text field a plugin fills: printable ASCII up to a NUL inside the field. It may be empty.
template <size_t N> bool text(const char (&field)[N]) {
    for (char c : field) {
        if (!c) return true;
        if (c < ' ' || c > '~') return false;
    }
    return false;
}
} // namespace openosc::plugin
