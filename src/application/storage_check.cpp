#include "openosc/application/storage_check.hpp"
#include "openosc/acquisition/arena.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/platform/watchdog.hpp"
#include "openosc/storage/volume_guard.hpp"
#include <new>

namespace openosc {
namespace {
struct Check final : fat::Observer {
    explicit Check(BlockDevice& disk) : guard(disk, *this, workspace) {}
    void checkpoint() override { Watchdog::progress(); Board::service(); }
    void progress(const char*, uint32_t, uint32_t) override { checkpoint(); }
    VolumeGuard::Workspace workspace;
    VolumeGuard guard;
};
}

bool checkApplicationStorage(BlockDevice& disk, bool startup) {
    // Reuse one idle acquisition bank. The allocation bitmap never lives on the stack.
    static_assert(sizeof(Check) <= scope::AcquisitionArena::BankBytes);
    auto* check = new (scope::AcquisitionArena::bank(1)) Check(disk);
    // Read usable settings, calibration and fonts in quarantine. Do not traverse
    // unreadable volumes or invalid chains through FatFs.
    const bool ready = check->guard.verify(startup, !startup) || (startup && check->guard.readable());
    check->~Check();
    return ready;
}
} // namespace openosc
