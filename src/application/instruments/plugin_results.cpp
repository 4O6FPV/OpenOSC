#if OPENOSC_PLUGINS
#include "openosc/application/controller.hpp"
#include "openosc/plugin/catalog.hpp"
#include "openosc/plugin/result_log.hpp"
#include "openosc/plugin/session.hpp"
#include "openosc/update/crc32.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace openosc {
namespace {
// A fixed-size companion file made by the SDK. Derive the name from the local selection,
// never from a string supplied by the module. No CSV parser runs in the display loop.
bool fileReference(plugin::Session &session) {
    using plugin::Catalog;
    char path[Catalog::PathBytes];
    const char *name = session.filename(session.selected());
    if (std::strlen(name) < 5) return false;
    Catalog::path(name, path);
    std::memcpy(path + std::strlen(path) - 3, "REF", 3);
    struct Reference {
        char magic[4];
        uint8_t low[plugin::Session::Width], high[plugin::Session::Width];
        uint32_t crc;
    } ref{};
    static_assert(sizeof ref == 328);
    FIL file{};
    if (f_open(&file, path, FA_READ) != FR_OK) return false;
    UINT size = 0;
    const bool ok = f_size(&file) == sizeof ref && f_read(&file, &ref, sizeof ref, &size) == FR_OK;
    if (f_close(&file) != FR_OK || !ok || size != sizeof ref || std::memcmp(ref.magic, "REF1", 4) ||
        Crc32::compute(&ref, offsetof(Reference, crc)) != ref.crc) return false;
    for (unsigned x = 0; x < plugin::Session::Width; ++x) if (ref.low[x] > ref.high[x]) return false;
    session.reference(ref.low, ref.high);
    return true;
}
} // namespace

bool ApplicationController::logPluginResult(uint32_t now) {
    static plugin::ResultLog log;
    return fs_.mounted() && !fs_.readOnly() && log.append(plugin::Session::instance(), now);
}

// REF is a frozen screen trace. Map it back through the displayed channel's axis and window.
// A plugin compares complete records: refuse a cropped or sparse reference instead of inventing data.
void ApplicationController::setPluginReference() {
    auto &session = plugin::Session::instance();
    const auto &model = view_.waveform().model();
    const auto &window = model.viewport();
    const auto channel = session.channel();
    const uint32_t samples = model.metadata().samples;
    if (!model.hasReference() && fs_.mounted() && fileReference(session)) return;
    if (!model.hasFrame() || !model.hasReference() || samples < plugin::Session::Width || !window.width ||
        (channel != OSC_SOURCE_SCOPE_CH1 && channel != OSC_SOURCE_SCOPE_CH2))
        return session.reference(nullptr, nullptr);
    const auto axis = model.shownAxis(channel - OSC_SOURCE_SCOPE_CH1);
    if (!axis.factor) return session.reference(nullptr, nullptr);
    constexpr unsigned Width = plugin::Session::Width;
    uint8_t low[Width], high[Width];
    for (unsigned x = 0; x < Width; ++x) {
        const int first = window.sampleX(x * samples / Width);
        const int last = window.sampleX((x + 1) * samples / Width - 1);
        if (first < 0 || last < first || last >= window.width) return session.reference(nullptr, nullptr);
        int bottom = 255, top = 0;
        for (int i = first; i <= last; ++i) {
            const auto &col = model.storage().reference.columns[i];
            for (int y : {col.first, col.a, col.b, col.last}) {
                if (y == plot::Missing) continue;
                const int code = int(std::round(std::clamp(axis.code(y + model.referenceOffset()) + 128., 0., 255.)));
                bottom = std::min(bottom, code);
                top = std::max(top, code);
            }
        }
        if (bottom > top) return session.reference(nullptr, nullptr);
        low[x] = uint8_t(bottom);
        high[x] = uint8_t(top);
    }
    session.reference(low, high);
}
} // namespace openosc
#endif
