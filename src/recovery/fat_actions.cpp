#include "openosc/platform/watchdog.hpp"
#include "openosc/recovery/controller.hpp"
#include "openosc/platform/input.hpp"

namespace openosc {
void RecoveryController::checkFat() {
    Watchdog::expect(LongOperationMs);
    if (!storageReady_) { message("FAT CHECK FAILED", disk_.error() ? disk_.error() : "NOR NOT AVAILABLE"); return; }
    if (!fs_.unmount()) { message("FAT CHECK FAILED", "CANNOT FINISH FATFS WRITES"); return; }
    if (!fatCheck_.inspect()) { message("FAT CHECK FAILED", fatCheck_.error()); return; }
    state_ = State::FatReport;
    views_.fatReport(fatCheck_.report());
}
void RecoveryController::repairFat() {
    const bool done = mirrorRestore_ ? fatCheck_.restoreMirror() : fatCheck_.repair();
    if (!done) { message(mirrorRestore_ ? "FAT COPY RESTORE FAILED" : "FAT REPAIR FAILED", fatCheck_.error()); return; }
    state_ = State::FatReport;
    views_.fatReport(fatCheck_.report());
}
void RecoveryController::fatReportKey(uint32_t key) {
    if (!(key & (Keypad::F4 | Keypad::Menu))) return;
    const auto& report = fatCheck_.report();
    // A restorable mirror is offered on its own; the ordinary repair stays refused until it is done.
    mirrorRestore_ = report.blocked() && report.mirrorRestorable;
    if ((key & Keypad::F4) || (!mirrorRestore_ && (report.blocked() || !report.fixes()))) {
        fatCheck_.finishInspection();
        if (updateFolderError_) prepareUpdateFolder();
        showMain();
        return;
    }
    state_ = State::Confirm;
    yes_ = false;
    drawConfirm();
}
}
