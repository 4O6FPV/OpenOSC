#pragma once
#include "openosc/i18n/text.hpp"
#include "openosc/settings/theme.hpp"
#include "openosc/settings/theme_colors.hpp"
#include "openosc/storage/filesystem.hpp"

namespace openosc {
class ThemeStore {
public:
    explicit ThemeStore(Filesystem& fs) : fs_(fs) {}
    bool reload() { return load(true, true); }
    // Built-in appearance still uses the saved plot settings. Read the theme without touching files
    // or its visual resources. Repair, if needed, before the next explicit plot save.
    void loadBuiltin() { load(false, false); }
    bool savePlot(const plot::Options& options, const plot::ChannelFilters& filters);
#if !defined(OPENOSC_LITE)
    // Settings > Display > Appearance > Theme: the colours of the theme kept, written by the next
    // savePlot(). A theme read without repair is repaired first: that reads the file again.
    bool useColors(const ThemeColors& colors);
#endif
    const Theme& theme() const { return theme_; }
    // The last failure in the language in force when it is read (nullptr: none): a message kept on
    // screen follows a language switch.
    const char* error() const {
#if defined(OPENOSC_LITE)
        // display-lite.json contains settings only. Use the existing localized settings errors.
        if (error_ == TextId::MsgCannotReadThemeJson) return tr(TextId::MsgCannotReadSettingsJson);
        if (error_ == TextId::MsgCannotPreserveInvalidTheme) return tr(TextId::MsgCannotPreserveInvalidSettings);
        if (error_ == TextId::MsgThemeRestoredCannotWriteThemeJson || error_ == TextId::MsgCannotCreateDefaultThemeJson)
            return tr(TextId::MsgCannotSaveDisplayJson);
#endif
        return error_ == TextId::Count ? nullptr : tr(error_);
    }
    bool repaired() const { return repaired_; } // An invalid theme file was archived.
    bool restored() const { return restored_; } // The theme came from theme.previous.json.
private:
#if defined(OPENOSC_LITE)
    // The Scope's plot settings alone, over the built-in theme. In SETTINGS: the full firmware lists every
    // JSON file of /openosc/UI as a theme (ThemeCatalog), and its theme.json stays as it was.
    static constexpr const char *Path = "/openosc/SETTINGS/display-lite.json";
#else
    enum class ResourceState { Valid, Invalid, StorageError };
    ResourceState resources(const Theme& theme);
#endif
    Filesystem& fs_;
    Theme theme_ = Theme::defaults();
    TextId error_ = TextId::Count;
    bool repaired_ = false, restored_ = false;
    bool repairBeforeSave_ = false;
    bool load(bool visualResources, bool repair);
    bool write(const Theme& theme); // theme.json through JsonFiles::write.
};
}
