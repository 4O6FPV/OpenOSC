#include "openosc/scpi/engine.hpp"

namespace openosc::scpi {
// PLUGin:PARameter? 1, PLUGin:PARameter 1,2.5. The indices on the wire start at one.
bool Engine::pluginCommand(const Command &c) {
    if (c.header[0] != 'P' && c.header[0] != 'p') return false;
    const char *p = c.argument;
    if (Header::matches(c.header, "PLUGin:ID")) {
        if (!c.query || *p) error(-108, c.query);
        else if (const char *id = backend_.pluginId()) reply("\"%s\"", id);
        else error(-113, true);
        return true;
    }
    PluginField field;
    if (Header::matches(c.header, "PLUGin:PARameter")) field = PluginField::Parameter;
    else if (Header::matches(c.header, "PLUGin:CHANnel")) field = PluginField::Channel;
    else if (Header::matches(c.header, "PLUGin:COUNt")) field = PluginField::Count;
    else if (Header::matches(c.header, "PLUGin:RESult")) field = PluginField::Result;
    else return false;
    if (!c.query && (field == PluginField::Count || field == PluginField::Result)) { error(-108); return true; }
    unsigned index = 0;
    if (field == PluginField::Parameter || field == PluginField::Result) {
        if (!*p) { error(-109, c.query); return true; }
        while (*p >= '0' && *p <= '9') {
            index = index * 10 + unsigned(*p++ - '0');
            if (index > 255) { error(-222, c.query); return true; }
        }
        if (!index) { error(-222, c.query); return true; }
        --index;
        while (*p == ' ') ++p;
        if (!c.query && *p++ != ',') { error(-109); return true; }
    }
    double value = 0;
    if (c.query && *p) { error(-108, true); return true; }
    if (!c.query && !Header::number(p, value)) { error(*p ? -104 : -109); return true; }
    if (const auto e = backend_.pluginField(field, index, !c.query, value)) error(e, c.query);
    else if (c.query) number(value);
    return true;
}
} // namespace openosc::scpi
