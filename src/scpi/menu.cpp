// Menus over SCPI (GitHub #333, docs/SCPI_DESKTOP.md): one generic form per menu, so the firmware does
// not grow a header per row. `<menu>? NAME` reads a row, `<menu>:OPTions? NAME[,start]` pages its
// choices' names, `<menu> NAME[,value]` sets it (or runs an action row) through the menu's own list and
// apply path (Backend::menuWrite). ANAL:ACT and BODE:ACT name the actions of Analyze and of the Bode panel.
#include "openosc/scpi/engine.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace openosc::scpi {
namespace {
enum class Profile : uint8_t { Scope, Meter, Any };
struct Route { const char *header; Menu menu; Profile profile; };
constexpr Route Rows[] = {
    {"DISPlay:CONTrol", Menu::Display, Profile::Scope},
    {"CHANnel#:CONTrol", Menu::Channel1, Profile::Scope},
    {"ACQuire:CONTrol", Menu::Acquisition, Profile::Scope},
    {"MEASure:CONTrol", Menu::Measurements, Profile::Scope},
    {"SYSTem:DMM:CONTrol", Menu::Meter, Profile::Meter},
#if !defined(OPENOSC_LITE)
    {"ANALyze:LAYout", Menu::ScopeLayout, Profile::Scope},
    {"SOURce:LAYout", Menu::GeneratorLayout, Profile::Any},
    {"SYSTem:DMM:LAYout", Menu::MeterLayout, Profile::Meter},
    {"ANALyze:COLor", Menu::ScopeColors, Profile::Scope},
    {"BODE:CONTrol", Menu::Bode, Profile::Scope},
#endif
};
constexpr Route Actions[] = {
    {"ANALyze:ACTion", Menu::Analyze, Profile::Scope},
#if !defined(OPENOSC_LITE)
    {"BODE:ACTion", Menu::Bode, Profile::Scope},
#endif
};
constexpr size_t NameBytes = 24;
// The header's route, with :OPTions after a row menu's (options); channel: CHANnel<n>'s n.
template <size_t N> const Route *find(const char *header, const Route (&table)[N], bool *options, unsigned &channel) {
    for (const auto &route : table) {
        if (Header::matches(header, route.header, &channel)) { if (options) *options = false; return &route; }
        if (!options) continue;
        char pattern[40];
        std::snprintf(pattern, sizeof pattern, "%s:OPTions", route.header);
        if (Header::matches(header, pattern, &channel)) { *options = true; return &route; }
    }
    return nullptr;
}
// The row's token from the argument (quoted or not), up to a comma; `rest` after it, or null.
int16_t token(const char *argument, char (&name)[NameBytes], const char *&rest) {
    while (*argument == ' ') ++argument;
    const bool quoted = *argument == '"' || *argument == '\'';
    const char quote = *argument;
    if (quoted) ++argument;
    size_t length = 0;
    while (*argument && *argument != ',' && !(quoted && *argument == quote) && *argument != ' ') {
        const char c = *argument++;
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return -104;
        if (length + 1 >= NameBytes) return -224;
        name[length++] = c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c;
    }
    name[length] = 0;
    if (quoted) { if (*argument != quote) return -104; ++argument; }
    while (*argument == ' ') ++argument;
    if (!length) return -109;
    if (*argument && *argument != ',') return -104;
    rest = *argument == ',' ? argument + 1 : nullptr;
    return 0;
}
// A row's value: a whole number (int32), or ON/OFF for a toggle's 1/0.
int16_t value(const char *text, int32_t &out) {
    while (*text == ' ') ++text;
    if (!*text) return -109;
    double number;
    if (Header::number(text, number)) {
        if (number != std::floor(number) || number < -2147483648.0 || number > 2147483647.0) return -222;
        out = int32_t(number); return 0;
    }
    bool on;
    if (Header::boolean(text, on)) { out = on; return 0; }
    return -104;
}
// A name inside a quoted reply: its own quotes become apostrophes.
void quoted(char *text) { for (; *text; ++text) if (*text == '"') *text = '\''; }
} // namespace
bool Engine::menuQuery(const char *header) {
    unsigned channel = 0; bool options = false;
    return find(header, Rows, &options, channel) != nullptr;
}
bool Engine::menuCommand(const Command &c) {
    unsigned channel = 0; bool options = false;
    const Route *route = find(c.header, Rows, &options, channel);
    const bool action = !route;
    if (action) route = find(c.header, Actions, nullptr, channel);
    if (!route) return false;
    const bool served = route->profile == Profile::Any || (route->profile == Profile::Scope ? scopeRuns() : parallelLatched_ || backend_.multimeter());
    if (!served) return false; // The other profile's command: -113 as before.
    Menu menu = route->menu;
    if (menu == Menu::Channel1) {
        if (channel < 1 || channel > 2) { error(-114, c.query); return true; }
        if (channel == 2) menu = Menu::Channel2;
    }
    if (!action) { menuRows(c, menu, options); return true; }
    char name[NameBytes]; const char *rest = nullptr;
    if (c.query) { error(-113, true); return true; } // Actions have no query form.
    const int16_t parsed = token(c.argument, name, rest);
    if (parsed || rest) { error(parsed ? parsed : -108); return true; }
    bool capture = false;
    const int16_t code = backend_.menuAction(menu, name, capture);
    if (capture) preambleChannels_ = 0;
    if (code) error(code);
    return true;
}
void Engine::menuRows(const Command &c, Menu menu, bool options) {
    char name[NameBytes]; const char *rest = nullptr;
    if (const int16_t parsed = token(c.argument, name, rest)) { error(parsed, c.query); return; }
    if (options) {
        if (!c.query) { error(-113); return; } // :OPTions is a query only.
        menuOptions(menu, name, rest);
        return;
    }
    if (c.query) {
        if (rest) { error(-108, true); return; }
        MenuRow row;
        if (const int16_t code = backend_.menuRead(menu, name, row)) { error(code, true); return; }
        quoted(row.text);
        switch (row.kind) {
        case MenuRow::Kind::Choice: reply("%ld,\"%s\"", long(row.value), row.text); break;
        case MenuRow::Kind::Number: reply("%ld", long(row.value)); break;
        case MenuRow::Kind::Action: reply("ACTION"); break;
        case MenuRow::Kind::Info: reply("\"%s\"", row.text); break;
        }
        return;
    }
    int32_t number = 0;
    if (rest) { if (const int16_t parsed = value(rest, number)) { error(parsed); return; } }
    bool capture = false;
    const int16_t code = backend_.menuWrite(menu, name, rest ? &number : nullptr, capture);
    if (capture) preambleChannels_ = 0;
    if (code) error(code);
}
// "total,count,\"name\",...": the choices from `start` (0 by default) that fit one reply.
void Engine::menuOptions(Menu menu, const char *name, const char *start) {
    int32_t first = 0;
    if (start) {
        if (const int16_t parsed = value(start, first)) { error(parsed, true); return; }
        if (first < 0) { error(-222, true); return; }
    }
    char text[sizeof MenuRow::text];
    unsigned total = 0;
    if (const int16_t code = backend_.menuOption(menu, name, 0, text, sizeof text, total)) { error(code, true); return; }
    if (unsigned(first) > total) { error(-222, true); return; }
    // The names after "total,count": room for both numbers (10 and 3 digits, a comma) in one reply.
    constexpr int Room = int(ReplyBytes) - 2 - 15;
    char names[ReplyBytes]; int length = 0; names[0] = 0;
    unsigned count = 0;
    for (unsigned i = unsigned(first); i < total; ++i) {
        unsigned now = 0;
        if (backend_.menuOption(menu, name, i, text, sizeof text, now) || now != total) break; // Changed meanwhile: what came stays.
        quoted(text);
        const int more = std::snprintf(names + length, sizeof names - size_t(length), ",\"%s\"", text);
        if (more < 0 || length + more > Room) { names[length] = 0; break; }
        length += more; ++count;
    }
    if (!count && unsigned(first) < total) { error(-223, true); return; } // One name longer than a reply.
    reply("%lu,%u%s", (unsigned long)total, count, names);
}
} // namespace openosc::scpi
