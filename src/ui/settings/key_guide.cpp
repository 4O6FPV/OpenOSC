#include "openosc/ui/settings/key_guide.hpp"
#include "openosc/i18n/utf8.hpp"

namespace openosc::ui {
namespace {
using T = TextId;
using Key = KeyGuide::Key;
// A key's action: a text of the catalog, or a label printed on the instrument (raw, untranslated).
struct Action { T id; const char *raw = nullptr; };
constexpr const char *Labels[] = {"F1", "F2", "F3", "F4", "MODE", "MENU", "HOLD/SAVE", "REL", "AUTO/RANGE"};
static_assert(sizeof Labels / sizeof *Labels == unsigned(Key::Count));
// Each mode's keys, tapped then held, where the saved shortcuts do not decide (Scope's F1-F4 holds, AUTO).
// The F keys held do nothing in the generator (KeyGestures' long press goes unused there); in the DMM the
// key of the function in use turns the QC check on or off (ApplicationController::meterQcHold);
// MENU held is Settings, HOLD/SAVE held a screenshot and REL held the power-off everywhere (onKeys).
constexpr Action Scope[KeyGuide::HoldMode] = {
    {T::KeyGuideScale}, {T::Count}, {T::CardPosition}, {T::Count}, {T::CardTrigger}, {T::Count},
    {T::CardAnalyze}, {T::Count}, {T::WakeMeter}, {T::SettingsGenerator}, {T::KeyGuideCardMenu}, {T::SettingsPath},
    {T::Count, "RUN / HOLD"}, {T::KeyGuideScreenshot}, {T::KeyGuideNextReadings}, {T::ConfirmPowerOff}, {T::Count}, {T::Count}};
constexpr Action Meter[KeyGuide::HoldMode] = {
#if defined(OPENOSC_LITE)
    {T::Count, "V DC / AC"}, {T::NoneValue}, {T::KeyGuideDmmResistance}, {T::NoneValue}, {T::Count, "A DC / AC"}, {T::NoneValue},
    {T::KeyGuideDmmLow}, {T::NoneValue}, {T::WakeScope}, {T::SettingsGenerator}, {T::MeterMeasurement}, {T::SettingsPath},
    {T::KeyGuideHoldReading}, {T::KeyGuideScreenshot}, {T::MeterRelative}, {T::ConfirmPowerOff}, {T::MeterRangeRow}, {T::RangeAuto}};
#else
    {T::Count, "V DC / AC"}, {T::QcTitle}, {T::KeyGuideDmmResistance}, {T::QcTitle}, {T::Count, "A DC / AC"}, {T::QcTitle},
    {T::KeyGuideDmmLow}, {T::QcTitle}, {T::WakeScope}, {T::SettingsGenerator}, {T::MeterMeasurement}, {T::SettingsPath},
    {T::KeyGuideHoldReading}, {T::KeyGuideScreenshot}, {T::KeyGuideRelStop}, {T::ConfirmPowerOff}, {T::MeterRangeRow}, {T::RangeAuto}};
#endif
constexpr Action Generator[KeyGuide::HoldMode] = {
    {T::Wave}, {T::NoneValue}, {T::Frequency}, {T::NoneValue}, {T::CardParameters}, {T::NoneValue},
    {T::CardOutput}, {T::NoneValue}, {T::WakeScope}, {T::WakeMeter}, {T::Frequency}, {T::SettingsPath},
    {T::CardOutput}, {T::KeyGuideScreenshot}, {T::NoneValue}, {T::ConfirmPowerOff}, {T::NoneValue}, {T::NoneValue}};
constexpr Action Shortcuts[] = {
    {T::HoldProbeOrMath}, {T::Count, "AC/DC / MATH"}, {T::ResetHomeView}, {T::ResetZoomPan}, {T::HoldPretriggerAndLevel},
    {T::ShortcutCursorSettings}, {T::ShortcutMeasurements}, {T::ShortcutAcquisition}, {T::SettingsRecordMemory}, {T::Recorder},
    {T::SettingsInterleaveCh1}, {T::AnalyzeDecoder},
#if OPENOSC_PLUGINS
    {T::Plugins},
#endif
};
static_assert(sizeof Shortcuts / sizeof *Shortcuts == unsigned(ScopeKeys::Shortcut::Count));
static_assert(unsigned(Key::F4) + 1 == ScopeKeys::FunctionCount);
void write(Action action, char *output, size_t capacity) {
    if (action.raw) utf8::copy(output, capacity, action.raw);
    else i18n::copy(output, capacity, action.id);
}
Action scopeShortcut(unsigned row, const ScopeKeys &keys) {
    if ((row & 1) && row / 2 < ScopeKeys::FunctionCount) return Shortcuts[unsigned(keys.destination(row / 2))];
    const bool quick = keys.automatic == ScopeKeys::Auto::Quick;
    switch (row) {
    case 2 * unsigned(Key::Auto): return {quick ? T::KeyGuideAutoSetup : T::AnalyzeResetPan};
    case 2 * unsigned(Key::Auto) + 1: return {quick ? T::ScopeZoomAndPan : T::KeyGuideAutoSetup};
    default: return Scope[row];
    }
}
} // namespace
void KeyGuide::name(unsigned row, char *output, size_t capacity) {
    const char *label = row == HoldMode ? "HOLD + MODE" : row < HoldMode ? Labels[row / 2] : "";
    if (row & 1) i18n::format<T::KeyGuideHold>(output, capacity, label);
    else utf8::copy(output, capacity, label);
}
void KeyGuide::value(unsigned row, MeasurementMode mode, const ScopeKeys &keys, char *output, size_t capacity, MeterF4 f4) {
#if defined(OPENOSC_LITE)
    if (row >= HoldMode) { if (capacity) *output = 0; return; }
#else
    if (row == HoldMode) { write({mode == MeasurementMode::Generator ? T::NoneValue : T::Recorder}, output, capacity); return; }
    if (row >= Rows) { if (capacity) *output = 0; return; }
#endif
    const Action action = mode == MeasurementMode::Multimeter ? Meter[row] : mode == MeasurementMode::Generator ? Generator[row]
                        : scopeShortcut(row, keys);
#if defined(OPENOSC_LITE)
    if (action.id == T::KeyGuideDmmLow) utf8::copy(output, capacity, "mV / mA");
#else
    if (action.id == T::KeyGuideDmmLow && !f4.temperature)
        utf8::copy(output, capacity, f4.currentLoop ? "mV / mA / 4-20 mA" : "mV / mA");
#endif
    else write(action, output, capacity);
}
TextId KeyGuide::modeName(MeasurementMode mode) {
    return mode == MeasurementMode::Multimeter ? T::WakeMeter : mode == MeasurementMode::Generator ? T::SettingsGenerator : T::WakeScope;
}
void KeyGuide::shortcutName(unsigned index, char *output, size_t capacity) {
    if (index < ScopeKeys::shortcutCount()) write(Shortcuts[unsigned(ScopeKeys::shortcutAt(index))], output, capacity);
    else if (capacity) *output = 0;
}
} // namespace openosc::ui
