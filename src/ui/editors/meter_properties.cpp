#include "openosc/ui/editors/meter_properties.hpp"
#include "openosc/ui/editors/meter_current_loop_properties.hpp"
#include "openosc/ui/editors/meter_hold_properties.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/measurement/dmm/ranges.hpp"
#include <cstdio>
#include <cstring>
#include "openosc/ui/format/meter.hpp"
#include "openosc/ui/components/meter_style.hpp"
#include "openosc/settings/instrument_preferences.hpp"
#include "openosc/data/decimal.hpp"
#include <algorithm>

namespace openosc::ui {
namespace {
// The Display row lists only the offered displays: these convert between its index and the display.
unsigned displayAt(unsigned index, bool statistics) {
    return statistics && index >= MeterPreferences::StatisticsDisplay ? index + 1 : index;
}
unsigned displayIndex(unsigned display, bool statistics) {
    return statistics && display > MeterPreferences::StatisticsDisplay ? display - 1 : display;
}
} // namespace
PropertyKind MeterProperties::kind(unsigned row) const {
    if (row == Range && !ranged()) return PropertyKind::Info; // Diode, continuity: nothing to choose.
    switch (row) {
    case Range: case Display: case Colors: case Digits: case ThermocoupleType: case JunctionSource: case TemperatureUnit: case ReadingSize:
    case F2Priority: return PropertyKind::Choice;
    case ColdJunction: return PropertyKind::Number;
    case ResetStatistics: return PropertyKind::Action;
    case Appearance: case Layout: case Hold: case VoltageWarning: case CurrentLoop: case SessionLog:
        return PropertyKind::Page; // Own lists (MeterAppearance/MeterHold/MeterVoltageWarning/MeterCurrentLoop/MeterLog/ArrangementProperties).
    default: return PropertyKind::Toggle;
    }
}
TextId MeterProperties::nameId(unsigned row) const {
    using T = TextId;
    static constexpr T names[] = {T::MeterRangeRow, T::AnalyzeDisplay, T::MeterBaseColors, T::MeterBaseDigits, T::SettingsAppearance, T::AnalyzeLayout,
                                  T::MeterStatistics, T::MeterBarGraph, T::MeterBarUnit, T::MeterRelative, T::HoldRow, T::VoltageWarningRow,
                                  T::CurrentLoopRow, T::MeterResetStatistics,
                                  T::MeterCsvLogging, T::MeterSessionLog, T::MeterThermocoupleType, T::MeterJunctionSource, T::MeterManualJunction,
                                  T::MeterTemperatureUnits, T::SettingsReadingDigitsSize, T::MeterRememberFunction, T::MeterF2Priority,
                                  T::MeterSerial, T::MeterDiodeTones};
    static_assert(sizeof names / sizeof *names == Count);
    if (row == CurrentLoop && currentLoop_.zeroBased()) return T::CurrentLoopZeroRow;
    return row < Count ? names[row] : T::Count;
}
unsigned MeterProperties::options(unsigned row) const {
    switch (row) {
    case Range: case TemperatureUnit: case ReadingSize: return 2;
    case F2Priority: return MeterPreferences::F2Priorities;
    case ThermocoupleType: return unsigned(dmm::ThermocoupleType::Count);
    case JunctionSource: return unsigned(dmm::JunctionSource::Count);
    case Display: return MeterPreferences::Displays - (statistics_ ? 1 : 0);
    case Colors: return MeterPreferences::Palettes;
    case Digits: return MeterPreferences::Faces;
    default: return kind(row) == PropertyKind::Toggle ? 2 : 0;
    }
}
unsigned MeterProperties::option(unsigned row) const {
    switch (row) {
    case Range: return automatic() ? 0 : 1;
    case Display: return displayIndex(display_, statistics_);
    case Colors: return palette_;
    case Digits: return face_;
    case Statistics: return statistics_;
    case BarGraph: return bar_;
    case BarUnit: return barUnit_;
    case Relative: return relative_;
    case Logging: return logging_;
    case SerialOutput: return serial_;
    case DiodeTones: return diodeTones_;
    case ReadingSize: return large_;
    case RememberFunction: return remember_;
    case F2Priority: return f2Priority_;
    case ThermocoupleType: return unsigned(temperature_.type);
    case JunctionSource: return unsigned(temperature_.source);
    case TemperatureUnit: return temperature_.fahrenheit;
    default: return 0;
    }
}
void MeterProperties::optionName(unsigned row, unsigned index, char *output, size_t capacity) const {
    static constexpr TextId displays[] = {TextId::MeterPrimary, TextId::MeterStatistics, TextId::MeterTrend, TextId::MeterAnalog};
    switch (row) {
    case Range: i18n::copy(output, capacity, index ? TextId::Manual : TextId::Auto); break;
    case Display: i18n::copy(output, capacity, displays[index < options(row) ? displayAt(index, statistics_) : 0]); break;
    case Colors: std::snprintf(output, capacity, "%s", MeterStyles::paletteName(index)); break;
    case Digits: std::snprintf(output, capacity, "%s", MeterStyles::faceName(index)); break;
    case ThermocoupleType: std::snprintf(output, capacity, "%s", dmm::Thermocouple::letter(dmm::ThermocoupleType(index))); break;
    case JunctionSource: {
        static constexpr TextId sources[] = {TextId::Manual, TextId::JunctionMcuStartup, TextId::JunctionMcuLive};
        i18n::copy(output, capacity, index < options(row) ? sources[index] : TextId::Count);
        break;
    }
    case TemperatureUnit: std::snprintf(output, capacity, "%s", index ? "°F" : "°C"); break;
    case ReadingSize: i18n::copy(output, capacity, index ? TextId::ReadingLarge : TextId::ReadingNormal); break;
    case F2Priority: { // Default, then the F2 group's functions in their order (dmm::Function from Resistance).
        static constexpr TextId priorities[] = {TextId::AppearanceDefault, TextId::FunctionResistance, TextId::FunctionContinuity,
                                                TextId::FunctionDiode, TextId::FunctionCapacitance};
        static_assert(sizeof priorities / sizeof *priorities == MeterPreferences::F2Priorities);
        i18n::copy(output, capacity, index < options(row) ? priorities[index] : TextId::Count);
        break;
    }
    default: PropertyList::optionName(row, index, output, capacity); break;
    }
}
// ", S -40..100" when the junction in effect is outside the window of the selected type, else nothing.
void MeterProperties::windowNote(char *output, size_t capacity) const {
    output[0] = 0;
    if (!temperature_.junctionOutsideWindow(mcuJunction_)) return;
    const auto window = dmm::Thermocouple::junctionWindow(temperature_.type);
    char type[4];
    optionName(ThermocoupleType, unsigned(temperature_.type), type, sizeof type);
    std::snprintf(output, capacity, ", %s %d..%d", type, window.from, window.to);
}
void MeterProperties::value(unsigned row, char *output, size_t capacity) const {
    if (row == Range && !ranged()) i18n::copy(output, capacity, TextId::NoneValue);
    else if (row == Range && result_.range == dmm::RangeMode::Unknown) i18n::copy(output, capacity, TextId::Unknown);
    else if (row == SerialOutput && jackBusy_) i18n::copy(output, capacity, TextId::GeneratorOn);
    else if (row == DiodeTones && diodeTones_ && tonesSilent_) i18n::copy(output, capacity, TextId::MeterTonesNoModule);
    else if (row == Hold) utf8::copy(output, capacity, MeterHoldProperties::modeName(hold_));
    else if (row == VoltageWarning) i18n::copy(output, capacity, warning_ ? TextId::On : TextId::Off);
    else if (row == CurrentLoop) MeterCurrentLoopProperties::summary(currentLoop_, output, capacity);
    else if (row == SessionLog) utf8::copy(output, capacity, session_ ? "REC" : ""); // The recording mark, as on the status bar.
    else if (row == JunctionSource && temperature_.source != dmm::JunctionSource::Manual) {
        const char *source = tr(temperature_.source == dmm::JunctionSource::McuStartup ? TextId::JunctionStartup : TextId::JunctionLive);
        char value[16], note[24];
        windowNote(note, sizeof note);
        if (mcuJunction_ && Decimal::fixed(*mcuJunction_ / 10.0, 1, value, sizeof value)) {
            i18n::format<TextId::JunctionValue>(output, capacity, source, value);
            size_t used = std::strlen(output);
            utf8::append(output, capacity, used, note, std::strlen(note));
        }
        else i18n::format<TextId::JunctionUnknown>(output, capacity, source);
    }
    else if (row == ColdJunction) {
        char value[16]{}, note[24];
        windowNote(note, sizeof note);
        if (temperature_.manualConfigured() && Decimal::fixed(temperature_.junctionCelsius(), 1, value, sizeof value))
            std::snprintf(output, capacity, "%s °C%s", value, temperature_.source == dmm::JunctionSource::Manual ? note : "");
        else i18n::copy(output, capacity, TextId::JunctionSet);
    }
    else PropertyList::value(row, output, capacity);
}
// The choices are taken at once by the controller (meterChanged), one changed row at a time; it
// reports what it could not apply.
bool MeterProperties::choose(unsigned row, unsigned index) {
    if (index >= options(row)) return false;
    if (row == Range && !ranged()) return false;
    switch (row) {
    case Range: result_.range = index ? dmm::RangeMode::Manual : dmm::RangeMode::Auto; break;
    case Display: display_ = displayAt(index, statistics_); break;
    case Colors: palette_ = index; break;
    case Digits: face_ = index; break;
    case Statistics:
        statistics_ = index;
        if (!MeterPreferences::displayOffered(display_, statistics_)) display_ = 0;
        break;
    case BarGraph: bar_ = index; break;
    case BarUnit: barUnit_ = index; break;
    case Relative: relative_ = index; break;
    case Logging: logging_ = index; break;
    case SerialOutput: serial_ = index; break;
    case DiodeTones: diodeTones_ = index; break;
    case ReadingSize: large_ = index != 0; break;
    case RememberFunction: remember_ = index != 0; break;
    case F2Priority: f2Priority_ = uint8_t(index); break;
    case ThermocoupleType: temperature_.type = dmm::ThermocoupleType(index); break;
    case JunctionSource: temperature_.source = dmm::JunctionSource(index); break;
    case TemperatureUnit: temperature_.fahrenheit = index != 0; break;
    default: return false;
    }
    return true;
}
int32_t MeterProperties::number(unsigned row) const {
    return row == ColdJunction ? temperature_.junctionDeciC : 0;
}
void MeterProperties::setNumber(unsigned row, int32_t value) {
    if (row == ColdJunction) temperature_.junctionDeciC = value;
}
void MeterProperties::beginEdit(unsigned row) {
    if (row == ColdJunction && !temperature_.manualConfigured()) setNumber(row, dmm::TemperatureSettings::DefaultJunction);
}
void MeterProperties::adjust(unsigned row, int step) {
    if (row == ColdJunction)
        setNumber(row, std::clamp(number(row) + step, dmm::TemperatureSettings::Minimum, dmm::TemperatureSettings::Maximum));
}
bool MeterProperties::ranged() const { return dmm::Ranges::selectable(dmm::Functions::identify(result_)); }
bool MeterProperties::optionSwatch(unsigned row, unsigned index, uint32_t &rgb) const {
    if (row != Colors || !theme_ || index >= MeterStyles::Schemes) return false;
    const auto palette = MeterStyles::palette(index, *theme_);
    rgb = index == MeterStyles::Amber ? palette.ink : palette.background; // Dark and Amber backgrounds are both near black.
    return true;
}
} // namespace openosc::ui
