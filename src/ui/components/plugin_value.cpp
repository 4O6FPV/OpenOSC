#if OPENOSC_PLUGINS
#include "openosc/ui/components/plugin_value.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/ui/format/meter.hpp"
#include <cmath>
#include <cstring>

namespace openosc::ui {
const char *PluginValue::unit(const char *unit) {
    if (!unit || !std::strcmp(unit, "-")) return "";
    return std::strlen(unit) <= 4 ? MeterText::unit(unit) : unit;
}
bool PluginValue::number(double value, unsigned decimals, char *output, size_t capacity, unsigned width) {
    if (!std::isfinite(value)) return false;
    for (unsigned places = decimals + 1; places-- > 0;) {
        const size_t length = Decimal::fixed(value, places, output, capacity);
        if (length && length <= width) return true;
    }
    return false;
}
} // namespace openosc::ui
#endif
