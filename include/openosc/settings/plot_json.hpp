#pragma once
#include "openosc/ui/scope/options.hpp"
#include <ArduinoJson.h>

namespace openosc {
class PlotJson {
public:
    static bool parse(JsonObjectConst object,plot::Options& output);
    static void encode(JsonObject object,const plot::Options& options);
private:
    static constexpr const char *Grades[] = {"off", "colors", "mono", "phosphor", "phosphor_auto", "phosphor_soft"};
    static_assert(sizeof Grades / sizeof *Grades == unsigned(plot::Grade::Count));
};
}
