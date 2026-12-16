#include "openosc/application/controller.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/data/fat_file.hpp"
#include <cstdio>
#include "openosc/application/meter_range_memory.hpp"

namespace openosc {
void ApplicationController::serviceInstruments(uint32_t now) {
    serviceMeterRange();        // A panel, the settings or Remote took AUTO/RANGE: its stroke closed now.
    if constexpr (board::Current::Features.diodeTones) serviceDiodeTones(now);
    followGeneratorOutput(now); // Startup output: a user's ON/OFF once confirmed.
    { // A stop the generator made by itself (DAC underrun, above the clock's DAC limit): one toast each.
        const auto generator = data_.generator().snapshot();
        if (generator.faults != generatorFaults_) {
            generatorFaults_ = generator.faults;
            if (uiReady_) { view_.notify(Tooltip::Critical, tr(generator::faultText(generator.fault)), now); dataRefresh_ = true; }
        }
    }
    const bool visible = uiReady_;
    if (data_.dmmRestarts() != dmmRestarts_) { // The chip restarted in its default function.
        dmmRestarts_ = data_.dmmRestarts();
        if (data_.meterEnabled()) {
            meterRestore_.arm(data_.selectDmmFunction(dmm::Function(prefs_.meterFunction)));
            if (visible) view_.notify(Tooltip::Critical, tr(TextId::MsgDmmStoppedRespondingRestarted), now);
        }
    }
    if (data_.dmmReselects() != dmmReselects_) {
        dmmReselects_ = data_.dmmReselects();
        if (data_.meterEnabled())
            meterRestore_.arm(data_.selectDmmFunction(dmm::Function(prefs_.meterFunction)));
    }
    const auto selection = data_.dmmCommandStatus();
    if (serialWatched_ && !data_.meterSerial().enabled()) {
        if (visible && data_.meterSerial().status()!=DataStatus::Ok) view_.notify(Tooltip::Critical, tr(TextId::MsgSerialOutputFailed),now);
        serialWatched_=false;
        if (visible) refreshMeterPanel();
    }
    if (selection != lastSelection_) {
        if (visible && (selection == DataStatus::Timeout || selection == DataStatus::HardwareError)) {
            char text[128];
            i18n::format<TextId::DmmCommandUnconfirmed>(text, sizeof text, tr(data_.dmmCommandName()));
            view_.notify(Tooltip::Critical, text, now);
        }
        // One RANGE press answered by packets without MANU (KeyCommand, RangeSelector): no second press.
        if (visible && selection == DataStatus::Unsupported) view_.notify(Tooltip::Advisory, tr(TextId::MsgMeterDidNotReportAManualRange), now);
        lastSelection_ = selection;
        if (visible) refreshMeterPanel();
    }
    // Decided once, or dropped when it can no longer happen (not the DMM, a failed selection).
    const bool restoreDue = meterRestore_.due(data_.meterEnabled(), data_.dmmSelectionStatus(), data_.dmmBusy());
    if (data_.meterEnabled() && data_.dmmSelectionStatus() == DataStatus::Ok && !data_.dmmBusy()) {
        const auto &result = data_.meter().latest();
        const auto &meter = data_.meter();
        const auto function = meter.functionOf(result);
        if (restoreDue) { // Another or an unknown function: restores() is false, nothing is sent, prefs stay.
            if (MeterRangeMemory::restores(prefs_.meter, prefs_.meterFunction, function, result.range)) {
                const bool accepted = prefs_.meter.automatic ? data_.setDmmAuto(true) : data_.setDmmRange(prefs_.meter.range);
                if (!accepted && visible) view_.notify(Tooltip::Critical, tr(TextId::MsgSavedDmmRangeCouldNotBeApplied),now);
                if (accepted) return;
            }
        }
        // A native temperature packet can be displayed, but cannot be selected at the next boot.
        const bool selectable = function != dmm::Function::Unknown && (function != dmm::Function::Temperature || meter.thermocouple());
        // Remember function (GitHub #228) records each confirmed function, whether chosen by a key, over SCPI
        // or restored at startup.
        if (selectable && !data_.dmmFunctionPending())
            meterGroupLast_[unsigned(dmm::Functions::group(function))] = function;
        if (selectable && prefs_.meterFunction != unsigned(function)) {
            prefs_.meterFunction = state_.meter.function = unsigned(function); changed(now); dataRefresh_ = true;
            if (visible) refreshMeterPanel();
        }
        // The confirmed range into prefs; not after a failed command (the saved choice stays).
        if (data_.dmmCommandStatus() == DataStatus::Ok && MeterRangeMemory::mirror(prefs_.meter, function, result)) changed(now);
    }
    serviceMeterFunctionPopup(now); // GitHub #395: the F1-F4 function pop-up, once the DMM reports it.
    if (recordWatched_ && !data_.scopeRecording()) {
        const auto status = data_.scopeRecordStatus();
        if (visible) {
            char text[96];
            recordResult(status, text, sizeof text);
            view_.notify(status == DataStatus::Ok ? Tooltip::Done : Tooltip::Critical, text, now);
        }
        recordWatched_ = false;
    }
    auto &logger = data_.meterLogger();
    if (logger.active()) loggerWatched_ = true;
    else if (loggerWatched_) {
        if (visible) view_.notify(logger.status() == DataStatus::Ok ? Tooltip::Done : Tooltip::Critical, logger.status() == DataStatus::Ok ? logger.path() : tr(TextId::MsgCsvLoggingFailed), now);
        loggerWatched_ = false;
        if (visible) refreshMeterPanel();
        if (visible && panel_ == Panel::Sessions && sessions_ && sessions_->csv() && !sessions_->viewing() && !logsClearing()) {
            sessions_->refresh(0);
            showSessions();
        }
    }
}
// Plain exports can report an exact size. For gzip the size is known once compression finishes.
void ApplicationController::recordResult(DataStatus status, char *text, size_t capacity) {
    const auto &recorder = data_.scopeRecorder();
    const bool csv = !ScopeRecorder::raw(recorder.format());
    if (status == DataStatus::Ok) { std::snprintf(text, capacity, "%s", recorder.path()); return; }
    if (ScopeRecorder::compressed(recorder.format())) {
        const char *label = csv ? "CSV.gz" : "RAW.gz";
        if (status == DataStatus::NoSpace) {
            fs_.refreshFree(); // The temporary file's space is available again.
            if (csv) i18n::format<TextId::WaveformNoSpaceCsv>(text, capacity, label);
            else i18n::format<TextId::WaveformNoSpaceRaw>(text, capacity, label);
            return;
        }
        if (status == DataStatus::Busy) {
            i18n::format<TextId::WaveformWorkspaceBusy>(text, capacity, label);
            return;
        }
    }
    if (status == DataStatus::NoSpace && recorder.required()) {
        const auto needed = static_cast<unsigned long>((recorder.required() + FatDataFile::FreeHeadroom + 1023) / 1024);
        const auto free = static_cast<unsigned long>(fs_.freeBytes() / 1024);
        if (csv) i18n::format<TextId::WaveformNeedsCsv>(text, capacity, "CSV", i18n::Integer(long(needed)), i18n::Integer(long(free)));
        else i18n::format<TextId::WaveformNeedsRaw>(text, capacity, "RAW", i18n::Integer(long(needed)), i18n::Integer(long(free)));
        return;
    }
    i18n::copy(text, capacity, status == DataStatus::NoSpace ? TextId::WaveformNoSpace
                               : status == DataStatus::IoError ? TextId::WaveformStorageError : TextId::WaveformSaveFailed);
}
} // namespace openosc
