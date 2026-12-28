#pragma once
#include "openosc/acquisition/ranges.hpp"
#include "openosc/acquisition/request.hpp"

namespace openosc {
// The capture settings a composite video plugin works best with (docs/PLUGINS.md): the user's own choice on
// its card, in force while it runs there. After it each setting the preset changed goes back, unless somebody
// has changed it since. The owner applies the requests and keeps this only while one is in force.
class PluginCapture {
public:
    // Field: one field at the highest rate, for a picture. Lines: more of the signal's time, one channel alone.
    enum class Preset : uint8_t { None, Field, Lines, Count };
    static constexpr const char *name(Preset preset) {
        return preset == Preset::Field ? "512K, 2 ms/div" : preset == Preset::Lines ? "512K, 500 us/div" : "Current";
    }
    // `request` with the preset's settings for `channel`.
    static ScopeRequest with(Preset preset, ScopeRequest request, unsigned channel) {
        if (preset != Preset::Field && preset != Preset::Lines) return request;
        const bool field = preset == Preset::Field;
        request.setChannel(channel, true);
        scope::VoltageRanges::index(500, request.frontend.range[channel]);
        request.recordPoints = scope::RecordBudget::Maximum;
        request.timebaseNs = field ? 2000000 : 500000;
        request.longerRecord = !field;
        request.trigger.mode = scope::TriggerMode::Auto; // The plugin finds the sync: a record without a trigger will do.
        if (field) return request;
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
    ScopeRequest before, set;       // The user's own settings, and what this made of them.
    uint32_t retryAt = 0;           // A save or a reader refuses a change for a while.
    Preset preset = Preset::None;   // In force.
    uint8_t channel = 0;            // The preset's.
    bool interleave = false;        // CH1's interleave was switched off for it.
    bool told = false;              // That it waits.
};
} // namespace openosc
