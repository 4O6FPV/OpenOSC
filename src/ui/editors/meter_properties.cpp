#include "openosc/ui/editors/meter_properties.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/ui/editors/meter_current_loop_properties.hpp"
#include "openosc/ui/editors/meter_hold_properties.hpp"
#endif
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
#if defined(OPENOSC_LITE)
// The trend's index stays unused: Primary, Statistics (while MIN/MAX/AVG are off), Analog.
unsigned displayAt(unsigned index, bool statistics) {
    if (statistics && index) ++index;
    return index > MeterPreferences::StatisticsDisplay ? unsigned(MeterPreferences::AnalogDisplay) : index;
}
unsigned displayIndex(unsigned display, bool statistics) {
    if (display == MeterPreferences::AnalogDisplay) return statistics ? 1 : 2;
    return display == MeterPreferences::StatisticsDisplay && !statistics;
}
#else
unsigned displayAt(unsigned index, bool statistics) {
    return statistics && index >= MeterPreferences::StatisticsDisplay ? index + 1 : index;
}
unsigned displayIndex(unsigned display, bool statistics) {
    return statistics && display > MeterPreferences::StatisticsDisplay ? display - 1 : display;
}
#endif
} // namespace
PropertyKind MeterProperties::kind(unsigned row) const {
    if (row == Range && !ranged()) return PropertyKind::Info; // Diode, continuity: nothing to choose.
    switch (row) {
#if defined(OPENOSC_LITE)
    case Range: case Display: case Colors: case Digits: case ReadingSize: case F2Priority: return PropertyKind::Choice;
    case ResetStatistics: return PropertyKind::Action;
    case VoltageWarning: return PropertyKind::Page; // Its own list (MeterVoltageWarningProperties).
    case Statistics: case BarGraph: case BarUnit: case Relative: case RememberFunction: case DiodeTones: return PropertyKind::Toggle;
    default: return PropertyKind::Info; // A row this build does not have.
#else
    case Range: case Display: case Colors: case Digits: case TemperatureSensor: case ThermocoupleType: case JunctionSource:
    case TemperatureUnit: case ReadingSize: case F2Priority: case CurrentClamp: case DbmReference: return PropertyKind::Choice;
    case ColdJunction: case LeadResistance: case TemperatureOffset: case DbmCustom: return PropertyKind::Number;
    case ResetStatistics: return PropertyKind::Action;
    case Appearance: case Layout: case Hold: case VoltageWarning: case CurrentLoop: case SessionLog:
        return PropertyKind::Page; // Own lists (MeterAppearance/MeterHold/MeterVoltageWarning/MeterCurrentLoop/MeterLog/ArrangementProperties).
    default: return PropertyKind::Toggle;
#endif
    }
}
TextId MeterProperties::nameId(unsigned row) const {
    using T = TextId;
    static constexpr T names[] = {T::MeterRangeRow, T::AnalyzeDisplay, T::MeterBaseColors, T::MeterBaseDigits, T::SettingsAppearance, T::AnalyzeLayout,
                                  T::MeterStatistics, T::MeterBarGraph, T::MeterBarUnit, T::MeterRelative, T::HoldRow, T::VoltageWarningRow,
                                  T::CurrentLoopRow, T::MeterResetStatistics,
                                  T::MeterCsvLogging, T::MeterSessionLog, T::MeterTemperatureSensor, T::MeterThermocoupleType, T::MeterJunctionSource,
                                  T::MeterManualJunction, T::MeterLeadResistance, T::MeterTemperatureOffset, T::MeterTemperatureUnits, T::SettingsReadingDigitsSize, T::MeterRememberFunction, T::MeterF2Priority,
                                  T::MeterF4Temperature, T::MeterF4Loop, T::MeterCurrentClamp, T::MeterDbmReference, T::MeterDbmCustom,
                                  T::MeterSerial, T::MeterDiodeTones};
    static_assert(sizeof names / sizeof *names == Count);
#if !defined(OPENOSC_LITE)
    if (row == CurrentLoop && currentLoop_.zeroBased()) return T::CurrentLoopZeroRow;
#endif
    return row < Count ? names[row] : T::Count;
}
unsigned MeterProperties::options(unsigned row) const {
    switch (row) {
#if defined(OPENOSC_LITE)
    case Range: case ReadingSize: return 2;
#else
    case Range: case TemperatureUnit: case ReadingSize: return 2;
#endif
    case F2Priority: return MeterPreferences::F2Priorities;
#if !defined(OPENOSC_LITE)
    case CurrentClamp: return dmm::CurrentClamp::Count;
    case DbmReference: return dmm::DbmReference::PresetCount + 1; // The presets, then Custom.
    case TemperatureSensor: return unsigned(dmm::TemperatureSensor::Count);
    case ThermocoupleType: return unsigned(dmm::ThermocoupleType::Count);
    case JunctionSource: return unsigned(dmm::JunctionSource::Count);
#endif
#if defined(OPENOSC_LITE)
    case Display: return statistics_ ? 2 : 3;
    case Colors: return MeterPreferences::Palettes;
    case Digits: return MeterStyles::Faces;
#else
    case Display: return MeterPreferences::Displays - (statistics_ ? 1 : 0);
    case Colors: return MeterPreferences::Palettes;
    case Digits: return MeterPreferences::Faces;
#endif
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
#if !defined(OPENOSC_LITE)
    case Logging: return logging_;
    case SerialOutput: return serial_;
#endif
    case DiodeTones: return diodeTones_;
    case ReadingSize: return large_;
    case RememberFunction: return remember_;
    case F2Priority: return f2Priority_;
#if !defined(OPENOSC_LITE)
    case CurrentClamp: return clamp_;
    case DbmReference: return dbm_.preset();
    case F4Temperature: return f4_.temperature;
    case F4CurrentLoop: return f4_.currentLoop;
    case TemperatureSensor: return unsigned(temperature_.sensor);
    case ThermocoupleType: return unsigned(temperature_.type);
    case JunctionSource: return unsigned(temperature_.source);
    case TemperatureUnit: return temperature_.fahrenheit;
#endif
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
#if !defined(OPENOSC_LITE)
    case TemperatureSensor: // Thermocouple, then the RTDs by their names ("Pt100").
        if (index) std::snprintf(output, capacity, "%s", dmm::Rtd::name(dmm::TemperatureSensor(index)));
        else i18n::copy(output, capacity, TextId::FunctionThermocouple);
        break;
    case ThermocoupleType: std::snprintf(output, capacity, "%s", dmm::Thermocouple::letter(dmm::ThermocoupleType(index))); break;
    case JunctionSource: {
        static constexpr TextId sources[] = {TextId::Manual, TextId::JunctionMcuStartup, TextId::JunctionMcuLive};
        i18n::copy(output, capacity, index < options(row) ? sources[index] : TextId::Count);
        break;
    }
    case TemperatureUnit: std::snprintf(output, capacity, "%s", index ? "°F" : "°C"); break;
#endif
    case ReadingSize: i18n::copy(output, capacity, index ? TextId::ReadingLarge : TextId::ReadingNormal); break;
    case F2Priority: { // Default, then the F2 group's functions in their order (dmm::Function from Resistance).
        static constexpr TextId priorities[] = {TextId::AppearanceDefault, TextId::FunctionResistance, TextId::FunctionContinuity,
                                                TextId::FunctionDiode, TextId::FunctionCapacitance};
        static_assert(sizeof priorities / sizeof *priorities == MeterPreferences::F2Priorities);
        i18n::copy(output, capacity, index < options(row) ? priorities[index] : TextId::Count);
        break;
    }
#if !defined(OPENOSC_LITE)
    case CurrentClamp:
        utf8::copy(output, capacity, index ? dmm::CurrentClamp::name(dmm::CurrentClamp::Scale(index)) : tr(TextId::Off));
        break;
    case DbmReference:
        if (index < dmm::DbmReference::PresetCount) std::snprintf(output, capacity, "%u Ω", unsigned(dmm::DbmReference::Presets[index]));
        else i18n::copy(output, capacity, TextId::MeterDbmCustomChoice);
        break;
#endif
    default: PropertyList::optionName(row, index, output, capacity); break;
    }
}
#if !defined(OPENOSC_LITE)
// ", S -40..100" when the junction in effect is outside the window of the selected type, else nothing.
void MeterProperties::windowNote(char *output, size_t capacity) const {
    output[0] = 0;
    if (!temperature_.junctionOutsideWindow(mcuJunction_)) return;
    const auto window = dmm::Thermocouple::junctionWindow(temperature_.type);
    char type[4];
    optionName(ThermocoupleType, unsigned(temperature_.type), type, sizeof type);
    std::snprintf(output, capacity, ", %s %d..%d", type, window.from, window.to);
}
#endif
void MeterProperties::value(unsigned row, char *output, size_t capacity) const {
    if (row == Range && !ranged()) i18n::copy(output, capacity, TextId::NoneValue);
    else if (row == Range && result_.range == dmm::RangeMode::Unknown) i18n::copy(output, capacity, TextId::Unknown);
#if !defined(OPENOSC_LITE)
    else if (row == SerialOutput && jackBusy_) i18n::copy(output, capacity, TextId::GeneratorOn);
#endif
    else if (row == DiodeTones && diodeTones_ && tonesSilent_) i18n::copy(output, capacity, TextId::MeterTonesNoModule);
#if !defined(OPENOSC_LITE)
    else if (row == Hold) utf8::copy(output, capacity, MeterHoldProperties::modeName(hold_));
#endif
    else if (row == VoltageWarning) i18n::copy(output, capacity, warning_ ? TextId::On : TextId::Off);
#if !defined(OPENOSC_LITE)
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
    else if (row == LeadResistance) { // Ohm, as the DMM's own resistance readings.
        char value[16]{};
        Decimal::fixed(temperature_.leadOhms(), 2, value, sizeof value);
        std::snprintf(output, capacity, "%s Ω", value);
    }
    else if (row == TemperatureOffset) { // Always degC, as the junction: what is added to the reading.
        char value[16]{};
        Decimal::fixed(temperature_.offsetCelsius(), 1, value, sizeof value);
        std::snprintf(output, capacity, "%s%s °C", temperature_.offsetDeciC > 0 ? "+" : "", value);
    }
    else if (row == DbmReference || row == DbmCustom) // Custom in force: its ohms.
        std::snprintf(output, capacity, "%u Ω", unsigned(row == DbmReference ? dbm_.ohms : dbm_.custom));
#endif
    else PropertyList::value(row, output, capacity);
}
#if !defined(OPENOSC_LITE)
void MeterProperties::temperatureLine(char *output, size_t capacity) const {
    const char *function = MeterText::function(result_);
    char value[16];
    if (result_.primary.valid() && result_.primary.quantity == Quantity::Temperature && !result_.peerRelative) {
        const char *unit = dmm::TemperatureUnits::unit(temperature_.fahrenheit);
        const double celsius = result_.primary.si + (temperature_.offsetDeciC - readingOffsetDeciC_) / 10.0;
        if (Decimal::fixed(dmm::TemperatureUnits::display(celsius, unit), 1, value, sizeof value)) {
            std::snprintf(output, capacity, "%s: %s %s", function, value, MeterText::unit(unit));
            return;
        }
    }
    utf8::copy(output, capacity, function);
}
bool MeterProperties::reading(const dmm::Result &result, DataStatus status, int8_t offsetDeciC) {
    if (status == DataStatus::Ok) status = result.primary.status;
    if (result.sequence == result_.sequence && result.primary.si == result_.primary.si &&
        status == result_.primary.status && offsetDeciC == readingOffsetDeciC_) return false;
    char before[TemperatureLineBytes], after[TemperatureLineBytes];
    temperatureLine(before, sizeof before);
    result_ = result;
    result_.primary.status = status;
    readingOffsetDeciC_ = offsetDeciC;
    temperatureLine(after, sizeof after);
    return std::strcmp(before, after) != 0;
}
#endif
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
#if !defined(OPENOSC_LITE)
    case Logging: logging_ = index; break;
    case SerialOutput: serial_ = index; break;
