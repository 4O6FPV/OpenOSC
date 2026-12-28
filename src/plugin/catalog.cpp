#if OPENOSC_PLUGINS
#include "openosc/plugin/catalog.hpp"
#include "openosc/storage/directories.hpp"
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace openosc::plugin {
namespace {
bool listed(const FILINFO &entry) {
    if (entry.fattrib & (AM_DIR | AM_HID | AM_SYS)) return false;
    const size_t length = std::strlen(entry.fname);
    // A leading dot: the companion files some computers write beside each copied one ("._NAME.OPL").
    return length > 4 && entry.fname[0] != '.' && !strcasecmp(entry.fname + length - 4, ".OPL");
}
int order(const char *a, const char *b) {
    const int folded = strcasecmp(a, b);
    return folded ? folded : std::strcmp(a, b);
}
} // namespace

void Catalog::path(const char *name, char (&out)[PathBytes]) {
    std::snprintf(out, sizeof out, "%s/%s", Directory, name); // Listed names fit.
}
void Catalog::begin() {
    close();
    count_ = 0; truncated_ = false; error_ = "";
    state_ = State::Opening;
}
void Catalog::close() {
    if (state_ == State::Listing) f_closedir(&directory_);
    if (state_ != State::Idle) count_ = 0;
    state_ = State::Idle;
}
void Catalog::fail(const char *reason) { close(); count_ = 0; error_ = reason; }
void Catalog::service() {
    if (state_ == State::Idle) return;
    if (state_ == State::Opening) {
        const FRESULT result = f_opendir(&directory_, Directory);
        if (result == FR_OK) { state_ = State::Listing; return; }
        if (result != FR_NO_PATH || storage::ensureDirectory(Directory) != FR_OK)
            return fail(result == FR_NO_PATH ? "Cannot create /openosc/PLUGINS" : "Cannot read /openosc/PLUGINS");
        state_ = State::Idle; // Just made: empty.
        return;
    }
    for (unsigned i = 0; i < SliceEntries; ++i) {
        if (f_readdir(&directory_, &entry_) != FR_OK) return fail("Cannot read /openosc/PLUGINS");
        if (!entry_.fname[0]) { f_closedir(&directory_); state_ = State::Idle; return; }
        if (listed(entry_)) add(entry_.fname);
    }
}
void Catalog::add(const char *name) {
    const size_t length = std::strlen(name);
    if (length >= NameBytes) { truncated_ = true; return; }
    unsigned at = 0;
    while (at < count_ && order(names_[at], name) < 0) ++at;
    if (count_ == Capacity) {
        truncated_ = true;
        if (at == Capacity) return;
        --count_;
    }
    std::memmove(names_ + at + 1, names_ + at, (count_ - at) * NameBytes);
    std::memcpy(names_[at], name, length + 1);
    ++count_;
}
unsigned Catalog::find(const char *name) const {
    unsigned i = 0;
    while (i < count() && std::strcmp(names_[i], name)) ++i;
    return i;
}
} // namespace openosc::plugin
#endif
