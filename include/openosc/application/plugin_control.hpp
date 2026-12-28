#pragma once
#include "openosc/acquisition/request.hpp"
#include "openosc/acquisition/trigger_level.hpp"
#include "openosc/generator/waveform.hpp"
#include "openosc/plugin/abi.h"

namespace openosc {
// What an allowed extension (ABI 0.3, docs/PLUGINS.md) has changed on the Scope and the generator, for as long
// as its picture is on the screen. Each setting goes back afterwards, unless somebody has changed it since. The
// stored settings stay the user's throughout. The controller applies the operations (plugin_control.cpp) and
// keeps this on the LVGL heap only from the first one until everything is back.
class PluginControl {
public:
    static constexpr uint32_t GapMs = 100;     // Between two changes of the capture: each one starts it again.
    static constexpr uint32_t RetryMs = 250;   // A save, a reader or the generator's driver refuses for a while.
    static constexpr uint32_t WaitMs = 2000;   // That long at most for an operation, then BUSY.

    // `now` without what was made of `before` (`set`): a setting that still reads as set goes back.
    static ScopeRequest restored(ScopeRequest now, const ScopeRequest &set, const ScopeRequest &before);
    static generator::Settings restored(generator::Settings now, const generator::Settings &set, const generator::Settings &before);

    // One owner's settings while the extension works on them.
    template <class Settings> struct Loan {
        Settings before, set; // The user's own, and what is in force.
        bool held = false;
        bool edited = false;  // Somebody else changed them meanwhile: `before` has that too.
        void taken(const Settings &active) { set = active; held = true; }
        [[gnu::noinline]] bool follow(const Settings &active) { // Its copies leave the stack before anything deeper runs.
            if (!held || active.same(set)) return false;
            before = restored(active, set, before);
            set = active;
            return edited = true;
        }
        void returned() { held = edited = false; }
    };
    // `request` with a TIMEBASE, RANGE, TRIGGER or SINGLE operation in it. 0, else the OSC_RESULT_* of the refusal.
    static uint32_t prepare(const OscControl &control, ScopeRequest &request);
    // `settings` at `hertz`, by the generator's own limits. An Arbitrary waveform of `points` repeats at that
    // rate; a sweep ends, as with the frequency keys. False: not a frequency for this output.
    static bool tune(double hertz, unsigned points, uint32_t timerHz, generator::Settings &settings);

    void release(uint32_t now) {
        if (restoring) return;
        restoring = true;
        nextAt = now;
    }
    bool due(uint32_t now) const { return int32_t(now - nextAt) >= 0; }

    Loan<ScopeRequest> scope;
    Loan<generator::Settings> output;
    scope::TriggerFollow follow; // The trigger's voltage through its V/div changes.
    uint32_t nextAt = 0, since = 0;
    uint32_t op = 0;        // The operation being worked on.
    bool tuned = false;     // Its frequency is set: the driver's confirmation is due.
    bool setup = false;     // Its Auto Setup runs.
    bool restoring = false; // Everything goes back.
    bool revoked = false;   // The user took over: refused until the plugin is allowed again.
};
} // namespace openosc
