#pragma once
#include "openosc/settings/preferences.hpp"
#include <ArduinoJson.h>

namespace openosc {
class InstrumentJson {
public:
    static bool parse(JsonObjectConst scope, JsonObjectConst meter, Preferences &output);
    static void encode(JsonObject scope, JsonObject meter, const Preferences &values);
    // A DMM function (a MeterFunctions index) under `key`, as builds before it read it: the 4-20 mA loop
    // (GitHub #276), which they do not have, as mA DC (the input it reads), and the function itself under
    // `exactKey`, which they ignore. Other functions: `key` alone, as before.
    static void writeFunction(JsonObject meter, const char *key, const char *exactKey, unsigned function);
    // Validate the base function as before. Unknown extensions use that base.
    static bool readFunction(JsonObjectConst meter, const char *key, const char *exactKey, uint32_t &function);
};
} // namespace openosc
