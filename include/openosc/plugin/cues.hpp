#pragma once
#include "openosc/companion/buzzer.hpp"
#include "openosc/plugin/abi.h"
#include "openosc/plugin/text.hpp"
#include <cmath>
#include <cstring>

namespace openosc::plugin {
// Runs on the instrument clock, independently of the guest's event queue.
// Only absolute, fresh samples enter the comparator. A missed sample breaks confirmation.
class MeterCues {
public:
    static bool valid(const OscRule &r, bool sound) {
        return r.function && r.function <= OSC_DMM_LOOP && r.source && r.source <= OSC_SOURCE_CONTINUITY &&
               std::isfinite(r.low) && std::isfinite(r.high) && r.low <= r.high &&
               std::isfinite(r.hysteresis) && r.hysteresis >= 0 &&
               std::isfinite(r.low - r.hysteresis) && std::isfinite(r.high + r.hysteresis) &&
               r.rgb <= 0xffffff && r.on_ms >= 40 && r.on_ms <= 500 && r.off_ms >= 40 && r.off_ms <= 500 &&
               r.pulses && r.pulses <= 4 && r.confirm && r.confirm <= 8 && text(r.caption) &&
               r.caption_ms <= 10000 && !(r.flags & ~OSC_RULE_BODY) &&
               (!r.pitch_hz || (sound && companion::validBuzzerNote({r.pitch_hz, r.on_ms})));
    }
    void install(const OscRule *rules, unsigned count) {
        reset();
        count_ = count;
        if (count) std::memcpy(rules_, rules, count * sizeof(OscRule));
    }
    const OscRule *active() const { return active_ ? rules_ + active_ - 1 : nullptr; }
    bool captioned() const { return captioned_; }
    bool lit() const { return lit_; }
    bool audible() const { return audible_; }
    void allowSound(bool enabled) { audible_ = enabled; }
    bool reset() {
        const bool changed = active_;
        active_ = candidate_ = consecutive_ = 0;
        have_ = lit_ = running_ = captioned_ = false;
        return changed;
    }
    bool update(uint32_t now, uint32_t sequence, uint32_t function, uint32_t source, double value) {
        if (!count_) return false;
        const auto old = active_;
        const bool wasLit = lit_, wasCaptioned = captioned_;
        if (!have_ || sequence != last_) {
            if (have_ && sequence != last_ + 1) reset();
            have_ = true;
            last_ = sequence;
            sample(now, function, source, value);
        }
        if (running_) {
            const auto &r = *active();
            const uint32_t elapsed = now - began_, period = r.on_ms + r.off_ms;
            running_ = elapsed < period * r.pulses;
            lit_ = running_ && elapsed % period < r.on_ms;
        }
        if (captioned_ && active()->caption_ms && now - began_ >= active()->caption_ms) captioned_ = false;
        return old != active_ || wasLit != lit_ || wasCaptioned != captioned_;
    }
    // A short note per rising edge. Do not enqueue the rest of a sequence after contact is lost.
    bool note(uint32_t now, companion::BuzzerNote &out) {
        if (!lit_ || !audible_ || !active()->pitch_hz) return false;
        const auto &r = *active();
        const uint32_t elapsed = now - began_, period = r.on_ms + r.off_ms;
        const unsigned pulse = elapsed / period + 1;
        if (pulse <= played_ || elapsed % period > 30 || (sounded_ && now - soundedAt_ < 80)) return false;
        played_ = pulse;
        sounded_ = true;
        soundedAt_ = now;
        out = {r.pitch_hz, r.on_ms};
        return true;
    }
private:
    void sample(uint32_t now, uint32_t function, uint32_t source, double value) {
        auto matches = [&](const OscRule &r, double margin) {
            return r.function == function && r.source == source && value >= r.low - margin && value <= r.high + margin;
        };
        if (active() && matches(*active(), active()->hysteresis)) return;
        active_ = 0;
        running_ = lit_ = captioned_ = false;
        unsigned next = 0;
        for (unsigned i = 0; i < count_; ++i)
            if (matches(rules_[i], 0)) { next = i + 1; break; }
        if (!next || next != candidate_) consecutive_ = 0;
        candidate_ = next;
        if (!next || ++consecutive_ < rules_[next - 1].confirm) return;
        active_ = next;
        candidate_ = consecutive_ = played_ = 0;
        began_ = now;
        captioned_ = *active()->caption;
        running_ = true;
    }
    OscRule rules_[OSC_RULES]{};
    uint32_t last_ = 0, began_ = 0, soundedAt_ = 0;
    unsigned count_ = 0, active_ = 0, candidate_ = 0, consecutive_ = 0, played_ = 0;
    bool captioned_ = false, have_ = false, lit_ = false, running_ = false, audible_ = false, sounded_ = false;
};
} // namespace openosc::plugin
