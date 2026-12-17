#pragma once
#include "openosc/display/display.hpp"
#include "openosc/storage/fat/checker.hpp"
#include "openosc/storage/volume_guard.hpp"

namespace openosc {
class FatCheckOperation final : private fat::Observer {
public:
    FatCheckOperation(BlockDevice& disk, Display& screen);
    bool inspectForStartup(bool recover = true);
    bool inspect();
    void finishInspection();
    bool repair();
    bool restoreMirror(); // Checker::restoreMirror, against the report the user confirmed.
    bool reconcile();
    const fat::Report& report() const { return checker_.report(); }
    const char* error() const {
        return checker_.error() ? checker_.error() : disk_.error() ? disk_.error() : "DISK REMAINS READ ONLY";
    }
private:
    BlockDevice& disk_;
    VolumeGuard guard_;
    bool startup_ = false;
    void checkpoint() override;
    void progress(const char* phase, uint32_t done, uint32_t total) override;
    fat::Checker& checker_;
    Display& screen_;
    uint32_t fingerprint_ = 0, lastDraw_ = 0;
};
}
