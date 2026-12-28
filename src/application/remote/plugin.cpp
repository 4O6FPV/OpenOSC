#if OPENOSC_PLUGINS
#include "openosc/application/scpi_backend.hpp"
#include "openosc/application/controller.hpp"
#include "openosc/plugin/session.hpp"
#include "openosc/plugin/extension.hpp"
#include <cmath>

namespace openosc {
const char *InstrumentBackend::pluginStatus() const {
    const auto &s = plugin::Session::instance();
    return s.active() ? s.status() : "";
}
int16_t InstrumentBackend::pluginCommand(const char *message) {
    auto &s = plugin::Session::instance();
    auto *ext = s.extension();
    if (s.armed() || !ext || !ext->has(OSC_PORT_COMMAND)) return -221;
    return ext->command(message) ? 0 : -221;
}
const char *InstrumentBackend::pluginId() const {
    const auto &s = plugin::Session::instance();
    return s.active() ? s.manifest()->id : "";
}
int16_t InstrumentBackend::pluginField(scpi::PluginField field, unsigned index, bool write, double &value) {
    auto &s = plugin::Session::instance();
    if (!s.active() || (write && (s.armed() || !std::isfinite(value)))) return -221;
    const auto &m = *s.manifest();
    switch (field) {
    case scpi::PluginField::Count: value = m.paramCount; break;
    case scpi::PluginField::Parameter:
        if (index >= m.paramCount) return -222;
        if (write) {
            if (value < m.params[index].low || value > m.params[index].high) return -222;
            s.setParam(index, value);
        } else value = s.param(index);
        break;
    case scpi::PluginField::Channel:
        if (!m.scope()) return -221;
        if (write) {
            if (m.abiMinor < 2 || (m.features & OSC_FEATURE_VIDEO && application_.pluginPicture())) return -221;
            if (value != 1 && value != 2) return -222;
            s.channel(uint8_t(value));
            if (m.features & OSC_FEATURE_REFERENCE) application_.setPluginReference();
        } else value = s.channel();
        break;
    case scpi::PluginField::Result:
        if (m.kind == OSC_KIND_SCALAR) {
            if (index) return -222;
            if (!s.hasValue()) return -230;
            value = s.value();
        } else {
            if (index >= s.readouts() || !std::isfinite(s.readout(index))) return -230;
            value = s.readout(index);
        }
        break;
    }
    return 0;
}
} // namespace openosc
#endif
