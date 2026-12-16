#include "openosc/application/controller.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/i18n/text.hpp"
#include <cstdio>

namespace openosc {
// Keep the message buffers off the stack while settings and theme files are loaded.
[[gnu::noinline]] void ApplicationController::reloadPreferencesNotice(const PreferencesResult &applied, bool discarded, uint32_t now) {
    char result[112]; applied.text(result, sizeof result);
    char text[160];
    if (discarded) i18n::format<TextId::UnsavedDiscarded>(text, sizeof text, result);
    else utf8::copy(text, sizeof text, result);
    view_.notify(!applied.ok() ? Tooltip::Critical : discarded ? Tooltip::Advisory : Tooltip::Done, text, now);
}

// Reload settings JSON, confirmed: back on its row first, then the file in force (a rebuilt view).
void ApplicationController::reloadPreferences(uint32_t now) {
    leaveConfirmation(now);
    const bool discarded = saves_.settingsPending() || saves_.themePending();
    if (!preferences_.load()) {
        view_.notify(Tooltip::Critical, preferences_.error(), now);
        return;
    }
    saves_.dropTheme();
    prefs_ = preferences_.values();
    saves_.dropSettings();
    applyPreferences();
    const auto applied = applyDataPreferences();
    if (prefs_.useBuiltinTheme()) themes_.loadBuiltin();
    else themes_.reload();
    buildView();
    if (state_.settingsOpen) showSettings();
    reloadPreferencesNotice(applied, discarded, now);
}
// Reload calibration JSON, confirmed: read once, for the captures after it; back on its row.
void ApplicationController::reloadCalibration(uint32_t now) {
    leaveConfirmation(now);
    const bool loaded = data_.reloadCalibration(); // Repaired or unread: the calibration in force changed.
    const bool repaired = data_.zeroFile().repaired() || data_.pwmFile().repaired() || data_.gainFile().repaired() || data_.interleaveFile().repaired();
    const char *notice = !loaded ? tr(TextId::MsgCannotLoadCalibrationJson) :
                         repaired ? tr(TextId::MsgCalibrationJsonRepaired) : tr(TextId::MsgCalibrationLoadedForNewCaptures);
    view_.notify(loaded && !repaired ? Tooltip::Done : Tooltip::Critical, notice, now);
}
// Clear screenshots and Clear waveforms: the files a clear would delete, counted by the lists' own
// scan (FileCatalog::refresh, as opening a list or beginClear reads them), named by type and folder in
// the confirmation's notice (Cancel first). False: none, or the folder unread; said, nothing to ask.
// Out of line: its count leaves this frame before the confirmation opens.
[[gnu::noinline]] bool ApplicationController::clearNotice(FileCatalog &files, bool waveforms, uint32_t now) {
    if (!files.refresh()) {
        view_.notify(Tooltip::Critical, files.error() ? files.error() : tr(TextId::MsgStorageNotAvailable), now);
        return false;
    }
    if (!files.count()) {
        view_.notify(Tooltip::Unavailable, tr(waveforms ? TextId::MsgNoWaveforms : TextId::NoScreenshots), now);
        return false;
    }
    const i18n::Integer count{long(files.count())};
    if (waveforms) i18n::format<TextId::ClearWaveformsNotice>(confirmationText_, sizeof confirmationText_, count, CaptureFiles::Directory);
    else i18n::format<TextId::ClearScreenshotsNotice>(confirmationText_, sizeof confirmationText_, count, screenshot::ImageCatalog::Directory);
    return true;
}
void ApplicationController::settingsAction(ui::SettingsAction action, uint32_t now) {
    switch (action) {
#if defined(__arm__)
    case ui::SettingsAction::Companion: openCompanion(); break;
#endif
    case ui::SettingsAction::CalibrateHardwareZero:
        if (!data_.scopeEnabled()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgSelectScopeFirst),now); break; }
        confirmOperation(ui::Confirmation(tr(TextId::MsgGroundBothScopeInputs),tr(TextId::MsgStopGenSetOffsetPwm),tr(TextId::MsgAnyDcOnAnInputIsTaken)),&ApplicationController::beginHardwareZero);
        break;
    case ui::SettingsAction::CalibrateZero:
        if (!data_.scopeEnabled()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgSelectScopeFirst),now); break; }
        confirmOperation(ui::Confirmation(tr(TextId::MsgDisconnectScopeInputs),tr(TextId::MsgStopGenCalibrate),tr(TextId::MsgChecksCh1Ch2AcrossAllRanges)),&ApplicationController::beginSoftwareZero);
        break;
    case ui::SettingsAction::ReloadZero: // Cancel first: nothing is read until Reload is chosen.
        confirmOperation(ui::Confirmation(tr(TextId::MsgReloadCalibrationTitle), tr(TextId::MsgReload), tr(TextId::MsgApplyToSubsequentCaptures)),
                         &ApplicationController::reloadCalibration);
        break;
    case ui::SettingsAction::CalibrateGain: confirmGain(now); break;
    case ui::SettingsAction::MatchGain: openGainMatch(now); break;
    case ui::SettingsAction::FactoryGain:
        confirmOperation(ui::Confirmation(tr(TextId::MsgUseFactoryGain),tr(TextId::MsgDisableUserGain),tr(TextId::MsgSavedGainValuesAreKept)),&ApplicationController::disableGain);
        break;
    case ui::SettingsAction::SaveInterleave:
    case ui::SettingsAction::CancelInterleave: case ui::SettingsAction::ResetInterleave:
        interleaveAction(action,now);
        break;
    case ui::SettingsAction::FactoryZero:
        confirmOperation(ui::Confirmation(tr(TextId::MsgUseFactoryZero),tr(TextId::MsgDisableHardwareSoftware),tr(TextId::MsgSavedZeroValuesAreKept)),&ApplicationController::disableZero);
        break;
    case ui::SettingsAction::ReloadPreferences:
        confirmOperation(ui::Confirmation(tr(TextId::MsgReloadSettingsTitle), tr(TextId::MsgReload), tr(TextId::MsgReloadSettingsReplaces)),
                         &ApplicationController::reloadPreferences);
        break;
    case ui::SettingsAction::ReloadTheme:
        if (themes_.reload()) {
            const bool discarded = saves_.themePending();
            saves_.dropTheme();
            prefs_.theme = Preferences::ThemeMode::Custom;
            changed(now);
            buildView();
            const char *notice = ThemeNotice::text(themes_);
            view_.notify(notice ? Tooltip::Critical : discarded ? Tooltip::Advisory : Tooltip::Done, // A notice: a repaired theme.
                         notice ? notice : discarded ? tr(TextId::MsgThemeLoadedPlotChangesDiscarded) : tr(TextId::MsgThemeLoaded), now);
        } else view_.notify(Tooltip::Critical, themes_.error(), now);
        break;
    case ui::SettingsAction::BuiltinTheme:
        useBuiltinTheme(now);
        break;
    case ui::SettingsAction::Storage:
        fs_.refreshFree();
        settingsInfo_ = {nor_.geometry().jedecId, nor_.geometry().capacity, fs_.freeBytes(),
                         fs_.mounted(), unsigned(fs_.result()), unsigned(fs_.layoutResult()),
                         fs_.result() == FR_NOT_READY ? nor_.error() : nullptr};
        break;
    case ui::SettingsAction::Recovery: recoveryFromSettings(now); break;
    case ui::SettingsAction::Restart: confirmShutdown(ShutdownAction::Restart); break;
    case ui::SettingsAction::RestoreSettings:
        confirmOperation(ui::Confirmation(tr(TextId::MsgRestoreSettings),tr(TextId::MsgRestoreAndRestart)),&ApplicationController::restoreSettings);
        break;
    case ui::SettingsAction::Images: openImages(now); break;
    case ui::SettingsAction::ClearCsvLogs: confirmClearLogs(dmm::LogFileKind::Csv, now); break;
    case ui::SettingsAction::ClearSessions: confirmClearLogs(dmm::LogFileKind::Session, now); break;
    case ui::SettingsAction::ClearImages:
        if (shots_.busy()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishScreenshotFirst),now); break; }
        if (!clearNotice(images_, false, now)) break; // Nothing to delete, or the folder unread (said).
        confirmOperation(ui::Confirmation(tr(TextId::MsgClearScreenshots),tr(TextId::MsgDeleteAllScreenshots),confirmationText_),&ApplicationController::clearImages);
        break;
    case ui::SettingsAction::Captures: openCaptures(now); break;
    case ui::SettingsAction::ClearCaptures:
        if (data_.scopeRecording()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishWaveformSaveFirst),now); break; }
        if (!ensureCaptures(now)) break;
        { // The list's catalog only for the count: the clear lists them again (beginClear).
            const bool ask = clearNotice(*captures_, true, now);
            closeCaptures();
            if (!ask) break;
        }
        confirmOperation(ui::Confirmation(tr(TextId::MsgClearWaveforms),tr(TextId::MsgDeleteAllWaveforms),confirmationText_),&ApplicationController::clearCaptures);
        break;
    case ui::SettingsAction::UsbRemote:
        if (!prefs_.usbController) view_.notify(Tooltip::Unavailable, tr(TextId::MsgEnableUsbControllerFirst), now); // No link to be remote over.
        else if (usbAutoOff()) view_.notify(Tooltip::Unavailable, tr(TextId::MsgUsbAutoNoComputerFound), now); // No attempt from here.
        else if (!setRemote(true)) view_.notify(Tooltip::Unavailable, tr(TextId::MsgFinishActiveOperationsFirst),now);
        else view_.notify(Tooltip::Critical, tr(TextId::MsgUsbRemoteHoldMenuToExit),now);
        break;
    case ui::SettingsAction::CalibrateInterleave: case ui::SettingsAction::MeasureInterleave: interleaveOffsetAction(now); break;
#if OPENOSC_BOARD == 703
    case ui::SettingsAction::CalibrateInterleaveMatch: openInterleaveMatch(now); break;
#endif
    // Display > Appearance and Keys & tips: each instrument's own editor; its Back returns to this row.
    case ui::SettingsAction::ScopeLayout: openScopeWaveforms(ScopeWaveforms::Layout); break;
    case ui::SettingsAction::ScopeColors: openScopeWaveforms(ScopeWaveforms::Colors); break;
    case ui::SettingsAction::MeterAppearance: openMeterAppearanceFromSettings(); break;
    case ui::SettingsAction::MeterFunctionKeys: openMeterFunctionsFromSettings(); break;
    case ui::SettingsAction::GeneratorLayout: openGeneratorLayout(true); break;
    case ui::SettingsAction::Close: leaveSettings(); break;
    default: break;
    }
}
} // namespace openosc
