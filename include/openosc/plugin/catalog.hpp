#pragma once
#include "ff.h"
#include <cstddef>
#include <cstdint>

namespace openosc::plugin {
// The *.OPL files of /openosc/PLUGINS by name, read a few entries a call. The names alone: a file is
// opened when it is selected (PackageFile). The directory is made when it is missing, as the AWG one.
class Catalog {
public:
    static constexpr const char *Directory = "/openosc/PLUGINS";
    static constexpr unsigned Capacity = 32, NameBytes = 64;
    static constexpr unsigned SliceEntries = 8; // Of the directory, plugins or not.
    Catalog() = default;
    ~Catalog() { close(); }
    Catalog(const Catalog &) = delete;
    Catalog &operator=(const Catalog &) = delete;
    void begin();   // Forgets the list. service() reads it.
    void service(); // While reading().
    void close();   // A reading under way ends with an empty list.
    bool reading() const { return state_ != State::Idle; }
    unsigned count() const { return reading() ? 0 : count_; }
    bool truncated() const { return truncated_; } // Names over NameBytes, or more files: the first by name stay.
    const char *name(unsigned index) const { return index < count() ? names_[index] : ""; }
    unsigned find(const char *name) const; // count(): none.
    const char *error() const { return error_; }
    // A name of the list as a path; false when it does not fit.
    static constexpr size_t PathBytes = sizeof "/openosc/PLUGINS/" - 1 + NameBytes;
    static void path(const char *name, char (&out)[PathBytes]);

private:
    enum class State : uint8_t { Idle, Opening, Listing };
    void add(const char *name);
    void fail(const char *reason);
    char names_[Capacity][NameBytes];
    DIR directory_{};
    FILINFO entry_{};
    const char *error_ = "";
    unsigned count_ = 0;
    State state_ = State::Idle;
    bool truncated_ = false;
};
} // namespace openosc::plugin
