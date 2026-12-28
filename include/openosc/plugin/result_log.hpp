#pragma once
#include <cstdint>

namespace openosc::plugin {
class Session;

// One file per boot, shared by the plugins the user has armed. The module never supplies a path.
class ResultLog {
public:
    bool append(const Session &session, uint32_t now);

private:
    bool write(const char *row, unsigned length, uint32_t now);
    char path_[36]{};
    uint32_t bytes_ = 0;
};
} // namespace openosc::plugin
