#pragma once
#include "openosc/i18n/text_id.hpp"

namespace openosc {
// key: settings.json and session logs; name: the user interface's (localized); unit: the base unit.
struct MeterFunctionInfo { const char* key; i18n::TextId name; const char* unit; };
inline constexpr MeterFunctionInfo MeterFunctions[] = {
    {"voltage_dc", i18n::TextId::FunctionVoltageDc, "V"}, {"voltage_ac", i18n::TextId::FunctionVoltageAc, "V"},
    {"resistance", i18n::TextId::FunctionResistance, "Ohm"}, {"continuity", i18n::TextId::FunctionContinuity, "Ohm"},
    {"diode", i18n::TextId::FunctionDiode, "V"}, {"capacitance", i18n::TextId::FunctionCapacitance, "F"},
    {"current_dc", i18n::TextId::FunctionCurrentDc, "A"}, {"current_ac", i18n::TextId::FunctionCurrentAc, "A"},
    {"millivolts_dc", i18n::TextId::FunctionMillivoltsDc, "mV"}, {"millivolts_ac", i18n::TextId::FunctionMillivoltsAc, "mV"},
    {"milliamps_dc", i18n::TextId::FunctionMilliampsDc, "mA"}, {"milliamps_ac", i18n::TextId::FunctionMilliampsAc, "mA"},
    {"temperature_k", i18n::TextId::FunctionThermocouple, "degC"},
    {"current_loop", i18n::TextId::FunctionCurrentLoop, "mA"}
};
inline constexpr unsigned MeterFunctionCount = sizeof MeterFunctions / sizeof *MeterFunctions;
}
