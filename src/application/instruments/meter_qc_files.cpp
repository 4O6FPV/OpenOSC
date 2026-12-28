#include "openosc/application/controller.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/ui/editors/confirmation.hpp"
#include <cstdio>
#include <new>

// The saved QC logs (QC check > Log files), made by Nikonist: the files' list, one file's checks, delete
// one or all. The browser is allocated from the LVGL heap while the panel is open (serviceMeterQc frees it).
namespace openosc {
void ApplicationController::openQcFiles(uint32_t now) {
    if (!qcFiles_) {
        void *memory = lv_malloc(sizeof(QcFileBrowser));
        if (!memory) { view_.notify(Tooltip::Critical, tr(TextId::MsgNotEnoughMemoryForTheSessionList), now); return; }
        qcFiles_ = new (memory) QcFileBrowser(prefs_.meter.temperature.fahrenheit);
    }
    if (!qcFiles_->refresh() && qcFiles_->error()) view_.notify(Tooltip::Critical, qcFiles_->error(), now);
    panel_ = Panel::QcFiles;
    showQcFiles();
}
void ApplicationController::closeQcFiles(bool toPanel) {
    if (qcFiles_) {
        qcFiles_->~QcFileBrowser(); // Closes its file.
        lv_free(qcFiles_);
        qcFiles_ = nullptr;
    }
    confirmationQcFiles_ = false;
    if (toPanel) openMeterQc(qcFromHold_, qcEditor_.index(ui::MeterQcProperties::Row::Files));
}
void ApplicationController::showQcFiles() {
    if (!qcFiles_ || !uiReady_) return;
    view_.sessions(qcFiles_->list(), qcFiles_->viewing() ? qcFiles_->name() : tr(TextId::QcFilesTitle));
}
void ApplicationController::qcFilesKeys(const KeyEvents &events, uint32_t keys, uint32_t now) {
    if (!keys || !qcFiles_) return;
    auto &files = *qcFiles_;
    if (!files.viewing()) {
        if (keys & Keypad::F4) { closeQcFiles(true); return; }
        if ((keys & Keypad::F2) && files.count()) {
            confirmOperation(ui::Confirmation(tr(TextId::QcFilesTitle), tr(TextId::LogDeleteAll)), &ApplicationController::clearQcFiles);
            return;
        }
        if ((keys & Keypad::F3) && files.count()) {
            confirmOperation(ui::Confirmation(files.selectedName(), tr(TextId::MsgDelete)), &ApplicationController::deleteQcFile);
            return;
        }
        if (keys & (Keypad::Up | Keypad::Down)) { files.move(keys & Keypad::Down ? 1 : -1); showQcFiles(); return; }
        if ((keys & Keypad::F1) && files.count()) { openQcFileStatistics(now); return; } // The selected log's statistics.
        if ((keys & (Keypad::Menu | Keypad::Right)) && files.count()) {
            if (!files.open()) view_.notify(Tooltip::Critical, files.error() ? files.error() : tr(TextId::MsgCannotOpenSession), now);
            showQcFiles();
        }
        return;
    }
    if (keys & Keypad::F4) { // The list again.
        files.close();
        files.refresh();
        showQcFiles();
        return;
    }
    const int page = QcFileBrowser::Rows * (events.repeat & (Keypad::Left | Keypad::Right) ? 10 : 1);
    const int delta = keys & Keypad::F3 ? (files.atLastCheck() ? -INT32_MAX : INT32_MAX) :
                      keys & (Keypad::Left | Keypad::F1) ? -page : keys & (Keypad::Right | Keypad::F2) ? page :
                      keys & Keypad::Up ? -1 : keys & Keypad::Down ? 1 : 0;
    if (delta && files.moveCheck(delta)) {
        if (files.error()) view_.notify(Tooltip::Critical, files.error(), now);
        showQcFiles();
    }
}
void ApplicationController::eraseQcFiles(uint32_t now, bool all) {
    if (qcFiles_) {
        const bool writable = fs_.mounted() && !fs_.readOnly();
        const bool erased = writable && (all ? qcFiles_->eraseAll() > 0 : qcFiles_->eraseSelected());
        const char *error = writable ? qcFiles_->error() : nullptr;
        if (error || (all ? qcFiles_->count() != 0 : !erased))
            view_.notify(Tooltip::Critical, error ? error : tr(TextId::LogDeleteFailed), now);
        else if (all && erased) view_.notify(Tooltip::Done, tr(TextId::MsgQcFilesCleared), now);
    }
    leaveConfirmation(now);
}
ui::SoftKeys ApplicationController::qcFilesSoftKeys() const {
    ui::SoftKeys keys;
    keys.keys[3] = {TextId::Back, "", true};
    if (!qcFiles_) return keys;
    if (!qcFiles_->viewing()) {
        if (qcFiles_->count()) {
            keys.keys[0] = {TextId::QcStatistics, "", true}; // MENU opens the log.
            keys.keys[1] = {TextId::MsgDelete, TextId::MsgAll, true};
            keys.keys[2] = {TextId::MsgDelete, "", true};
        }
        return keys;
    }
    keys.keys[0] = {TextId::KeyPreviousPage, "", qcFiles_->firstCheck() > 0};
    keys.keys[1] = {TextId::KeyNextPage, "", qcFiles_->firstCheck() + qcFiles_->pageChecks() < qcFiles_->checks()};
    keys.keys[2] = {TextId::MsgJump, qcFiles_->atLastCheck() ? "|<" : ">|", qcFiles_->checks() > 1};
    return keys;
}
} // namespace openosc
