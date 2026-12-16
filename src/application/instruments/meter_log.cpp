#include "openosc/application/controller.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/ui/editors/confirmation.hpp"
#include <cstdio>
#include <cstring>
#include <new>

// DMM session logging in the controller (GitHub #144, docs/DMM_SESSION_LOGGING.md): Measurement >
// Session log (the settings, start/stop), the end of a session said once, and the saved sessions'
// list and trend. The session itself is DataAccess's (DmmSessionRecorder); this only asks for it.
namespace openosc {
namespace {
uint32_t sessionNumber(const char *path) { // The recorder's SESnnnnn.CSV: its number (0: none).
    const char *name = path ? std::strrchr(path, '/') : nullptr;
    uint32_t number = 0;
    bool temporary = false;
    return name && dmm::SessionCatalog::parseName(name + 1, number, temporary) ? number : 0;
}
} // namespace
ui::MeterLogProperties ApplicationController::meterLogProperties() const {
    const auto &session = data_.meterSession();
    ui::MeterLogProperties::State state;
    state.recording = session.recording();
    state.committing = session.active() && !session.recording();
    state.elapsedS = uint32_t((state.recording ? session.log().elapsedUs(data_.nowUs()) : session.log().summary().elapsedUs) / 1000000);
    return ui::MeterLogProperties(prefs_.meter.log, state);
}
void ApplicationController::openMeterLog(unsigned row) {
    sessionsFromLogging_ = false;
    logEditor_ = meterLogProperties();
    openPanel(Panel::MeterLog, logEditor_, row);
}
// Each committed field is saved at once; a running session keeps what it started with (the panel says).
void ApplicationController::meterLogKeys(uint32_t keys, uint32_t now) {
    if (!keys) return;
    using Outcome = ui::PropertyNavigator::Outcome;
    const auto outcome = navigator_.keys(keys, logEditor_);
    if (outcome == Outcome::Back) {
        openMeterMenu(ui::MeterMenu::Page::Logging, ui::MeterProperties::SessionLog);
        return;
    }
    if (outcome == Outcome::Open && navigator_.row() == ui::MeterLogProperties::Sessions) { openSessions(now); return; }
    if (outcome == Outcome::Activate) meterLogAction(now);
    if (outcome == Outcome::Changed) applyMeterLog(logEditor_.settings(), now);
    if (outcome == Outcome::Changed || outcome == Outcome::Activate) logEditor_ = meterLogProperties();
    view_.properties(logEditor_, navigator_);
}
// What the next session records (Session log's keys, SYST:DMM:CONT LOG...): valid settings saved; a plan
// too long for one file is said (and refused at start).
void ApplicationController::applyMeterLog(const dmm::LogSettings &next, uint32_t now) {
    if (next.valid() && next != prefs_.meter.log) { prefs_.meter.log = next; changed(now); }
    if (!prefs_.meter.log.fits()) view_.notify(Tooltip::Usage, tr(TextId::MsgTooManyRowsLongerIntervalOrShorter), now);
}
void ApplicationController::meterLogAction(uint32_t now) {
    auto &session = data_.meterSession();
    if (session.recording()) {
        data_.stopMeterSession();
        view_.notify(Tooltip::Progress, tr(TextId::MsgSavingSession), now);
        return;
    }
    if (session.active()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgTheLastSessionIsStillBeingSaved), now); return; }
    if (!prefs_.meter.log.fits()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgTooManyRowsLongerIntervalOrShorter), now); return; }
    if (!data_.startMeterSession(prefs_.meter.log)) {
        const auto status = session.status();
        view_.notify(Tooltip::Critical, status == DataStatus::NoData ? tr(TextId::MsgSessionNeedsADmmReadingFirst)
                                       : status == DataStatus::NoSpace ? tr(TextId::MsgNotEnoughFreeSpaceForThisSession)
                                       : tr(TextId::MsgCannotStartTheSession), now);
        return;
    }
    sessionWatched_ = true;
    const char *name = std::strrchr(session.path(), '/');
    char text[96];
    i18n::format<TextId::SessionRecording>(text, sizeof text, name ? name + 1 : session.path());
    view_.notify(Tooltip::Done, text, now);
}
// Once a pass: a session that ended (its stop, its duration, the size limit, leaving the DMM) is said
// with its file; the open panel's clock each second; the browser's slice of reading, and the browser
// itself goes once its list is no longer in front (MODE, Remote, a shutdown, any other path).
void ApplicationController::serviceMeterLog(uint32_t now) {
    if (auto *released = data_.meter().releasedTrend()) lv_free(released); // The trend's kept window, after a reset.
    auto &session = data_.meterSession();
    if (session.active()) sessionWatched_ = true;
    else if (sessionWatched_) {
        sessionWatched_ = false;
        if (uiReady_) {
            const char *name = std::strrchr(session.path(), '/');
            char text[128];
            if (session.status() != DataStatus::Ok)
                i18n::format<TextId::SessionFailed>(text, sizeof text, tr(session.status() == DataStatus::NoSpace ? TextId::SessionStorageFull : TextId::SessionStorageError));
            else if (session.end() == dmm::LogEnd::StorageFull) i18n::format<TextId::SessionFullSaved>(text, sizeof text, name ? name + 1 : "");
            else i18n::format<TextId::SessionSaved>(text, sizeof text, name ? name + 1 : "");
            view_.notify(session.status() == DataStatus::Ok ? Tooltip::Done : Tooltip::Critical, text, now);
        }
        if (panel_ == Panel::MeterLog) { logEditor_ = meterLogProperties(); view_.properties(logEditor_, navigator_); }
        refreshMeterPanel();
        if (sessions_ && panel_ == Panel::Sessions && !sessions_->csv() && !sessions_->viewing() && !logsClearing()) {
            sessions_->refresh(0);
            showSessions();
        }
    }
    if (panel_ == Panel::MeterLog && session.active() && navigator_.mode() == ui::PropertyNavigator::Mode::Browse &&
        uint32_t(now - logShownAt_) >= 1000) {
        logShownAt_ = now;
        logEditor_ = meterLogProperties();
        view_.properties(logEditor_, navigator_);
    }
    // Measurement's Logging row: REC and the session's clock each second.
    if (panel_ == Panel::Meter && meterMenu_.page() == ui::MeterMenu::Page::Root && session.recording() &&
        navigator_.mode() == ui::PropertyNavigator::Mode::Browse && uint32_t(now - logShownAt_) >= 1000) {
        logShownAt_ = now;
        refreshMeterPanel();
    }
    if (!sessions_) return;
    if (panel_ == Panel::Confirmation && (confirmationSessions_ || confirmationHandler_ == &ApplicationController::clearLogs)) return;
    if (panel_ != Panel::Sessions) { closeSessions(false); return; }
    if (logsClearing()) { serviceClearLogs(now); return; }
    if (sessions_->service() && sessions_->viewing() && uiReady_) {
        if (sessions_->csv()) showSessions();
        else view_.sessionTrend(sessions_->name(), sessions_->view(), sessions_->trend());
    }
}
bool ApplicationController::prepareSessions(dmm::LogFileKind kind, uint32_t now) {
    if (sessions_ && sessions_->catalog().kind() != kind) closeSessions(false);
    if (!sessions_) {
        void *memory = lv_malloc(sizeof(SessionBrowser));
        if (!memory) { view_.notify(Tooltip::Critical, tr(TextId::MsgNotEnoughMemoryForTheSessionList), now); return false; }
        sessions_ = new (memory) SessionBrowser(fs_, kind);
    }
    sessions_->close();
    return sessions_->refresh(sessionNumber(data_.meterSession().active() ? data_.meterSession().path() : nullptr));
}
void ApplicationController::openSessions(uint32_t now, dmm::LogFileKind kind) {
    if (!prepareSessions(kind, now)) {
        if (!sessions_) return;
        if (sessions_->catalog().error()) view_.notify(Tooltip::Critical, sessions_->catalog().error(), now);
    }
    panel_ = Panel::Sessions;
    showSessions();
}
void ApplicationController::closeSessions(bool toPanel) {
    const bool csv = sessions_ && sessions_->csv();
    if (sessions_) {
        if (uiReady_) view_.sessionsClosed(); // Its LVGL object goes before the view it draws from.
        sessions_->~SessionBrowser(); // Closes its file.
        lv_free(sessions_);
        sessions_ = nullptr;
    }
    confirmationSessions_ = false;
    const bool logging = sessionsFromLogging_, settings = sessionsFromSettings_;
    sessionsFromLogging_ = sessionsFromSettings_ = false;
    if (!toPanel) return;
    if (settings) returnToSettings();
    else if (logging) openMeterMenu(ui::MeterMenu::Page::Logging, csv ? ui::MeterMenu::CsvFiles : ui::MeterMenu::SavedSessions);
    else openMeterLog(ui::MeterLogProperties::Sessions);
}
void ApplicationController::showSessions() {
    if (!sessions_ || !uiReady_) return;
    if (sessions_->csv()) view_.sessions(sessions_->list(), sessions_->viewing() ? sessions_->name() : tr(TextId::LogCsvFiles));
    else if (sessions_->viewing()) view_.sessionTrend(sessions_->name(), sessions_->view(), sessions_->trend(), true);
    else view_.sessions(sessions_->list());
}
// The list: Up/Down select, MENU, Right or F1 open, F2 clear, F3 delete, F4 back. The trend:
// Left/Right the cursor (a held key eight columns a step; past an edge the view pans), Up/F1 zoom in,
// Down/F2 out, F3 the whole session, F4 the list. MODE leaves for the next instrument (onKeys).
void ApplicationController::sessionKeys(const KeyEvents &events, uint32_t keys, uint32_t now) {
    if (!keys || !sessions_) return;
    auto &browser = *sessions_;
    if (logsClearing()) {
        if (keys & Keypad::F4) serviceClearLogs(now, true);
        return;
    }
    if (!browser.viewing()) {
        if (keys & Keypad::F4) { closeSessions(true); return; }
        if ((keys & Keypad::F2) && browser.catalog().saved()) { confirmClearLogs(browser.catalog().kind(), now); return; }
        if ((keys & Keypad::F3) && browser.catalog().current()) {
            confirmOperation(ui::Confirmation(browser.catalog().current()->name, tr(TextId::MsgDelete)), &ApplicationController::deleteSession);
            return;
        }
        if (keys & (Keypad::Up | Keypad::Down)) {
            if (!browser.catalog().move(keys & Keypad::Down ? 1 : -1) && browser.catalog().error())
                view_.notify(Tooltip::Critical, browser.catalog().error(), now);
            showSessions();
            return;
        }
        if ((keys & (Keypad::Menu | Keypad::Right | Keypad::F1)) && browser.catalog().current()) {
            if (!browser.open()) view_.notify(Tooltip::Critical, browser.error() ? browser.error() : tr(TextId::MsgCannotOpenSession), now);
            showSessions();
        }
        return;
    }
    if (keys & Keypad::F4) { // The list again, as it is now (a session may have ended meanwhile).
        view_.sessionsClosed(); browser.close();
        browser.refresh(sessionNumber(data_.meterSession().active() ? data_.meterSession().path() : nullptr));
        showSessions();
        return;
    }
    if (browser.csv()) {
        const int page = dmm::CsvReadings::PageSize * (events.repeat & (Keypad::Left | Keypad::Right) ? 10 : 1);
        const int delta = keys & Keypad::F3 ? (browser.atLastReading() ? -INT32_MAX : INT32_MAX) :
                          keys & (Keypad::Left | Keypad::F1) ? -page : keys & (Keypad::Right | Keypad::F2) ? page :
                          keys & Keypad::Up ? -1 : keys & Keypad::Down ? 1 : 0;
        if (delta && browser.moveReading(delta) && !browser.busy()) showSessions();
        return;
    }
    bool changed = false;
    if (keys & (Keypad::Left | Keypad::Right)) {
        const int step = (events.repeat & (Keypad::Left | Keypad::Right)) ? 8 : 1;
        changed |= browser.cursor(keys & Keypad::Right ? step : -step);
    }
    if (keys & (Keypad::Up | Keypad::F1)) changed |= browser.zoom(1);
    if (keys & (Keypad::Down | Keypad::F2)) changed |= browser.zoom(-1);
    if (keys & Keypad::F3) changed |= browser.fit();
    if (changed) view_.sessionTrend(browser.name(), browser.view(), browser.trend());
}
void ApplicationController::deleteSession(uint32_t now) {
    confirmationHandler_ = nullptr;
    confirmationSessions_ = false;
    panel_ = Panel::Sessions;
    if (sessions_ && !sessions_->catalog().eraseSelected())
        view_.notify(Tooltip::Critical, sessions_->catalog().error() ? sessions_->catalog().error() : tr(TextId::LogDeleteFailed), now);
    showSessions();
}
bool ApplicationController::logWriterActive(dmm::LogFileKind kind) {
    return kind == dmm::LogFileKind::Csv ? data_.meterLogger().active() : data_.meterSession().active();
}
void ApplicationController::confirmClearLogs(dmm::LogFileKind kind, uint32_t now) {
    if (logWriterActive(kind)) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishActiveOperationsFirst), now);
        return;
    }
    const bool settings = state_.settingsOpen;
    if (settings && !prepareSessions(kind, now)) {
        if (sessions_) {
            view_.notify(Tooltip::Critical, sessions_->catalog().error(), now);
            closeSessions(false);
        }
        return;
    }
    const auto &files = sessions_->catalog();
    if (!files.saved()) {
        view_.notify(Tooltip::Unavailable, tr(files.csv() ? TextId::MsgNoCsvFiles : TextId::MsgNoDmmSessions), now);
        if (settings) closeSessions(false);
        return;
    }
    sessionsFromSettings_ = settings;
    i18n::format<TextId::LogDeleteNotice>(confirmationText_, sizeof confirmationText_, i18n::Integer(long(files.saved())),
                                          files.csv() ? "DMM#####.CSV" : "SES#####.CSV");
    confirmOperation(ui::Confirmation(tr(files.csv() ? TextId::LogCsvFiles : TextId::LogSavedSessions),
                                      tr(TextId::LogDeleteAll), confirmationText_), &ApplicationController::clearLogs);
}
void ApplicationController::clearLogs(uint32_t now) {
    auto &files = sessions_->catalog();
    if (logWriterActive(files.kind()) || !files.beginClear()) {
        view_.notify(Tooltip::Unavailable, files.error() ? files.error() : tr(TextId::MsgFinishActiveOperationsFirst), now);
        leaveConfirmation(now);
        return;
    }
    confirmationHandler_ = nullptr;
    confirmationSessions_ = false;
    panel_ = Panel::Sessions;
    showSessions();
}
void ApplicationController::serviceClearLogs(uint32_t now, bool stop) {
    auto &files = sessions_->catalog();
    const unsigned previous = files.erased(), total = files.saved();
    const bool busy = logWriterActive(files.kind());
    if (stop || busy) files.cancelClear();
    const bool ok = files.clearStep();
    if (files.clearing() && files.erased() == previous) return;
    const char *error = busy ? tr(TextId::MsgFinishActiveOperationsFirst) : ok ? nullptr : files.error();
    char text[80];
    i18n::format<TextId::LogDeleted>(text, sizeof text, i18n::Integer(long(files.erased())), i18n::Integer(long(total)));
    const bool done = !files.clearing();
    if (done) {
        if (!sessions_->refresh(sessionNumber(data_.meterSession().active() ? data_.meterSession().path() : nullptr)) && !error)
            error = files.error();
        showSessions();
    }
    view_.notify(error ? Tooltip::Critical : stop ? Tooltip::Advisory : done ? Tooltip::Done : Tooltip::Progress,
                 error ? error : text, now);
}
ui::SoftKeys ApplicationController::sessionSoftKeys() const {
    ui::SoftKeys keys;
    keys.keys[3] = {TextId::Back, "", true};
    if (!sessions_) return keys;
    if (logsClearing()) { keys.keys[3] = {TextId::MsgStop, "", true}; return keys; }
    if (!sessions_->viewing()) {
        if (sessions_->catalog().count()) {
            keys.keys[0] = {TextId::MsgOpen, "MENU", true};
            keys.keys[1] = {TextId::MsgDelete, TextId::MsgAll, sessions_->catalog().saved() != 0};
            keys.keys[2] = {TextId::MsgDelete, "", true};
        }
        return keys;
    }
    if (sessions_->csv()) {
        const auto &scan = sessions_->scan();
        const auto &rows = scan.readings();
        keys.keys[0] = {TextId::KeyPreviousPage, "", !scan.busy() && rows.first > 0};
        keys.keys[1] = {TextId::KeyNextPage, "", !scan.busy() && rows.first + rows.visible < scan.records()};
        keys.keys[2] = {TextId::MsgJump, sessions_->atLastReading() ? "|<" : ">|", !scan.busy() && scan.records() > 1};
        return keys;
    }
    keys.keys[0] = {TextId::MsgZoom, TextId::MsgIn, true};
    keys.keys[1] = {TextId::MsgZoom, TextId::MsgOut, true};
    keys.keys[2] = {TextId::MsgFit, TextId::MsgAll, true};
    keys.keys[3] = {TextId::Back, TextId::MsgList, true};
    return keys;
}
} // namespace openosc
