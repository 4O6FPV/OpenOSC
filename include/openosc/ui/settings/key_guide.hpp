#pragma once
#include "openosc/i18n/text.hpp"
#include "openosc/instrument/mode.hpp"
#include "openosc/settings/scope_keys.hpp"
#include <cstddef>

namespace openosc::ui {
// Settings > Keys & tips > Key guide (GitHub #201 menu map): what each physical key does on the screen
// of a measurement mode, tapped and held, as its key handlers do it with the saved Scope shortcuts (the
// AUTO profile, the F2 and F4 holds). Row 2k is key k tapped, row 2k + 1 the same key held. The
// shortcut choices' names are also Settings > Keys & tips > Scope shortcuts' options.
class KeyGuide {
public:
    enum class Key : uint8_t { F1, F2, F3, F4, Mode, Menu, Hold, Rel, Auto, Count };
    static constexpr unsigned Rows = 2 * unsigned(Key::Count);
    static void name(unsigned row, char *output, size_t capacity);    // "F2", "F2 hold" (the key as printed).
    static void value(unsigned row, MeasurementMode mode, const ScopeKeys &keys, char *output, size_t capacity);
    static TextId modeName(MeasurementMode mode);                      // The page's header: whose keys.
    static TextId resetName(ScopeKeys::Reset reset);                   // The F2 hold's destinations,
    static TextId shortcutName(ScopeKeys::Shortcut shortcut);          // the F4 hold's.
};
} // namespace openosc::ui
