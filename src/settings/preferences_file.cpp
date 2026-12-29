#include "openosc/settings/preferences_file.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/settings/preferences_json.hpp"
#include "openosc/settings/json_workspace.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/json_files.hpp"
#include <cstring>

namespace openosc {
bool PreferencesFile::readValid(const char* path, Preferences& output, bool& storageError, generator::AwgFilename *file) const {
    static_assert(PreferencesJson::MaxBytes + 1 <= JsonWorkspace::TextCapacity);
    JsonWorkspace::Text json; size_t bytes = 0; // Off the stack (JsonWorkspace).
    if (!json || JsonWorkspace::documentHeld()) { storageError = true; return false; } // Busy, not invalid.
    const auto read = JsonFiles::read(path, json.data(), PreferencesJson::MaxBytes + 1, bytes);
    storageError = read == JsonFiles::ReadResult::StorageError;
    return read == JsonFiles::ReadResult::Complete && PreferencesJson::parse(json.data(), bytes, output, file);
}
bool PreferencesFile::load(bool keepAwg) {
    // A busy workspace is unreadable now: nothing changes, nothing is archived or written.
    if (!JsonWorkspace::idle()) { error_ = TextId::MsgCannotReadSettingsJson; repaired_ = restored_ = false; return false; }
    values_ = Preferences{}; error_ = TextId::Count; repaired_ = restored_ = false;
    if (!fs_.mounted()) { error_ = TextId::MsgSettingsDiskIsNotAvailable; return false; }
    bool storageError = false;
    Preferences candidate;
    auto *file = keepAwg ? nullptr : &awgFile_;
    // A valid primary: read only, nothing written (SETCOPY is written by save(), the shutdown's).
    if (readValid(Path, candidate, storageError, file)) { values_ = candidate; return true; }
    if (storageError) { error_ = TextId::MsgCannotReadSettingsJson; return false; }
    FILINFO info{};
    if (!fs_.readOnly() && f_stat(Path, &info) == FR_OK) { // Present but invalid: kept aside, never overwritten.
        if (!JsonFiles::archiveBad(Path)) { error_ = TextId::MsgCannotPreserveInvalidSettings; return false; }
        repaired_ = true;
    }
    // settings.json's previous, then SETCOPY and its previous, then the builds 9-12 copy and its previous.
    // A missing or invalid primary is repaired by the save below (with SETCOPY): the one start-up write.
#if defined(OPENOSC_LITE)
    const char *const files[] = {Path, Copy};
#else
    const char *const files[] = {Path, storage::Layout::SettingsCopy, storage::Layout::SettingsCopyOld};
#endif
    char previous[JsonFiles::PathBytes];
#if defined(OPENOSC_LITE)
    for (unsigned i = 1; i < 4; ++i) {
#else
    for (unsigned i = 1; i < 6; ++i) {
#endif
        const char *const path = !(i & 1) ? files[i / 2] : JsonFiles::previousPath(files[i / 2], previous, sizeof previous) ? previous : nullptr;
        if (!path) continue;
        if (readValid(path, candidate, storageError, file)) { values_ = candidate; restored_ = true; break; }
        if (storageError) { error_ = TextId::MsgCannotReadSettingsJson; return false; }
    }
    if (!restored_ && file) file->set(nullptr);
    return fs_.readOnly() ? restored_ : save(values_);
}
bool PreferencesFile::save(const Preferences& values, bool forgetAwg) {
    error_ = TextId::Count;
    if (fs_.readOnly()) { error_ = TextId::MsgCheckFatRecovery; return false; }
    if (!fs_.mounted() || storage::ensureDirectory(storage::Layout::Settings) != FR_OK) { error_ = TextId::MsgSettingsDiskIsNotAvailable; return false; }
    {
        JsonWorkspace::Text json; // Off the stack (JsonWorkspace); released before backup() takes it.
        const size_t bytes = json ? PreferencesJson::encodeFile(values, json.data(), PreferencesJson::MaxBytes + 1, forgetAwg ? nullptr : awgFile()) : 0;
        if (!bytes || !JsonFiles::write(Path, json.data(), bytes)) { error_ = TextId::MsgCannotSaveSettingsJson; return false; }
    }
    if (forgetAwg) awgFile_.set(nullptr);
    values_ = values;
    Preferences check; bool storageError = false; // The copy only from a file that reads back valid.
    if (readValid(Path, check, storageError)) backup(); // At the save (power-off), not as a boot-time NOR write.
    return true;
}
// After a save whose file reads back valid (the shutdown's, or the start-up repair of a missing or invalid
// primary); written only when it differs. Never on an ordinary load.
void PreferencesFile::backup() {
    JsonWorkspace::Text json;
    const size_t bytes = json ? PreferencesJson::encodeFile(values_, json.data(), PreferencesJson::MaxBytes + 1, awgFile()) : 0;
    if (!bytes) return;
    const auto hash = [&](size_t n) { uint64_t h = 1469598103934665603ULL; for (size_t i = 0; i < n; ++i) h = (h ^ uint8_t(json.data()[i])) * 1099511628211ULL; return h; };
    const uint64_t wanted = hash(bytes);
    size_t stored = 0; // The same encoding byte for byte (padding makes a struct compare unreliable).
#if defined(OPENOSC_LITE)
    const auto read = JsonFiles::read(Copy, json.data(), JsonWorkspace::Text::capacity(), stored);
#else
    const auto read = JsonFiles::read(storage::Layout::SettingsCopy, json.data(), JsonWorkspace::Text::capacity(), stored);
#endif
    if (read == JsonFiles::ReadResult::StorageError) return;
    if (read == JsonFiles::ReadResult::Complete && stored == bytes && hash(stored) == wanted) return;
    if (storage::ensureDirectory(storage::Layout::SettingsCopyDirectory) != FR_OK) return;
#if defined(OPENOSC_LITE)
    if (PreferencesJson::encodeFile(values_, json.data(), PreferencesJson::MaxBytes + 1, awgFile()) == bytes) JsonFiles::write(Copy, json.data(), bytes);
#else
    if (PreferencesJson::encodeFile(values_, json.data(), PreferencesJson::MaxBytes + 1, awgFile()) == bytes) JsonFiles::write(storage::Layout::SettingsCopy, json.data(), bytes);
#endif
}
}
