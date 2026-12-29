#include "openosc/application/controller.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/measurement/meter_function.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/ui/editors/meter_properties.hpp"
#include <cstdio>
#include <new>

namespace openosc {
#if !defined(OPENOSC_LITE)
static_assert(MeterPreferences::TrendSpans == dmm::History::SpanCount && MeterPreferences::DefaultTrendSpan == dmm::History::DefaultSpan);
void ApplicationController::meterTrendSpan(unsigned index) {
    auto &meter = data_.meter();
    dmm::TrendArchive *spare = nullptr; // GUI heap only while a shorter window is shown: no RAM is left elsewhere.
    if (meter.trendKeepWanted(index))
        if (void *memory = lv_malloc(sizeof(dmm::TrendArchive))) spare = new (memory) dmm::TrendArchive;
    meter.trendSpan(index, spare, data_.nowUs());
    if (auto *released = meter.releasedTrend()) lv_free(released);
}
void ApplicationController::releaseKeptTrend() {
    data_.meter().dropKeptTrend();
    if (auto *released = data_.meter().releasedTrend()) lv_free(released);
}
#endif
#if defined(OPENOSC_LITE)
namespace {
constexpr uint8_t TrendDisplay = 2; // MeterPreferences::display of the trend, which this build does not have.
}
#endif
void ApplicationController::meterKeys(uint32_t keys, uint32_t now) {
#if !defined(OPENOSC_LITE)
    // REL shares POWER. During REC its tap stops both writers, including when both ran together.
    // The normal poll loop commits the files. A hold still goes to powerOff in onKeys.
    if ((keys & Keypad::Relative) && (data_.meterLogger().active() || data_.meterSession().active())) {
        if (data_.meterLogger().active()) data_.meterLogger().finish();
        if (data_.meterSession().recording()) data_.stopMeterSession();
        view_.notify(Tooltip::Progress, tr(TextId::MsgFinishingFiles), now);
        dataRefresh_ = true;
        return;
    }
#endif
    constexpr uint32_t FunctionKeys = Keypad::F1 | Keypad::F2 | Keypad::F3 | Keypad::F4;
    const auto &meter = data_.meter();
    const bool functionKey = keys & FunctionKeys;
    const bool wasHeld = functionKey && meter.functionLockedByHold();
    // AUTO/RANGE is meterRangeKeys' (its own events, not the generic short press). A function without
    // ranges (diode, continuity, no reading yet; DataAccess::dmmRanged): the range keys are ignored,
    // nothing sent, nothing said.
    const bool ranged = data_.dmmRanged();
#if !defined(OPENOSC_LITE)
    // On the trend, Up/Down lengthen and shorten its window (the manual range stays on AUTO/RANGE).
    const bool trend = prefs_.meter.display == 2;
    if (trend && (keys & (Keypad::Up | Keypad::Down))) {
        const unsigned span = prefs_.meter.trendSpan;
        const unsigned next = keys & Keypad::Up ? (span + 1 < MeterPreferences::TrendSpans ? span + 1 : span) : (span ? span - 1 : 0);
        if (next == span) view_.notify(Tooltip::Unavailable, tr(keys & Keypad::Up ? TextId::MsgTrendLongestWindow : TextId::MsgTrendShortestWindow), now);
        else {
            prefs_.meter.trendSpan = uint8_t(next);
            meterTrendSpan(next);
            changed(now); dataRefresh_ = true;
        }
    }
#endif
#if defined(OPENOSC_LITE)
    if (ranged && (keys & (Keypad::Up | Keypad::Down)) && data_.meter().latest().range == dmm::RangeMode::Manual &&
#else
    if (!trend && ranged && (keys & (Keypad::Up | Keypad::Down)) && data_.meter().latest().range == dmm::RangeMode::Manual &&
#endif
        !meterCommand(data_.stepDmmRange(keys & Keypad::Up ? 1 : -1)))
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgRangeCommandBusy), now);
    if (keys & (Keypad::Left | Keypad::Right)) {
#if !defined(OPENOSC_LITE)
        // Left enters the retained window. Right returns to Now, then a new press changes faces.
        if (trend && data_.meter().scrollTrend(keys & Keypad::Left, data_.nowUs())) {
            dataRefresh_ = true;
            return;
        }
        if (trend && meter.trendArchive()) return; // Already at the oldest available interval.
#endif
        constexpr uint32_t n = MeterPreferences::Displays;
        do prefs_.meter.display = (prefs_.meter.display + (keys & Keypad::Right ? 1 : n - 1)) % n;
#if defined(OPENOSC_LITE)
        while (prefs_.meter.display == TrendDisplay || !MeterPreferences::displayOffered(prefs_.meter.display, prefs_.meter.statistics));
#else
        while (!MeterPreferences::displayOffered(prefs_.meter.display, prefs_.meter.statistics));
#endif
        changed(now); dataRefresh_ = true;
    }
    if (keys & Keypad::Relative) {
        const bool enabled = !(data_.meter().relative().active() || data_.meter().latest().peerRelative);
        if (!data_.relativeMeter(enabled)) view_.notify(Tooltip::Unavailable, tr(TextId::MsgRelNeedsAValidCurrentReading), now);
        dataRefresh_ = true;
    }
    if (keys & Keypad::Menu) {
        meterSettingsPage_ = ui::MeterMenu::Page::Count; // Opened from the DMM: Back returns here.
        openMeterMenu(ui::MeterMenu::Page::Root);
        return;
    }
    if (keys & Keypad::HoldSave) meterHoldKey(now);
    if (!functionKey) return;
#if !defined(OPENOSC_LITE)
    // QC check (Nikonist): an F1-F4 press only ends the check (its checks saved as a log file); the function in
    // use stays (V DC stays V DC). The next press changes it as usual.
    if (qc_.enabled) { qcExit(now); return; }
#endif
    // A function press in the same key batch as HOLD still belongs to the held display.
    if (wasHeld || meter.functionLockedByHold()) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgReleaseHoldToChangeFunction), now);
        return;
    }
    // Hold off deciding whether to recall or step until the current group is known. The UART
    // can finish sending a group key before the DMM sends a reading for its new function.
    const bool f2Priority = (keys & Keypad::F2) && prefs_.meter.f2Priority;
    if ((prefs_.meterRememberFunction || f2Priority) && data_.dmmFunctionPending()) {
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgMeasurementCommandBusy), now);
        return;
    }
    using F = dmm::Function;
    const auto origin = meterMode();
    const auto current = origin.function;
    dmm::CommandGroup group = dmm::CommandGroup::Voltage;
    if (keys & Keypad::F2) group = dmm::CommandGroup::ResistanceGroup;
    if (keys & Keypad::F3) group = dmm::CommandGroup::Current;
    if (keys & Keypad::F4)
        group = meter.latest().currentInput ? dmm::CommandGroup::Milliamps : dmm::CommandGroup::Millivolts;
    // F2 priority (GitHub #521): entering the F2 group from another key's starts on the chosen function,
    // over Remember function; F2 within its group steps as always. The DMM confirms the switch.
    if (f2Priority && group == dmm::CommandGroup::ResistanceGroup && current != F::Unknown && dmm::Functions::group(current) != group) {
        const auto chosen = F(unsigned(F::Resistance) + prefs_.meter.f2Priority - 1);
        if (!meterFunctionChosen(data_.selectDmmFunction(chosen), origin, now))
            view_.notify(Tooltip::Unavailable, tr(TextId::MsgMeasurementCommandBusy), now);
        return;
    }
    // With Remember function on, entering another key's group returns to the function last used there (GitHub #228).
    if (prefs_.meterRememberFunction && current != F::Unknown && dmm::Functions::group(current) != group) {
        // Confirm the switch even when returning to the first function. A raw group key only
        // confirms transmission, and a later packet can still report the previous group.
        static constexpr F first[] = {F::VoltageDc, F::Resistance, F::CurrentDc, F::MillivoltsDc, F::MilliampsDc};
        const F last = recalledMeterFunction(meterGroupLast_[unsigned(group)]);
#if defined(OPENOSC_LITE)
        const bool usable = last != F::Unknown;
#else
        const bool usable = last != F::Unknown && (last != F::Temperature || prefs_.meter.temperature.configured());
#endif
        if (!meterFunctionChosen(data_.selectDmmFunction(usable ? last : first[unsigned(group)]), origin, now))
            view_.notify(Tooltip::Unavailable, tr(TextId::MsgMeasurementCommandBusy), now);
        return;
    }
    if ((keys & Keypad::F4) && meter.latest().sequence && !meter.latest().currentInput) {
#if defined(OPENOSC_LITE)
        const auto next = current == F::MillivoltsDc ? F::MillivoltsAc : F::MillivoltsDc;
        if (!meterFunctionChosen(data_.selectDmmFunction(next), origin, now)) view_.notify(Tooltip::Unavailable, tr(TextId::MsgMeasurementCommandBusy), now);
#else
        const bool temperature = current == F::MillivoltsAc && prefs_.meter.f4.temperature;
        const bool needsJunction = temperature && !prefs_.meter.temperature.configured();
        auto next = F::MillivoltsDc;
        if (current == F::MillivoltsDc) next = F::MillivoltsAc;
        if (temperature && !needsJunction) next = F::Temperature;
        if (!meterFunctionChosen(data_.selectDmmFunction(next), origin, now)) view_.notify(Tooltip::Unavailable, tr(TextId::MsgMeasurementCommandBusy), now);
        else if (needsJunction) view_.notify(Tooltip::Usage, tr(TextId::MsgThermocoupleSetManualJunctionInMenu), now);
        else if (next == F::Temperature) notifyJunctionWindow(now);
#endif
        return;
    }
    if ((keys & Keypad::F4) && meter.latest().sequence && meter.latest().currentInput) {
        auto next = F::MilliampsDc;
        if (current == F::MilliampsDc) next = F::MilliampsAc;
#if !defined(OPENOSC_LITE)
        else if (current == F::MilliampsAc && prefs_.meter.f4.currentLoop) next = F::CurrentLoop;
#endif
        if (!meterFunctionChosen(data_.selectDmmFunction(next), origin, now)) view_.notify(Tooltip::Unavailable, tr(TextId::MsgMeasurementCommandBusy), now);
        return;
    }