#endif
    case DiodeTones: diodeTones_ = index; break;
    case ReadingSize: large_ = index != 0; break;
    case RememberFunction: remember_ = index != 0; break;
    case F2Priority: f2Priority_ = uint8_t(index); break;
#if !defined(OPENOSC_LITE)
    case CurrentClamp: clamp_ = dmm::CurrentClamp::Scale(index); break;
    case DbmReference: dbm_.choose(index); break;
    case F4Temperature: f4_.temperature = index != 0; break;
    case F4CurrentLoop: f4_.currentLoop = index != 0; break;
    case TemperatureSensor: temperature_.sensor = dmm::TemperatureSensor(index); break;
    case ThermocoupleType: temperature_.type = dmm::ThermocoupleType(index); break;
    case JunctionSource: temperature_.source = dmm::JunctionSource(index); break;
    case TemperatureUnit: temperature_.fahrenheit = index != 0; break;
#endif
    default: return false;
    }
    return true;
}
#if !defined(OPENOSC_LITE)
int32_t MeterProperties::number(unsigned row) const {
    switch (row) {
    case ColdJunction: return temperature_.junctionDeciC;
    case LeadResistance: return temperature_.leadCentiOhms;
    case TemperatureOffset: return temperature_.offsetDeciC;
    case DbmCustom: return dbm_.custom;
    default: return 0;
    }
}
void MeterProperties::setNumber(unsigned row, int32_t value) {
    if (row == ColdJunction) // Beyond 16 bits stays out of range (not configured), never wraps into it.
        temperature_.junctionDeciC = int16_t(std::clamp<int32_t>(value, INT16_MIN, INT16_MAX));
    else if (row == LeadResistance) temperature_.leadCentiOhms = uint8_t(std::clamp<int32_t>(value, 0, UINT8_MAX));
    else if (row == TemperatureOffset)
        temperature_.offsetDeciC = int8_t(std::clamp(value, -dmm::TemperatureSettings::OffsetLimit, dmm::TemperatureSettings::OffsetLimit));
    else if (row == DbmCustom) dbm_.custom = uint16_t(std::clamp<int32_t>(value, dmm::DbmReference::Minimum, dmm::DbmReference::Maximum));
}
void MeterProperties::beginEdit(unsigned row) {
    if (row == ColdJunction && !temperature_.manualConfigured()) setNumber(row, dmm::TemperatureSettings::DefaultJunction);
}
void MeterProperties::adjust(unsigned row, int step) {
    if (row == ColdJunction)
        setNumber(row, std::clamp(number(row) + step, dmm::TemperatureSettings::Minimum, dmm::TemperatureSettings::Maximum));
    else if (row == LeadResistance || row == TemperatureOffset || row == DbmCustom) setNumber(row, number(row) + step); // setNumber clamps.
}
#endif
bool MeterProperties::ranged() const { return dmm::Ranges::selectable(dmm::Functions::identify(result_)); }
bool MeterProperties::optionSwatch(unsigned row, unsigned index, uint32_t &rgb) const {
    if (row != Colors || !theme_ || index >= MeterStyles::Schemes) return false;
    const auto palette = MeterStyles::palette(index, *theme_);
    rgb = index == MeterStyles::Amber ? palette.ink : palette.background; // Dark and Amber backgrounds are both near black.
    return true;
}
} // namespace openosc::ui
