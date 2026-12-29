#pragma once
#include "openosc/acquisition/ranges.hpp"
#include "openosc/acquisition/request.hpp"
#include "openosc/application/run_mode_switch.hpp"

namespace openosc {
// The run mode a preset borrows for the plugin's own work. RunModeSwitch changes it as it does for Settings: the
// clock users stopped, the STM32 boot guard written first, the previous profile back if the new one does not
// lock. The setting stays the user's, so a restart runs that. A profile somebody chooses meanwhile ends the loan.
class PluginClock {
    static constexpr uint32_t Fastest = []() constexpr { // Without a guard.
        uint32_t best = 0;
        for (uint32_t i = 0; i < RunModeCount; ++i)
            if (i != GuardedRunMode && RunModes[i].coreHz > RunModes[best].coreHz) best = i;
        return best;
    }();
public:
    // STM32: 360 MHz / 90 MS/s, beyond the data sheet: never without its boot guard. GD32: 560 MHz / 140 MS/s,
    // the fastest profile within the MCU's ratings that needs none. 600/150 stays the user's own choice.
    static constexpr uint32_t Profile = OverclockedRunMode < RunModeCount ? OverclockedRunMode : Fastest;
    static constexpr uint32_t FailedRetryMs = 5000;
    // Whether the profile in force is slower. The HSI fallback is a failure to be seen to first.
    static constexpr bool slower(uint32_t active) {
        return active < RunModeCount && RunModes[active].coreHz < RunModes[Profile].coreHz;
    }
    bool borrowed() const { return home_ < RunModeCount; }
    // After a change to Profile, from `previous`, that left `active` running.
    void took(uint32_t previous, uint32_t active) {
        if (!borrowed()) home_ = previous;
        if (active == home_) release();
        other_ = false;
    }
    // The profile to go back to: the user's, or the default one in turn with it once that did not lock.
    uint32_t target() const { return other_ ? 0 : home_; }
    // After a change to target(). False: the borrowed profile still runs. Anything else ends the loan: the
    // user's profile, or the fallback of a clock that does not lock.
    bool returned(const RunModeSwitch::Result &result) {
        if (result.active == Profile) {
            if (result.outcome == RunModeSwitch::Outcome::Restored) other_ = !other_;
            return false;
        }
        release();
        return true;
    }
    void release() { home_ = RunModeCount; other_ = false; }
private:
    uint32_t home_ = RunModeCount; // The user's profile. RunModeCount: nothing borrowed.
    bool other_ = false;
};
// The capture settings a composite video plugin works best with (docs/PLUGINS.md): the user's own choice on
// its card, in force while it runs there. After it each setting the preset changed goes back, unless somebody
// has changed it since. The owner applies the requests and keeps this only while one is in force.
class PluginCapture {
public:
    // Field: one field at the highest rate, for a picture. Lines: more of the signal's time, one channel alone.
    // Stream, for a plugin of ABI 0.4: a field of one channel alone, on PluginClock's profile.
    enum class Preset : uint8_t { None, Field, Lines, Stream, Count };
    static constexpr uint32_t RetryMs = 250;
    static constexpr const char *name(Preset preset) {
#ifdef OPENOSC_GD32H737 // Half of the STM32's record memory.
        static_assert(scope::RecordBudget::Maximum == 262144 && RunModes[PluginClock::Profile].coreHz == 560000000);
        constexpr const char *names[] = {"Current", "256K, 2 ms/div", "256K, 500 us/div", "256K, 2 ms/div, 560 MHz"};
#else
        static_assert(scope::RecordBudget::Maximum == 524288 && RunModes[PluginClock::Profile].coreHz == 360000000);
        constexpr const char *names[] = {"Current", "512K, 2 ms/div", "512K, 500 us/div", "512K, 2 ms/div, 360 MHz"};
#endif
        static_assert(sizeof names / sizeof *names == unsigned(Preset::Count));
        return names[preset < Preset::Count ? unsigned(preset) : 0];
    }
    static constexpr bool alone(Preset preset) { return preset == Preset::Lines || preset == Preset::Stream; }
    static constexpr bool interleaveOff(Preset preset) { return preset == Preset::Field || preset == Preset::Stream; }
    static constexpr bool clocked(Preset preset) { return preset == Preset::Stream; }
    // `request` with the preset's settings for `channel`.
    static ScopeRequest with(Preset preset, ScopeRequest request, unsigned channel) {
        if (preset == Preset::None || preset >= Preset::Count) return request;
        const bool lines = preset == Preset::Lines;
        request.setChannel(channel, true);
        scope::VoltageRanges::index(500, request.frontend.range[channel]);
        request.recordPoints = scope::RecordBudget::Maximum;
        request.timebaseNs = lines ? 500000 : 2000000;
        request.longerRecord = lines;
        request.trigger.mode = scope::TriggerMode::Auto; // The plugin finds the sync: a record without a trigger will do.
        if (!alone(preset)) return request;
        request.setChannel(channel ^ 1, false);
        request.probeKind[channel] = scope::ProbeKind::Voltage;
        request.probeNumerator[channel] = request.probeDenominator[channel] = 1;
        request.trigger.channel = scope::Channel(channel);
        return request;
    }
    // What `now` is without the preset.
    ScopeRequest restored(ScopeRequest now) const {
        const auto back = [](auto &value, const auto &set, const auto &before) { if (value == set) value = before; };
        back(now.timebaseNs, set.timebaseNs, before.timebaseNs);
        back(now.recordPoints, set.recordPoints, before.recordPoints);
        back(now.longerRecord, set.longerRecord, before.longerRecord);
        back(now.trigger.mode, set.trigger.mode, before.trigger.mode);
        back(now.trigger.channel, set.trigger.channel, before.trigger.channel);
        const auto enabled = now.frontend.enabled[0];
        for (unsigned c = 0; c < 2; ++c) {
            back(now.frontend.enabled[c], set.frontend.enabled[c], before.frontend.enabled[c]);
            back(now.frontend.range[c], set.frontend.range[c], before.frontend.range[c]);
            back(now.probeKind[c], set.probeKind[c], before.probeKind[c]);
            back(now.probeNumerator[c], set.probeNumerator[c], before.probeNumerator[c]);
            back(now.probeDenominator[c], set.probeDenominator[c], before.probeDenominator[c]);
        }
        if (!now.frontend.enabled[0] && !now.frontend.enabled[1]) now.frontend.enabled[enabled ? 0 : 1] = true;
        now.followChannels();
        return now;
    }
    // Whether a change may be tried now. The next one waits.
    bool due(uint32_t now) {
        if (int32_t(now - retryAt) < 0) return false;
        retryAt = now + RetryMs;
        return true;
    }
    ScopeRequest before, set;       // The user's own settings, and what this made of them.
    PluginClock clock;
    uint32_t retryAt = 0;           // A save or a reader refuses a change for a while.
    Preset preset = Preset::None;   // In force.
    uint8_t channel = 0;            // The preset's.
    bool interleave = false;        // CH1's interleave was switched off for it.
    bool told = false;              // That it waits.
};
} // namespace openosc
