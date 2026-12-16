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
// Each mode's keys, tapped then held, where the saved shortcuts do not decide (Scope's F2/F4 holds, AUTO).
// The F keys held do nothing in the DMM and the generator (KeyGestures' long press goes unused there);
// MENU held is Settings, HOLD/SAVE held a screenshot and REL held the power-off everywhere (onKeys).
constexpr Action Scope[KeyGuide::Rows] = {
    {T::KeyGuideScale}, {T::HoldProbeOrMath}, {T::CardPosition}, {T::Count}, {T::CardTrigger}, {T::HoldPretriggerAndLevel},
    {T::CardAnalyze}, {T::Count}, {T::WakeMeter}, {T::SettingsGenerator}, {T::KeyGuideCardMenu}, {T::SettingsPath},
    {T::Count, "RUN / HOLD"}, {T::KeyGuideScreenshot}, {T::KeyGuideNextReadings}, {T::ConfirmPowerOff}, {T::Count}, {T::Count}};
constexpr Action Meter[KeyGuide::Rows] = {
    {T::Count, "V DC / AC"}, {T::NoneValue}, {T::KeyGuideDmmResistance}, {T::NoneValue}, {T::Count, "A DC / AC"}, {T::NoneValue},
    {T::KeyGuideDmmLow}, {T::NoneValue}, {T::WakeScope}, {T::SettingsGenerator}, {T::MeterMeasurement}, {T::SettingsPath},
    {T::KeyGuideHoldReading}, {T::KeyGuideScreenshot}, {T::KeyGuideRelStop}, {T::ConfirmPowerOff}, {T::MeterRangeRow}, {T::RangeAuto}};
constexpr Action Generator[KeyGuide::Rows] = {
    {T::Wave}, {T::NoneValue}, {T::Frequency}, {T::NoneValue}, {T::CardParameters}, {T::NoneValue},
    {T::CardOutput}, {T::NoneValue}, {T::WakeScope}, {T::WakeMeter}, {T::Frequency}, {T::SettingsPath},
    {T::CardOutput}, {T::KeyGuideScreenshot}, {T::NoneValue}, {T::ConfirmPowerOff}, {T::NoneValue}, {T::NoneValue}};
constexpr T Resets[] = {T::ResetHomeView, T::ResetZoomPan};
constexpr T Shortcuts[] = {T::ShortcutCursorSettings, T::ShortcutMeasurements, T::ShortcutAcquisition,
                           T::SettingsRecordMemory, T::SettingsInterleaveCh1};
static_assert(sizeof Resets / sizeof *Resets == unsigned(ScopeKeys::Reset::Count) &&
              sizeof Shortcuts / sizeof *Shortcuts == unsigned(ScopeKeys::Shortcut::Count));
// The Scope's rows the saved shortcuts decide (scopeHoldKeys, scopeAutoKeys).
Action scopeShortcut(unsigned row, const ScopeKeys &keys) {
    const bool quick = keys.automatic == ScopeKeys::Auto::Quick;
    switch (row) {
    case 2 * unsigned(Key::F2) + 1: return {KeyGuide::resetName(keys.reset)};
    case 2 * unsigned(Key::F4) + 1: return {KeyGuide::shortcutName(keys.destination())};
    case 2 * unsigned(Key::Auto): return {quick ? T::KeyGuideAutoSetup : T::AnalyzeResetPan};
    case 2 * unsigned(Key::Auto) + 1: return {quick ? T::ScopeZoomAndPan : T::KeyGuideAutoSetup};
    default: return Scope[row];
    }
}
} // namespace
void KeyGuide::name(unsigned row, char *output, size_t capacity) {
    const char *label = row < Rows ? Labels[row / 2] : "";
    if (row & 1) i18n::format<T::KeyGuideHold>(output, capacity, label);
    else utf8::copy(output, capacity, label);
}
void KeyGuide::value(unsigned row, MeasurementMode mode, const ScopeKeys &keys, char *output, size_t capacity) {
    if (row >= Rows) { if (capacity) *output = 0; return; }
    const Action action = mode == MeasurementMode::Multimeter ? Meter[row] : mode == MeasurementMode::Generator ? Generator[row]
                        : scopeShortcut(row, keys);
    if (action.raw) utf8::copy(output, capacity, action.raw);
    else i18n::copy(output, capacity, action.id);
}
TextId KeyGuide::modeName(MeasurementMode mode) {
    return mode == MeasurementMode::Multimeter ? T::WakeMeter : mode == MeasurementMode::Generator ? T::SettingsGenerator : T::WakeScope;
}
TextId KeyGuide::resetName(ScopeKeys::Reset reset) { return Resets[unsigned(reset) % unsigned(ScopeKeys::Reset::Count)]; }
TextId KeyGuide::shortcutName(ScopeKeys::Shortcut shortcut) {
    return Shortcuts[unsigned(shortcut) % unsigned(ScopeKeys::Shortcut::Count)];
}
} // namespace openosc::ui
