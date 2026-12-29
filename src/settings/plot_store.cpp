#include "openosc/settings/theme_store.hpp"
#include "openosc/i18n/text.hpp"

namespace openosc {
bool ThemeStore::savePlot(const plot::Options &options, const plot::ChannelFilters &filters) {
    if (!options.valid()) {
        error_ = TextId::MsgInvalidDisplayOptions;
        return false;
    }
    if (!fs_.mounted()) {
        error_ = TextId::CsvStorageNotAvailable;
        return false;
    }
    if (repairBeforeSave_ && (!load(false, true) || repairBeforeSave_)) return false;
    // The options are written in place, the earlier ones kept to restore on failure: no copy of the
    // whole theme on the stack under the shutdown's saves (no instrument command runs during a write).
    const auto previous = theme_.plot;
    const auto previousFilters = theme_.filters;
    theme_.plot = options;
    theme_.plot.centerHeldTrigger = false;
    theme_.filters = filters; // Channel > Filter: kept with the view's options.
    if (!write(theme_)) {
        theme_.plot = previous;
        theme_.filters = previousFilters;
        error_ = TextId::MsgCannotSaveDisplayJson;
        return false;
    }
    error_ = TextId::Count;
    return true;
}
#if !defined(OPENOSC_LITE)
bool ThemeStore::useColors(const ThemeColors &colors) {
    if (repairBeforeSave_ && (!load(false, true) || repairBeforeSave_)) return false;
    colors.applyTo(theme_);
    return true;
}
#endif
} // namespace openosc
