#include "openosc/application/controller.hpp"
#if OPENOSC_PLUGINS
#include "openosc/plugin/extension.hpp"
#include "openosc/plugin/session.hpp"
#endif
#include "openosc/i18n/text.hpp"
#include "openosc/measurement/meter_function.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/ui/format/qc_text.hpp"
#include "openosc/data/decimal.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#if defined(__arm__) && OPENOSC_BOARD == 703
#include "openosc/companion/link.hpp"
#include <iterator>
#endif

// DMM QC check (docs/DMM_QC_CHECK.md), made by Nikonist: a hold of a mode key turns the check on for that
// mode and opens its parameters; the verdict is on the DMM screen (a band over the bar's place, the
// digits' colour), a beep once a part has settled. The settings live in their own small file,
// /openosc/SETTINGS/qc.json, saved a moment after the last change. Every settled check is appended to
// /openosc/LOGS/QCWORK.TMP, which leaving QC renames to the next QCnnnnn.CSV.
namespace openosc {
namespace {
constexpr const char *WorkPath = "/openosc/LOGS/QCWORK.TMP";
constexpr uint32_t SaveDelayMs = 1000, MaximumLogRows = QcFileBrowser::MaxViewRows - 1; // Saved before a file gets too long to browse.
#if defined(__arm__) && OPENOSC_BOARD == 703
using Note = companion::BuzzerNote;
// Written for Beeper::DefaultHz, played at Settings > Wireless Module > Beeper's pitch (FAIL as far below).
constexpr Note PassNotes[] = {{2700, 120}};
constexpr Note FailNotes[] = {{1400, 300}, {0, 80}, {1400, 300}};
template <size_t N> void beep(companion::Link &link, const Note (&notes)[N]) {
    Note out[N];
    for (size_t i = 0; i < N; ++i) out[i] = link.scaled(notes[i]);
    link.playBuzzer(out, N, true);
}
#endif
} // namespace

// The function whose limits apply: a current clamp's readings are checked as DC or AC current.
dmm::Function ApplicationController::qcFunction() const {
    const auto &meter = data_.meter();
    return meter.latest().sequence ? meter.reported(meter.recorded()) : dmm::Function::Unknown;
}
ui::MeterQcProperties ApplicationController::meterQc() const {
    return ui::MeterQcProperties(qc_, prefs_.meter.temperature.fahrenheit, prefs_.meter.temperature.sensor).counts(qcPasses_, qcFails_).tonesSilent(diodeTonesSilent());
}
void ApplicationController::openMeterQc(bool fromHold, unsigned row) {
    if (!qc_.enabled) selectQcProfile(qcFunction());
    qcFromHold_ = fromHold;
    qcEditor_ = meterQc();
    qcEditor_.focus(row);
    openPanel(Panel::MeterQc, qcEditor_, row);
}
// The live reading of the function the check is on, for the fields taken from the probes.
bool ApplicationController::qcLive(double &si) const {
    const auto &meter = data_.meter();
    const auto &reading = meter.live();
    if (meter.held() || meterRestorePending() || meterSelecting() != dmm::Function::Unknown ||
        !dmm::QcSettings::supported(qc_.function) || qcFunction() != qc_.function ||
        dmm::Functions::reported(reading) != qc_.function || !reading.primary.valid() ||
        meter.status(data_.nowUs(), 2000000) != DataStatus::Ok) return false;
    si = reading.primary.si;
    return true;
}
// F1-F4 held one second on the DMM screen: the check on (its parameters open) for the mode in use, or off
// when it is already on there. The key must be the one of that mode.
bool ApplicationController::meterQcHold(uint32_t holds, uint32_t now) {
    holds &= Keypad::F1 | Keypad::F2 | Keypad::F3 | Keypad::F4;
    if (!holds || state_.mode != MeasurementMode::Multimeter || panel_ != Panel::None || state_.settingsOpen || !uiReady_) return false;
#if OPENOSC_PLUGINS
    // A local, session-only assignment. The key that ends a running QC check remains available.
    if (auto *e = plugin::Session::instance().extension(); e && !qc_.enabled && e->meterKey() &&
        holds == (uint32_t(Keypad::F1) << (e->meterKey() - 1))) {
        e->key(e->meterKey());
        return true;
    }
#endif
    const auto f = qcFunction();
    if (f == dmm::Function::Unknown) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgQcNeedsReading), now); return true; }
    if (!dmm::QcSettings::supported(f)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgQcNotHere), now); return true; }
    auto group = dmm::CommandGroup::Voltage;
    if (holds & Keypad::F2) group = dmm::CommandGroup::ResistanceGroup;
    if (holds & Keypad::F3) group = dmm::CommandGroup::Current;
    if (holds & Keypad::F4) group = data_.meter().latest().currentInput ? dmm::CommandGroup::Milliamps : dmm::CommandGroup::Millivolts;
    if (dmm::Functions::group(meterMode().function) != group) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgQcOtherKey), now); return true; }
    if (qc_.enabled && qc_.function == f) { qcExit(now); return true; }
    if (qc_.enabled) qcExit(now);
    selectQcProfile(f);
    qc_.enabled = true;
    qcPasses_ = qcFails_ = 0;
    qcStats_.reset(0, 0); // Set to the limits with the first part.
    qcTracker_.reset();
    qcSetupLogged_ = false;
    qcSequence_ = data_.meter().live().sequence;
    dataRefresh_ = true;
    char text[96];
    i18n::format<TextId::MsgQcOn>(text, sizeof text, ui::MeterText::functionName(f, prefs_.meter.temperature.sensor));
    view_.notify(Tooltip::Done, text, now);
    openMeterQc(true);
    return true;
}
// QC off: the checks of the session are saved as a file first.
void ApplicationController::qcExit(uint32_t now) {
    char name[24], text[96];
    const bool logged = qcLogRows_ != 0;
    const bool saved = logged && commitQcLog(name, sizeof name);
    if (logged && !saved) {
        qcWorkChecked_ = false;
        qcRetryAt_ = now;
    }
    qcLogFailed_ = false;
    qc_.enabled = false;
    qcVerdict_ = dmm::QcVerdict::None;
    qcPasses_ = qcFails_ = 0;
    qcStats_.reset(0, 0);
    qcTracker_.reset();
    dataRefresh_ = true;
    if (panel_ == Panel::QcStatistics && !qcStatsFile_) closePanel(); // The function changed under its page.
    if (saved) i18n::format<TextId::MsgQcOffSaved>(text, sizeof text, name);
    if (uiReady_) view_.notify(logged && !saved ? Tooltip::Critical : Tooltip::Done, saved ? text : logged ? tr(TextId::MsgQcSaveFailed) : tr(TextId::MsgQcOff), now);
}
void ApplicationController::meterQcKeys(uint32_t keys, uint32_t now) {
    if (!keys) return;
    using Outcome = ui::PropertyNavigator::Outcome;
    using Row = ui::MeterQcProperties::Row;
    if (qcEditor_.capturing()) {
        if (keys & Keypad::Menu) { // The second MENU keeps what the field shows.
            const Row row = qcEditor_.row(navigator_.row());
            double si = 0;
            if (!qcLive(si)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgQcNeedsReading), now); return; }
            auto next = qc_;
            if (row == Row::Nominal) { next.nominal = si; next.nominalSet = true; }
            else if (row == Row::Low) { next.low = si; next.lowSet = true; }
            else if (row == Row::High) { next.high = si; next.highSet = true; }
            applyMeterQc(next, now);
            qcEditor_ = meterQc();
            char value[32], text[64];
            ui::QcText::value(qc_.function, si, value, sizeof value, prefs_.meter.temperature.fahrenheit);
            i18n::format<TextId::MsgQcValueSaved>(text, sizeof text, value);
            view_.notify(Tooltip::Done, text, now);
            qcEditor_.focus(navigator_.row()); view_.properties(qcEditor_, navigator_);
            return;
        }
        qcEditor_ = meterQc(); // Any other key leaves the capture and acts as usual.
    }
    const auto outcome = navigator_.keys(keys, qcEditor_);
    if (outcome == Outcome::Back) {
        if (qcFromHold_) closePanel();
        else openMeterMenu(ui::MeterMenu::Page::Root, ui::MeterMenu::QcCheck);
        return;
    }
    if (outcome == Outcome::Activate) {
        meterQcAction(qcEditor_.row(navigator_.row()), now);
        if (panel_ != Panel::MeterQc) return;
    } else if (outcome == Outcome::Changed) {
        applyMeterQc(qcEditor_.settings(), now);
        qcEditor_ = meterQc();
    }
    qcEditor_.focus(navigator_.row()); view_.properties(qcEditor_, navigator_);
}
// The one path for new QC settings: valid ones are kept, saved a moment later and used by the next reading.
void ApplicationController::applyMeterQc(const dmm::QcSettings &settings, uint32_t now) {
    if (!settings.valid() || !dmm::QcSettings::supported(settings.function) || settings == qc_) return;
    if (!ensureQcProfiles()) {
        view_.notify(Tooltip::Critical, tr(TextId::MsgStorageErrorSettingsMayNotSave), now);
        return;
    }
    double oldLow = 0, oldHigh = 0, newLow = 0, newHigh = 0;
    const bool before = qc_.bounds(oldLow, oldHigh), after = settings.bounds(newLow, newHigh);
    if (before != after || oldLow != newLow || oldHigh != newHigh || settings.mode != qc_.mode || settings.function != qc_.function) {
        qcSetupLogged_ = false;
        qcTracker_.reset();
        qcSequence_ = data_.meter().live().sequence;
    }
    qc_ = settings;
    auto &profile = qcProfiles_->byFunction[unsigned(qc_.function)];
    profile = qc_;
    profile.enabled = false;
    qcDirty_ = true;
    qcChangedAt_ = now;
    dataRefresh_ = true;
}
void ApplicationController::meterQcAction(ui::MeterQcProperties::Row row, uint32_t now) {
    using Row = ui::MeterQcProperties::Row;
    if (row == Row::Nominal || row == Row::Low || row == Row::High) { // MENU: the live reading in the field.
        if (!qc_.enabled) { // From the menu with the check off: the values are for the mode in use now.
            const auto f = qcFunction();
            if (f == dmm::Function::Unknown) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgQcNeedsReading), now); return; }
            if (!dmm::QcSettings::supported(f)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgQcNotHere), now); return; }
            selectQcProfile(f);
        }
        double si = 0;
        const bool valid = qcLive(si);
        qcEditor_ = meterQc().capture(row, valid, si);
        qcLiveSequence_ = data_.meter().live().sequence;
    } else if (row == Row::Reset) {
        auto next = qc_;
        next.reset();
        applyMeterQc(next, now);
        qcEditor_ = meterQc();
        view_.notify(Tooltip::Done, tr(TextId::MsgQcReset), now);
    } else if (row == Row::Files) openQcFiles(now);
    else if (row == Row::Statistics) openQcStatistics();
}
// Called as the DMM screen is drawn: the texts of the band.
void ApplicationController::qcPrepare(const dmm::Result &reading) {
    if (qc_.function == dmm::Function::Unknown) {
        std::snprintf(qcLimits_, sizeof qcLimits_, "%s", tr(TextId::QcNoLimits));
    } else if (dmm::Functions::reported(reading) != qc_.function) {
        i18n::format<TextId::QcOtherFunction>(qcLimits_, sizeof qcLimits_, ui::MeterText::functionName(qc_.function, prefs_.meter.temperature.sensor));
    } else {
        double lower = 0, upper = 0;
        char low[24], high[24];
        if (qc_.bounds(lower, upper)) {
            ui::QcText::value(qc_.function, lower, low, sizeof low, prefs_.meter.temperature.fahrenheit);
            ui::QcText::value(qc_.function, upper, high, sizeof high, prefs_.meter.temperature.fahrenheit);
            std::snprintf(qcLimits_, sizeof qcLimits_, "%s .. %s", low, high);
        } else std::snprintf(qcLimits_, sizeof qcLimits_, "%s", tr(TextId::QcNoLimits));
    }
    // The method for the analog dial's tag: the tolerance, or the Min and Max words.
    if (qc_.mode == dmm::QcMode::Limits) std::snprintf(qcTag_, sizeof qcTag_, "QC %s-%s", tr(TextId::QcLow), tr(TextId::QcHigh));
    else if (qc_.tolerancePermille % 10) std::snprintf(qcTag_, sizeof qcTag_, "QC ±%u.%u%%", unsigned(qc_.tolerancePermille / 10), unsigned(qc_.tolerancePermille % 10));
    else std::snprintf(qcTag_, sizeof qcTag_, "QC ±%u%%", unsigned(qc_.tolerancePermille / 10));
    std::snprintf(qcCounts_, sizeof qcCounts_, "%s %lu  %s %lu", tr(TextId::QcPass), (unsigned long)qcPasses_, tr(TextId::QcFail), (unsigned long)qcFails_);
    if (qc_.cpkOnScreen) { // Statistics > Cpk on DMM: the capability of the parts so far, over the chosen window.
        double lower = 0, upper = 0;
        const auto summary = qcStats_.summary(dmm::QcStatistics::window(qc_.statisticsWindow));
        char cpk[16] = "--";
        if (qc_.bounds(lower, upper) && qcStats_.limits(lower, upper) && summary.capable)
            Decimal::fixed(std::max(-99.99, std::min(summary.cpk, 99.99)), 2, cpk, sizeof cpk);
        const size_t length = std::strlen(qcCounts_);
        std::snprintf(qcCounts_ + length, sizeof qcCounts_ - length, "  Cpk %s", cpk);
    }
}
// Once a pass: the settings loaded after power-on and saved after a change; the parameters' live field;
// the verdict of the reading on the screen, and a settled part counted, logged and beeped once. Nothing is
// checked while a panel is open (the parameters are being taken from the probes then), except for the
// Statistics page of the check itself, which follows the parts.
void ApplicationController::serviceMeterQc(uint32_t now) {
    const bool writable = fs_.mounted() && !fs_.readOnly();
    const bool needProfiles = qc_.enabled || qcDirty_ || panel_ == Panel::MeterQc;
    if (!needProfiles && qcLoaded_) {
        if (qcProfiles_) lv_free(qcProfiles_);
        qcProfiles_ = nullptr;
        qcLoaded_ = false;
    }
    if (fs_.mounted() && ((!qcLoaded_ && needProfiles) || (!qcWorkChecked_ && writable)) &&
        (!qcRetryAt_ || uint32_t(now - qcRetryAt_) >= 2000)) {
        qcRetryAt_ = now;
        if (!qcLoaded_ && needProfiles) qcLoaded_ = loadQc();
        // Never append to a previous session, even when the volume returns late from USB.
        if (!qcWorkChecked_ && writable) {
            FILINFO info{};
            const auto result = f_stat(WorkPath, &info);
            if (result == FR_OK && info.fsize) {
                char name[24];
                qcWorkChecked_ = commitQcLog(name, sizeof name);
            } else if (result == FR_NO_FILE || result == FR_NO_PATH || result == FR_OK) {
                qcLogRows_ = 0;
                qcSetupLogged_ = false;
                qcWorkChecked_ = true;
            }
        }
    }
    if (qcDirty_ && uint32_t(now - qcChangedAt_) >= SaveDelayMs) {
        if (qcLoaded_ && storeQc()) {
            qcDirty_ = qcSaveFailed_ = false;
        } else {
            if (!qcSaveFailed_ && uiReady_) view_.notify(Tooltip::Critical, tr(TextId::MsgStorageErrorSettingsMayNotSave), now);
            qcSaveFailed_ = true;
            qcChangedAt_ = now;
        }
    }
    if (qcFileStats_ && !(panel_ == Panel::QcStatistics && qcStatsFile_)) freeQcFileStatistics();
    if (qcFiles_ && panel_ != Panel::QcFiles && !(panel_ == Panel::Confirmation && confirmationQcFiles_) &&
        !(panel_ == Panel::QcStatistics && qcStatsFile_)) closeQcFiles(false);
    if (panel_ == Panel::MeterQc && qcEditor_.capturing() && uiReady_ && navigator_.mode() == ui::PropertyNavigator::Mode::Browse) {
        const auto &reading = data_.meter().live();
        double si = 0;
        const bool valid = qcLive(si);
        const uint32_t key = valid ? reading.sequence : 0;
        if (key != qcLiveSequence_) {
            qcLiveSequence_ = key;
            qcEditor_ = meterQc().capture(qcEditor_.row(navigator_.row()), valid, si);
            qcEditor_.focus(navigator_.row()); view_.properties(qcEditor_, navigator_);
        }
    }
    if (panel_ == Panel::MeterQc && uiReady_ && qcEditor_.tonesSilent() != diodeTonesSilent()) { // The module came or went.
        qcEditor_.tonesSilent(diodeTonesSilent());
        view_.properties(qcEditor_, navigator_);
    }
    auto verdict = dmm::QcVerdict::None;
    const auto &meter = data_.meter();
    if (qc_.enabled && state_.mode == MeasurementMode::Multimeter && !meter.held() && !meterRestorePending() &&
        meterSelecting() == dmm::Function::Unknown && qcFunction() != dmm::Function::Unknown &&
        qcFunction() != qc_.function) qcExit(now);
    const bool statistics = panel_ == Panel::QcStatistics && !qcStatsFile_;
    if (qc_.enabled && (panel_ == Panel::None || statistics) && !recorder_ && !state_.settingsOpen && state_.mode == MeasurementMode::Multimeter && data_.meterEnabled() && shutdown_ == Shutdown::None) {
        const auto &reading = meter.live();
        const auto &shown = meter.displayed();
        const bool ready = meter.status(data_.nowUs(), 2000000) == DataStatus::Ok &&
                           meterSelecting() == dmm::Function::Unknown;
        verdict = dmm::QcCheck::verdict(qc_, dmm::Functions::reported(shown), ready && shown.primary.valid(), shown.primary.si);
        // Stable and Auto freeze the digits. Only a manual HOLD stops the live checks.
        const bool fresh = reading.sequence != qcSequence_;
        qcSequence_ = reading.sequence;
        double lower = 0, upper = 0;
        const bool configured = qc_.bounds(lower, upper);
        const bool logging = writable && qcWorkChecked_;
        if (!logging && configured && !qcLogFailed_) {
            if (uiReady_) view_.notify(Tooltip::Critical, tr(TextId::MsgQcSaveFailed), now);
            qcLogFailed_ = true;
        }
        const bool paused = meter.held() || meterRestorePending() || meterSelecting() != dmm::Function::Unknown || !logging;
        if (paused) qcTracker_.pause();
        const auto live = dmm::QcCheck::verdict(qc_, dmm::Functions::reported(reading), ready && reading.primary.valid(), reading.primary.si);
        const auto settled = paused ? dmm::QcVerdict::None : qcTracker_.update(live, fresh, reading.primary.si, lower, upper);
        if (settled != dmm::QcVerdict::None) {
            const bool pass = settled == dmm::QcVerdict::Pass;
            const bool saved = appendQcRow(qcPasses_ + qcFails_ + 1, qc_.function, pass, reading.primary.si, lower, upper);
            if (!saved) {
                if (!qcLogFailed_ && uiReady_) view_.notify(Tooltip::Critical, tr(TextId::MsgQcSaveFailed), now);
                qcLogFailed_ = true;
                qcTracker_.reset();
                qcVerdict_ = verdict;
                dataRefresh_ = true;
                return;
            }
            qcLogFailed_ = false;
            ++(pass ? qcPasses_ : qcFails_);
            // The statistics of the limits in force: new limits start them again (the counts go on).
            if (!qcStats_.count() || !qcStats_.limits(lower, upper)) qcStats_.reset(lower, upper);
            qcStats_.add(reading.primary.si, pass);
            if (statistics) { showQcStatistics(); refreshSoftKeys(); }
            if (qcLogRows_ >= MaximumLogRows) {
                char name[24], text[96];
                qcWorkChecked_ = commitQcLog(name, sizeof name);
                if (qcWorkChecked_ && uiReady_) {
                    i18n::format<TextId::MsgQcSaved>(text, sizeof text, name);
                    view_.notify(Tooltip::Done, text, now);
                }
            }
#if defined(__arm__) && OPENOSC_BOARD == 703
            auto &link = companion::link();
            if (qc_.beep && link.buzzerStatus().available) {
                if (pass) beep(link, PassNotes);
                else beep(link, FailNotes);
            }
#endif
            dataRefresh_ = true;
        }
    } else if (qc_.enabled) {
        qcTracker_.pause();
        qcSequence_ = meter.live().sequence;
    }
    if (verdict != qcVerdict_) { qcVerdict_ = verdict; dataRefresh_ = true; }
}
// One check appended to the working file (created with its header): opened, written, closed each time.
bool ApplicationController::appendQcRow(uint32_t number, dmm::Function function, bool pass, double value, double low, double high) {
    if (!fs_.mounted() || fs_.readOnly() || storage::ensureDirectory(storage::Layout::Logs) != FR_OK) return false;
    auto *file = static_cast<FIL *>(lv_malloc(sizeof(FIL)));
    if (!file) return false;
    bool ok = f_open(file, WorkPath, FA_WRITE | FA_OPEN_APPEND) == FR_OK;
    if (ok) {
        const auto offset = f_size(file);
        const bool setup = !offset || !qcSetupLogged_;
        char text[384], shown[3][32];
        size_t length = 0;
        static constexpr const char *Units[] = {"V", "A", "Ohm", "F", "degC"};
        const char *unit = Units[unsigned(ui::QcText::unit(function))];
        if (!offset)
            length = size_t(std::snprintf(text, sizeof text, "# OpenOSC QC check results\r\nnumber,function,result,value,low,high,unit,method\r\n"));
        // Line 0: the parameters the checks after it were made with (the DMM mode, the method, the nominal and the
        // limits), first in the file and again when they change while it is open.
        if (setup) {
            char method[32];
            if (qc_.mode == dmm::QcMode::Limits) std::snprintf(method, sizeof method, "min-max");
            else std::snprintf(method, sizeof method, "tolerance %u.%u%%", unsigned(qc_.tolerancePermille / 10), unsigned(qc_.tolerancePermille % 10));
            shown[0][0] = 0;
            if (qc_.mode == dmm::QcMode::Tolerance) ui::QcText::plain(qc_.nominal, shown[0], sizeof shown[0]);
            ui::QcText::plain(low, shown[1], sizeof shown[1]);
            ui::QcText::plain(high, shown[2], sizeof shown[2]);
            length += size_t(std::snprintf(text + length, sizeof text - length, "0,%s,SETUP,%s,%s,%s,%s,%s\r\n", MeterFunctions[unsigned(function)].key,
                                           shown[0], shown[1], shown[2], unit, method));
        }
        if (length >= sizeof text) {
            f_close(file);
            lv_free(file);
            return false;
        }
        // No float printf in the firmware (newlib-nano): the values are written by QcText::plain.
        ui::QcText::plain(value, shown[0], sizeof shown[0]);
        ui::QcText::plain(low, shown[1], sizeof shown[1]);
        ui::QcText::plain(high, shown[2], sizeof shown[2]);
        length += size_t(std::snprintf(text + length, sizeof text - length, "%lu,%s,%s,%s,%s,%s,%s,\r\n", (unsigned long)number,
                                       MeterFunctions[unsigned(function)].key, pass ? "PASS" : "FAIL", shown[0], shown[1], shown[2], unit));
        UINT written = 0;
        ok = length < sizeof text && f_write(file, text, UINT(length), &written) == FR_OK && written == length;
        if (!ok && written && f_lseek(file, offset) == FR_OK) f_truncate(file);
        ok = (f_close(file) == FR_OK) && ok;
        if (ok) {
            qcLogRows_ += setup ? 2 : 1;
            qcSetupLogged_ = true;
        }
    }
    lv_free(file);
    return ok;
}
// Scan once, so a gap left by deleting an old log cannot hide a new one down the list.
bool ApplicationController::commitQcLog(char *name, size_t size) {
    if (!fs_.mounted() || fs_.readOnly()) return false;
    DIR directory;
    if (f_opendir(&directory, storage::Layout::Logs) != FR_OK) return false;
    FILINFO info;
    FRESULT result;
    uint32_t last = 0;
    while ((result = f_readdir(&directory, &info)) == FR_OK && info.fname[0]) {
        uint32_t id;
        if (QcFileBrowser::parseName(info.fname, id)) last = std::max(last, id);
    }
    if (f_closedir(&directory) != FR_OK || result != FR_OK) return false;
    char path[40];
    // After the 5-digit counter wraps, reuse a free slot without replacing an existing file.
    uint32_t id = last < 99999 ? last + 1 : 1;
    for (;;) {
        std::snprintf(name, size, "QC%05lu.CSV", (unsigned long)id);
        std::snprintf(path, sizeof path, "%s/%s", storage::Layout::Logs, name);
        if (last < 99999) break;
        result = f_stat(path, &info);
        if (result == FR_NO_FILE) break;
        if (result != FR_OK || ++id > 99999) return false;
    }
    if (f_rename(WorkPath, path) != FR_OK) return false;
    qcLogRows_ = 0;
    qcSetupLogged_ = false;
    return true;
}
} // namespace openosc
