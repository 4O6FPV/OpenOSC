#include "openosc/platform/watchdog.hpp"
#include "openosc/recovery/fat_check.hpp"
#include "openosc/platform/board.hpp"

namespace openosc {
namespace {
VolumeGuard::Workspace workspace;
}
FatCheckOperation::FatCheckOperation(BlockDevice& disk, Display& screen)
    : disk_(disk), guard_(disk, *this, workspace), checker_(guard_.checker()), screen_(screen) {}

bool FatCheckOperation::inspectForStartup(bool recover) {
    if (!recover && !disk_.readOnly() && !disk_.changed()) return true;
    startup_ = true;
    bool checked = guard_.verify(recover);
    // Only on initial entry, before creating UPDATE or starting USB. Keep the
    // disk protected until a second check has read the actual programmed NOR.
    if (!checked && recover && guard_.readable() && !disk_.journaled() && completeStockFormat(workspace.source))
        checked = guard_.verify(false);
    startup_ = false;
    return checked;
}
bool FatCheckOperation::reconcile() {
    if (disk_.changed() && !guard_.verify(false)) return false;
    if (checker_.reconcileMetadata() && !checker_.error() && !checker_.report().needsExplicitRepair()) return true;
    disk_.protect();
    return false;
}
void FatCheckOperation::checkpoint() {
    Watchdog::progress();
    Board::service();
}
void FatCheckOperation::progress(const char* phase, uint32_t done, uint32_t total) {
    checkpoint();
    if (startup_) return; // Leave the menu visible during the startup scan.
    if (done != total && Board::milliseconds() - lastDraw_ < 80) return;
    lastDraw_ = Board::milliseconds();
    screen_.progress(phase, done, total);
}
bool FatCheckOperation::inspect() {
    screen_.clear();
    screen_.text(8, 10, "CHECK FAT (READ ONLY)", Display::Cyan);
    bool success = checker_.check();
    if (!success || checker_.report().needsExplicitRepair()) disk_.protect();
    fingerprint_ = checker_.report().fingerprint;
    return success;
}
void FatCheckOperation::finishInspection() {
    // The explicit read-only report is closed. A healthy full check can release
    // quarantine after a transient I/O error, timeout or an earlier Recovery fault.
    if (disk_.readOnly() && !checker_.report().needsExplicitRepair() && !checker_.error())
        guard_.verify(true, false);
}
bool FatCheckOperation::repair() {
    screen_.clear();
    screen_.text(8, 10, "REPAIR FAT", Display::Cyan);
    bool retry;
    if (!guard_.retryRoot(fingerprint_, retry)) return false;
    if (retry) { fingerprint_ = checker_.report().fingerprint; return true; }
    disk_.readOnly_ = false; // Explicit confirmation, USB stopped, fingerprint checked again by repair().
    const bool done = checker_.repair(fingerprint_);
    disk_.protect();
    return done && guard_.verify(false, false);
}
bool FatCheckOperation::restoreMirror() {
    screen_.clear();
    screen_.text(8, 10, "RESTORE FAT COPY", Display::Cyan);
    disk_.readOnly_ = false;
    const bool restored = checker_.restoreMirror(fingerprint_);
    disk_.protect();
    // The report now shown is the restored volume's: a repair of what remains confirms that one.
    if (restored) {
        fingerprint_ = checker_.report().fingerprint;
        if (!checker_.report().needsExplicitRepair()) return guard_.verify(false, false);
    }
    return restored;
}
}