#if defined(OPENOSC_LITE)
    if (!meterFunctionChosen(data_.sendDmmGroup(group), origin, now))
#else
    // An RTD's temperature already reads resistance: the raw key would step past it (GitHub #641).
    const bool shownByRtd = current == F::Temperature && group == dmm::Functions::group(dmm::Functions::identify(meter.latest()));
    if (!meterFunctionChosen(shownByRtd ? data_.selectDmmFunction(F::Resistance) : data_.sendDmmGroup(group), origin, now))
#endif
        view_.notify(Tooltip::Unavailable, tr(TextId::MsgMeasurementCommandBusy), now);
}
bool ApplicationController::selectSavedMeterFunction() {
    return data_.selectDmmFunction(recalledMeterFunction(dmm::Function(prefs_.meterFunction)));
}
// A hidden overlay stays active until the next function change. Never recall it automatically.
dmm::Function ApplicationController::recalledMeterFunction(dmm::Function function) const {
    using F = dmm::Function;
#if defined(OPENOSC_LITE)
    if (function == F::Temperature) return F::MillivoltsDc;
    if (function == F::CurrentLoop) return F::MilliampsDc;
#else
    if (function == F::Temperature && !prefs_.meter.f4.temperature) return F::MillivoltsDc;
    if (function == F::CurrentLoop && !prefs_.meter.f4.currentLoop) return F::MilliampsDc;
#endif
    return function;
}
// The function the DMM reports now, as its screen tells it apart (Temperature for a thermocouple reading,
// CurrentLoop for the 4-20 mA overlay on mA DC).
MeterFunctionPopup::Mode ApplicationController::meterMode() const {
    const auto &meter = data_.meter();
    const auto &latest = meter.latest();
    if (!latest.sequence) return {};
    return {meter.functionOf(latest), dmm::Functions::vfc(latest)};
}
// An F1-F4 command: accepted, it waits for the function the DMM reports (GitHub #395), with the DMM's Adjustment
// pop-ups on (GitHub #418).
// A press in a burst keeps the pop-up the earlier presses armed (meterCommand cancels it for every other command).
bool ApplicationController::meterFunctionChosen(bool accepted, MeterFunctionPopup::Mode origin, uint32_t now) {
    const auto burst = meterFunctionPopup_;
    if (!meterCommand(accepted)) return false;
    if (!prefs_.meterAdjustmentPopups) return true;
    meterFunctionPopup_ = burst;
    if (!burst.armed()) { meterPopupRestarts_ = data_.dmmRestarts(); meterPopupReselects_ = data_.dmmReselects(); }
    meterFunctionPopup_.arm(origin, data_.meter().latest().sequence, now);
    return true;
}
// Each loop pass (serviceInstruments): the pending pop-up is dropped once the DMM screen is left (a panel,
// the settings, Remote, another mode), the setting is off, the DMM stopped or restarted, or its function
// was reselected; otherwise it is shown when the DMM settles on another function.
void ApplicationController::serviceMeterFunctionPopup(uint32_t now) {
    if (!meterFunctionPopup_.armed()) return;
    if (!meterRangeContext() || !prefs_.meterAdjustmentPopups || !data_.meterEnabled() ||
        shutdown_ != Shutdown::None || recoveryPending_ ||
        data_.dmmRestarts() != meterPopupRestarts_ || data_.dmmReselects() != meterPopupReselects_) {
        meterFunctionPopup_.cancel();
        return;
    }
    if (shots_.busy()) return; // Wait for the screenshot to finish before changing the screen.
    const auto mode = meterMode();
    if (!meterFunctionPopup_.confirm(data_.dmmSelectionStatus(), data_.dmmFunctionPending(), mode,
                                     data_.meter().latest().sequence, now)) return;
    char value[48];
#if defined(OPENOSC_LITE)
    const char *name = ui::MeterText::functionName(mode.function, dmm::TemperatureSensor::Thermocouple);
#else
    const char *name = mode.function == dmm::Function::CurrentLoop
        ? tr(prefs_.meter.currentLoop.zeroBased() ? TextId::CurrentLoopZeroRow : TextId::CurrentLoopRow)
        : ui::MeterText::functionName(mode.function, prefs_.meter.temperature.sensor);
#endif
    std::snprintf(value, sizeof value, "%s%s", name, mode.vfc ? " VFC" : "");
    view_.showAdjustment(tr(TextId::MeterMeasurement), value, now);
}
// AUTO/RANGE qualified press (~50 ms): the factory's 20 20 (703S 08044274, 706S 08044BE4) opens the
// stroke; busy: said once here, its release and hold then do nothing. Not on another screen or panel,
// in Remote or without ranges.
bool ApplicationController::meterRangeContext() const {
    return !remote_ && uiReady_ && panel_ == Panel::None && !state_.settingsOpen && state_.mode == MeasurementMode::Multimeter;
}
void ApplicationController::meterRangePress(uint32_t now) {
    if (!meterRangeContext() || !data_.dmmRanged()) return;
    if (!meterCommand(data_.pressDmmRange())) view_.notify(Tooltip::Unavailable, tr(TextId::MsgRangeCommandBusy), now);
}
// The physical AUTO/RANGE in the DMM as the factory's KEY5 (KeyGestures' own events, 703S 080459F4 /
// 706S 08046390): the qualified press its 20; the release within 500 ms its 21 (slot0 080442B8 /
// 08044C28); a later release nothing (the factory's long flag); each hold, 2 s and every 2 s held, a
// 22 (slot2 0804423C / 08044BAC). One open stroke at a time; without it (its press refused, a wake took
// the key) release and hold do nothing.
void ApplicationController::meterRangeKeys(const KeyEvents &events, uint32_t now) {
    constexpr uint32_t Key = Keypad::AutoRange;
    serviceMeterRange();
    if (events.press & Key) meterRangePress(now);
    if (!data_.dmmRangeOpen()) return;
    if (events.holdRepeat & Key) data_.holdDmmRange();
    if (events.release & Key) data_.releaseDmmRange(true);
    else if (events.releaseLate & Key) data_.releaseDmmRange(false);
}
// When the DMM screen no longer has AUTO/RANGE (a panel or the settings opened, Remote, another
// screen, no UI) its open stroke is closed at once: within the factory's window its 21, later nothing
// (DataAccess::closeDmmRange). Every loop pass (serviceInstruments, before the key events) and before
// each KEY5 event, so no release or hold has to come first.
void ApplicationController::serviceMeterRange() {
    if (data_.dmmRangeOpen() && !meterRangeContext()) data_.closeDmmRange();
}
// The DMM panel as the instrument and the preferences have it now.
ui::MeterProperties ApplicationController::meterProperties() const {
    const auto &meter = data_.meter();
#if defined(OPENOSC_LITE)
    return ui::MeterProperties(meter.displayed(), prefs_.meter.display, prefs_.meter.statistics, meter.relative().active() || meter.latest().peerRelative,
                               prefs_.meter.face, prefs_.meter.palette, &activeTheme())
        .barGraph(prefs_.meter.bar).barUnit(prefs_.meter.barUnit).voltageWarning(prefs_.meter.voltageWarning.enabled).diodeTones(prefs_.meter.diodeTones)
        .readingLarge(prefs_.meter.largeReading).rememberFunction(prefs_.meterRememberFunction).f2Priority(prefs_.meter.f2Priority)
        .tonesSilent(diodeTonesSilent());
#else
    const auto &session = data_.meterSession();
    return ui::MeterProperties(meter.displayed(),prefs_.meter.display,prefs_.meter.statistics,
        meter.relative().active() || meter.latest().peerRelative,
        data_.meterLogger().active(),data_.meterSerial().enabled(),data_.generator().enabled(),
        prefs_.meter.readingFace(), prefs_.meter.shownPalette(), &activeTheme(), prefs_.meter.hold.mode)
        .barGraph(prefs_.meter.bar).barUnit(prefs_.meter.barUnit).temperature(prefs_.meter.temperature).mcuJunction(meter.mcuJunction())
        .session(session.recording(), session.recording() ? uint32_t(session.log().elapsedUs(data_.nowUs()) / 1000000) : 0)
        .voltageWarning(prefs_.meter.voltageWarning.enabled).currentLoop(prefs_.meter.currentLoop).clamp(prefs_.meter.clamp).dbm(prefs_.meter.dbm()).diodeTones(prefs_.meter.diodeTones)
        .readingLarge(prefs_.meter.largeReading).rememberFunction(prefs_.meterRememberFunction).f2Priority(prefs_.meter.f2Priority).f4(prefs_.meter.f4)
        .tonesSilent(diodeTonesSilent()).qc(qc_.enabled);
#endif
}
// The open DMM panel after the instrument changed on its own (output stopped, logging ended, new function).
void ApplicationController::refreshMeterPanel() {
    if (panel_ != Panel::Meter) return;
    meterEditor_ = meterProperties();
    view_.properties(meterMenu_, navigator_);
}
#if !defined(OPENOSC_LITE)
// Measurement > Temperature: the line over its rows follows the reading with the offset being edited (GitHub #608).
// The page is drawn again only when that line changes.
void ApplicationController::showTemperatureLine(const dmm::Result &reading, DataStatus status) {
    if (panel_ != Panel::Meter || meterMenu_.page() != ui::MeterMenu::Page::Temperature) return;
    if (meterEditor_.reading(reading, status, data_.meter().temperatureSettings().offsetDeciC)) view_.properties(meterMenu_, navigator_);
}
// The theme in force and the DMM cards' colour, as MeterScreen styles with: Default/Base show the real base.
ui::MeterAppearanceProperties ApplicationController::meterAppearance() const {
    const auto &theme = activeTheme();
    const uint32_t cards = theme.elements[unsigned(MeasurementMode::Multimeter)][unsigned(ElementId::Parameters)].color;
    return ui::MeterAppearanceProperties(prefs_.meter.palette, prefs_.meter.face, prefs_.meter.appearance,
                                         appearanceEditor_.element(), &theme, cards, prefs_.meter.hybrid());
}
#endif
void ApplicationController::meterPanelKeys(uint32_t keys, uint32_t now) {
    if (!keys || meterMenuShortcut(keys)) return;
    using Outcome = ui::PropertyNavigator::Outcome;
    using Row = ui::MeterProperties::Row;
    // F2 Digits' size list (a host's write may have closed it already: then the page stays).
    const bool digits = meterDigitsShortcut_ && navigator_.mode() == ui::PropertyNavigator::Mode::Choice;
    meterDigitsShortcut_ = digits;
    const auto outcome = navigator_.keys(keys, meterMenu_);
    const unsigned row = navigator_.row(), field = meterMenu_.map(row);
    if (outcome == Outcome::Changed) meterChanged(field, now);
    // Its size taken or cancelled: the first page again on the row it was left from.
    if (digits && navigator_.mode() == ui::PropertyNavigator::Mode::Browse) {
        meterDigitsShortcut_ = false;
        openMeterMenu(ui::MeterMenu::Page::Root, meterRootEntry_);
        return;
    }
    if (outcome == Outcome::Back) { backMeterMenu(); return; }
    if (outcome == Outcome::Open) {
        ui::MeterMenu::Page page;
        if (meterMenu_.opensGroup(row, page)) {
            if (meterMenu_.page() == ui::MeterMenu::Page::Root) meterRootEntry_ = uint8_t(meterMenu_.entry(row));
            openMeterMenu(page);
            return;
        }
#if !defined(OPENOSC_LITE)
        const auto entry = meterMenu_.entry(row);
        if (entry == ui::MeterMenu::QcCheck) { if (meterMenu_.page() == ui::MeterMenu::Page::Root) meterRootEntry_ = uint8_t(entry); openMeterQc(false); return; }
        if (entry == ui::MeterMenu::SavedSessions || entry == ui::MeterMenu::CsvFiles) {
            sessionsFromLogging_ = true;
            openSessions(now, entry == ui::MeterMenu::CsvFiles ? dmm::LogFileKind::Csv : dmm::LogFileKind::Session);
            if (panel_ == Panel::Sessions) return;
            sessionsFromLogging_ = false; // Not opened (said): the page stays.
        }
#endif
        switch (field) {
#if !defined(OPENOSC_LITE)
        case Row::Layout: openMeterLayout(); return;
        case Row::SessionLog: openMeterLog(); return;
        case Row::Hold:
            holdEditor_ = ui::MeterHoldProperties(prefs_.meter.hold);
            openPanel(Panel::MeterHold, holdEditor_);
            return;
#endif
        case Row::VoltageWarning:
            warningEditor_ = meterVoltageWarning();
            openPanel(Panel::MeterVoltageWarning, warningEditor_);
            return;
#if !defined(OPENOSC_LITE)
        case Row::CurrentLoop:
            currentLoopEditor_ = meterCurrentLoop();
            openPanel(Panel::MeterCurrentLoop, currentLoopEditor_);
            return;
        case Row::Appearance: // Customize: its own list, over the base the panel shows.
            appearanceEditor_ = meterAppearance();
            openPanel(Panel::MeterAppearance, appearanceEditor_);
            return;
#endif
        default: break;
        }
    }
    if (outcome == Outcome::Activate && field == Row::ResetStatistics) data_.meter().resetStatistics();
    view_.properties(meterMenu_, navigator_);
}
void ApplicationController::openMeterMenu(ui::MeterMenu::Page page, unsigned entry) {
    meterDigitsShortcut_ = false;
    meterEditor_ = meterProperties();
#if defined(OPENOSC_LITE)
    meterMenu_.page(page);
#else
    meterMenu_.page(page, meterMode().function);
#endif
    openPanel(Panel::Meter, meterMenu_, entry == ui::MeterMenu::None ? 0 : meterMenu_.row(entry));
}
void ApplicationController::backMeterMenu() {
    using Page = ui::MeterMenu::Page;
    const Page page = meterMenu_.page();
    if (page == meterSettingsPage_) { // Opened from Settings: back there, on the row that opened it.
        meterSettingsPage_ = Page::Count;
        returnToSettings();
        return;
    }
    if (page == Page::Root) { closePanel(); return; }
    openMeterMenu(Page::Root, meterRootEntry_);
}
bool ApplicationController::atMeterMenuRoot() const {
    return panel_ == Panel::Meter && meterMenu_.page() == ui::MeterMenu::Page::Root && !meterDigitsShortcut_ &&
           navigator_.mode() == ui::PropertyNavigator::Mode::Browse;
}
#if defined(OPENOSC_LITE)
// F2 Digits opens Reading digits size's list at once (Appearance has the same field), its end returns to the first page.
#else
// F1 Log opens Logging; F2 Digits opens Reading digits size's list at once (Appearance has the same
// field), its end returns to the first page. Neither starts a record.
#endif
bool ApplicationController::meterMenuShortcut(uint32_t keys) {
#if defined(OPENOSC_LITE)
    if (!(keys & Keypad::F2) || !atMeterMenuRoot()) return false;
#else
    if (!(keys & (Keypad::F1 | Keypad::F2)) || !atMeterMenuRoot()) return false;
#endif
    meterRootEntry_ = uint8_t(meterMenu_.entry(navigator_.row()));
#if !defined(OPENOSC_LITE)
    if (keys & Keypad::F1) { openMeterMenu(ui::MeterMenu::Page::Logging); return true; }
#endif
    openMeterMenu(ui::MeterMenu::Page::Appearance, ui::MeterProperties::ReadingSize);
    navigator_.keys(Keypad::Menu, meterMenu_); // Its list of sizes, on the size in force.
    meterDigitsShortcut_ = navigator_.mode() == ui::PropertyNavigator::Mode::Choice;
    view_.properties(meterMenu_, navigator_);
    return true;
}
void ApplicationController::meterSoftKeys(ui::SoftKeys &keys) const {
    if (!atMeterMenuRoot()) return;
#if !defined(OPENOSC_LITE)
    keys.keys[0] = {TextId::MeterKeyLog, data_.meterSession().recording() ? ui::TextRef("REC") : ui::TextRef(""), true};
#endif
    keys.keys[1] = {TextId::MeterKeyDigits, prefs_.meter.largeReading ? TextId::ReadingLarge : TextId::ReadingNormal, true};
}
void ApplicationController::openMeterAppearanceFromSettings() {
    state_.settingsOpen = false;
    meterSettingsPage_ = ui::MeterMenu::Page::Appearance;
    openMeterMenu(ui::MeterMenu::Page::Appearance);
}
void ApplicationController::openMeterFunctionsFromSettings() {
    state_.settingsOpen = false;
    meterSettingsPage_ = ui::MeterMenu::Page::FunctionKeys;
    openMeterMenu(ui::MeterMenu::Page::FunctionKeys);
}
#if !defined(OPENOSC_LITE)
// Appearance: every committed choice and reset is taken at once and saved; the reading, range,
// REL, HOLD and statistics are untouched (only MeterScreen's style changes). Back: the DMM panel.
// The preferences keep the editor's Custom look and its preset (GitHub #68): Hybrid and Custom
// switch without losing the Custom one; a reset says what it did.
void ApplicationController::meterAppearanceKeys(uint32_t keys, uint32_t now) {
    if (!keys) return;
    using Outcome = ui::PropertyNavigator::Outcome;
    const auto outcome = navigator_.keys(keys, appearanceEditor_);
    if (outcome == Outcome::Back) {
        openMeterMenu(ui::MeterMenu::Page::Appearance, ui::MeterProperties::Appearance);
        return;
    }
    if (outcome == Outcome::Activate) { // A reset may drop the R/G/B rows: the action keeps its selection at its new index.
        const auto action = appearanceEditor_.at(navigator_.row());
        const char *done = appearanceEditor_.reset(action);
        navigator_.reset(appearanceEditor_.index(action));
        if (done) view_.notify(Tooltip::Done, done, now);
    }
    if (outcome == Outcome::Changed || outcome == Outcome::Activate) applyMeterAppearance(appearanceEditor_, now);
    view_.properties(appearanceEditor_, navigator_);
}
// The DMM look (Appearance's keys, SYST:DMM:CONT LOOK...): the preset and the Custom look, saved when they changed.
void ApplicationController::applyMeterAppearance(const ui::MeterAppearanceProperties &e, uint32_t now) {
    auto &meter = prefs_.meter;
    const uint32_t preset = e.hybrid() ? MeterPreferences::HybridPreset : MeterPreferences::CustomPreset;
    if (meter.preset != preset || meter.palette != e.palette() || meter.face != e.face() || meter.appearance != e.appearance()) {
        meter.palette = e.palette(); meter.face = e.face(); meter.appearance = e.appearance(); meter.preset = preset;
        changed(now); dataRefresh_ = true;
    }
}
// A tooltip when the junction in effect is outside the window of the selected thermocouple type.
void ApplicationController::notifyJunctionWindow(uint32_t now) {
    const auto &temperature = prefs_.meter.temperature;
    if (!temperature.junctionOutsideWindow(data_.meter().mcuJunction())) return;
    const auto window = dmm::Thermocouple::junctionWindow(temperature.type);
    char type[4], text[96];
    meterEditor_.optionName(ui::MeterProperties::ThermocoupleType, unsigned(temperature.type), type, sizeof type);
    i18n::format<TextId::MsgTypeJunction>(text, sizeof text, type, i18n::Integer(long(window.from)), i18n::Integer(long(window.to)));
    view_.notify(Tooltip::Usage, text, now);
}
#endif
// A choice in the DMM panel, taken at once: only the row that was changed. A look (Display, colours,
// digits, Statistics) sets its preference and sends nothing: the panel's snapshot of Range, REL, log
// and serial (from when it opened, or a HOLD's reading) is never compared with the instrument then.
// Range, REL, log and serial apply that one choice; what is refused is said and the panel shows the
// instrument as it is.
bool ApplicationController::meterChanged(unsigned row, uint32_t now) {
    using Row = ui::MeterProperties::Row;
    const auto &meter=data_.meter();
    const auto refused = [&](Tooltip kind, const char *why) { view_.notify(kind, why, now); meterEditor_ = meterProperties(); return false; };
    switch (row) {
    case Row::Range: // Already so: nothing (not even the hold mode's window restarts).
        if (meterEditor_.automatic() != (meter.latest().range == dmm::RangeMode::Auto) &&
            !meterCommand(data_.setDmmAuto(meterEditor_.automatic())))
            return refused(Tooltip::Unavailable, tr(TextId::MsgRangeCommandBusy));
        return true;
    case Row::Relative: // A REL command restarts the statistics: only when it changes REL.
        if (meterEditor_.relative() != (meter.relative().active() || meter.latest().peerRelative) &&
            !data_.relativeMeter(meterEditor_.relative()))
            return refused(Tooltip::Unavailable, tr(TextId::MsgRelNeedsAValidCurrentReading));
        return true;
#if !defined(OPENOSC_LITE)
    case Row::Logging: {
        auto &logger=data_.meterLogger();
        if (meterEditor_.logging() == logger.active()) return true;
        if (logger.active()) logger.finish();
        else if (!logger.begin(1024*1024)) return refused(Tooltip::Critical, tr(TextId::MsgCannotStartCsvLogging));
        return true;
    }
    case Row::SerialOutput:
        if (meterEditor_.serial() == data_.meterSerial().enabled()) return true;
        if (!data_.serialMeter(meterEditor_.serial())) return refused(Tooltip::Unavailable, tr(TextId::MsgSerialOutputBusyTurnGenOff));
        serialWatched_=data_.meterSerial().enabled();
        return true;
#endif
    case Row::Display: prefs_.meter.display=meterEditor_.display(); break;
    case Row::Statistics: // Turning it on leaves the Statistics display (MeterProperties::choose).
        prefs_.meter.statistics=meterEditor_.statistics(); prefs_.meter.display=meterEditor_.display(); break;
    case Row::BarGraph: prefs_.meter.bar=meterEditor_.barGraph(); break;
    case Row::BarUnit: prefs_.meter.barUnit=meterEditor_.barUnit(); break;
    case Row::ReadingSize: prefs_.meter.largeReading=meterEditor_.readingLarge(); break;
    case Row::RememberFunction: prefs_.meterRememberFunction=meterEditor_.rememberFunction(); break;
#if !defined(OPENOSC_LITE)
    case Row::F4Temperature: case Row::F4CurrentLoop: prefs_.meter.f4 = meterEditor_.f4(); break;
#endif
    case Row::F2Priority: prefs_.meter.f2Priority=uint8_t(meterEditor_.f2Priority()); break;
#if !defined(OPENOSC_LITE)
    case Row::CurrentClamp: // The same clamp again restarts nothing.
        prefs_.meter.clamp = meterEditor_.clamp();
        data_.meter().configureClamp(prefs_.meter.clamp);
        meterEditor_ = meterProperties(); // The reading's quantity changed with it.
        break;
    case Row::DbmReference: prefs_.meter.dbm(meterEditor_.dbm()); break;
    case Row::DbmCustom: // Entering a value also puts it in force.
        meterEditor_.choose(Row::DbmReference, dmm::DbmReference::PresetCount);
        prefs_.meter.dbm(meterEditor_.dbm());
        meterEditor_ = meterProperties();
        break;
#endif
    case Row::DiodeTones:
        if (!ui::MeterProperties::Features.diodeTones || meterEditor_.diodeTones() == prefs_.meter.diodeTones) return true;
        prefs_.meter.diodeTones = meterEditor_.diodeTones();
        if (prefs_.meter.diodeTones && diodeTonesSilent()) view_.notify(Tooltip::Usage, tr(TextId::MsgDiodeTonesNeedModule), now);
        break;
#if defined(OPENOSC_LITE)
    case Row::Digits: prefs_.meter.face = meterEditor_.face(); break;
    case Row::Colors: prefs_.meter.palette = meterEditor_.palette(); break;
#else
    // Base digits and colours: a manual edit of the look in force (while Hybrid shows, the Custom look
    // starts from it, MeterPreferences::custom); the value in force again changes nothing.
    // Base digits is the digits' face: it also clears a Reading font override (Hybrid's IBM, kept by
    // custom()), which would otherwise win over it.
    case Row::Digits:
        if (meterEditor_.face() == prefs_.meter.readingFace()) return true;
        prefs_.meter.custom(); prefs_.meter.face=meterEditor_.face();
        prefs_.meter.appearance[MeterRole::Reading].font = MeterRoleStyle::Inherit; break;
    case Row::Colors:
        if (meterEditor_.palette() == prefs_.meter.shownPalette()) return true;
        prefs_.meter.custom(); prefs_.meter.palette=meterEditor_.palette(); break;
    case Row::TemperatureSensor: case Row::ThermocoupleType: case Row::JunctionSource: case Row::ColdJunction:
    case Row::LeadResistance: case Row::TemperatureOffset: case Row::TemperatureUnit:
        meterTemperatureSettings(meterEditor_.temperature(), now);
        meterEditor_ = meterProperties();
        notifyJunctionWindow(now);
        return true;
#endif
    default: return true;
    }
    changed(now); dataRefresh_=true;
    return true;
}
} // namespace openosc
