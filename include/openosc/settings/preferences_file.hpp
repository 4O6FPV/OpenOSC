#pragma once
#include "openosc/generator/awg_filename.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/settings/preferences.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/storage/filesystem.hpp"

namespace openosc {
// The settings: only /openosc/SETTINGS/settings.json, written atomically by JsonFiles::write (verified
// temporary, the replaced file kept as settings.previous.json). No raw flash area: the SPI flash holds
// one FAT superfloppy and nothing outside its files.
class PreferencesFile {
public:
    explicit PreferencesFile(Filesystem& fs) : fs_(fs) {}
    // The JSON; when it is missing or invalid (archived as settings.bad.NNNN.json), the valid previous
    // copy, else the defaults, written as the new JSON. A read error keeps the defaults and writes nothing.
    // Reloading settings while a waveform is in RAM never relabels it or binds a CSV to a host upload.
    bool load(bool keepAwg = false);
    bool save(const Preferences& values, bool forgetAwg = false); // False only when the JSON was not written.
    const char *awgFile() const { return awgFile_.get(); }
    void awgFile(const char *name) { awgFile_.set(name); }
    const Preferences& values() const { return values_; }
    // The last failure in the language in force when it is read (nullptr: none): a message kept on
    // screen follows a language switch.
    const char* error() const { return error_ == TextId::Count ? nullptr : tr(error_); }
    bool repaired() const { return repaired_; } // An invalid JSON was archived.
    bool restored() const { return restored_; } // The values came from a previous or backup copy.
#if defined(OPENOSC_LITE)
    // LITE has its own file and copy: installing either firmware leaves the other one's settings as they
    // were. The temporary, previous and archived names follow from these (JsonFiles).
    static constexpr const char *Path = "/openosc/SETTINGS/settings-lite.json", *Copy = "/openosc/SETCOPY/settings-lite.json";
#endif
private:
#if !defined(OPENOSC_LITE)
    static constexpr const char* Path = storage::Layout::SettingsFile;
#endif
    bool readValid(const char* path, Preferences& output, bool& storageError, generator::AwgFilename *file = nullptr) const;
    void backup();
    Filesystem& fs_;
    Preferences values_;
    generator::AwgFilename awgFile_;
    TextId error_ = TextId::Count;
    bool repaired_ = false, restored_ = false;
};
}
