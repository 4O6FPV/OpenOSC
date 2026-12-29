#include "openosc/acquisition/trigger_qualifier.hpp"
#include <algorithm>
#include <cmath>

namespace openosc::scope {
TriggerQualifier::Limit TriggerQualifier::limit(uint32_t ns, Rational rate) {
    if (!rate.valid()) return {};
    // ns < 2^30 and the numerator < 2^32: the product and the divisor both fit 64 bits.
    const uint64_t product = uint64_t(ns) * rate.numerator, divisor = uint64_t(rate.denominator) * 1000000000ULL;
    return {product / divisor, product % divisor != 0};
}
TriggerQualifier::TriggerQualifier(const TriggerSettings &s, Rational rate)
#if defined(OPENOSC_LITE)
    : type_(s.type), condition_(s.condition), rate_(rate) {
#else
    : type_(s.type), condition_(s.condition), rate_(rate), event_(s.videoEvent) {
    if (s.type == TriggerType::Video) {
        const bool ntsc = s.videoStandard == VideoStandard::Ntsc;
        resolved_ = rate.valid() && uint64_t(rate.numerator) >= uint64_t(TriggerSettings::MinimumVideoRate) * rate.denominator;
        lineNs_ = ntsc ? 63556 : 64000; halfLineNs_ = lineNs_ / 2;
        const unsigned n = s.videoLine;
        // Count line n in half lines from the closest field start before it. PAL line 1 starts with field 1's
        // first broad pulse and line 313.5 with field 2's; NTSC uses lines 4 and 266.5. NTSC lines 1-3
        // therefore count from the previous frame's field 2.
        if (!ntsc) { lineField_ = n >= 314 ? 2 : 1; lineHalves_ = n >= 314 ? 2 * n - 627 : 2 * (n - 1); }
        else if (n >= 267) { lineField_ = 2; lineHalves_ = 2 * n - 533; }
        else if (n >= 4) { lineField_ = 1; lineHalves_ = 2 * (n - 4); }
        else { lineField_ = 2; lineHalves_ = 2 * (n + 525) - 533; }
    }
#endif
    const bool window = s.condition == TriggerCondition::Inside || s.condition == TriggerCondition::Outside;
    minimum_ = limit(window ? std::min(s.minimumNs, s.maximumNs) : s.minimumNs, rate);
    maximum_ = limit(window ? std::max(s.minimumNs, s.maximumNs) : s.maximumNs, rate);
    const bool rising = s.edge == Edge::Rising;
    const int low = s.type == TriggerType::Width ? s.level : s.lowLevel();
    const int high = s.type == TriggerType::Width ? s.level : s.highLevel();
    sign_ = rising ? 1 : -1;
    low_ = rising ? low : -high;
    high_ = rising ? high : -low;
    rail_ = rising ? 127 : 128;
    const int lowest = rising ? -128 : -127;
    arm_ = std::max(lowest, low_ - (s.reject ? TriggerSettings::RejectCodes : 0));
}
bool TriggerQualifier::qualifies(uint64_t points) const {
    switch (condition_) {
    case TriggerCondition::Any: return true;
    case TriggerCondition::Less: return maximum_.below(points);
    case TriggerCondition::Greater: return minimum_.above(points);
    case TriggerCondition::Inside: return minimum_.above(points) && maximum_.below(points);
    case TriggerCondition::Outside: return minimum_.below(points) || maximum_.above(points);
    }
    return false;
}
#if !defined(OPENOSC_LITE)
bool TriggerQualifier::videoPulse() {
    if (!resolved_) return false; // The sample rate is too low to tell the pulse widths apart.
    const uint32_t s = start_;
    // Compare widths in time rather than whole points: at 1 MS/s a 2.35 us equalizing pulse spans 2 or 3 points.
    const double ns = double(end_ - start_) * 1e9 / rate_.value();
    const bool broad = ns >= 12000, line = ns > 3500 && ns < 8000; // Equalizing pulses are 2.3 us, line syncs 4.7 us and broad pulses 27 us.
    bool hit = false;
    if (lineArmed_) {
        // Count half lines from the last counted pulse rather than from the field start, so that a source
        // whose line rate is off by a percent still reaches the right line. Pulses between the counted
        // positions (noise) are ignored.
        const double halves = double(s - anchor_) * 1e9 / rate_.value() / halfLineNs_, whole = std::floor(halves + .5);
        if (whole >= 1 && std::fabs(halves - whole) < .25) {
            anchor_ = s;
            if (whole > remaining_) lineArmed_ = false; // The line's own pulse was missed.
            else if (!(remaining_ -= uint32_t(whole))) { lineArmed_ = false; hit = event_ == VideoEvent::Line; }
        }
    }
    if (broad && !lastBroad_) { // The first broad pulse of a vertical interval starts a field.
        unsigned field = 0; // Unknown without a line sync shortly before.
        if (lastValid_ && s - lastLine_ <= points(8 * uint64_t(lineNs_))) {
            const double halves = double(s - lastLine_) * 1e9 / rate_.value() / halfLineNs_;
            field = uint64_t(halves + .5) % 2 ? 2 : 1; // A whole number of lines after the last line sync is field 1.
        }
        if (event_ == VideoEvent::AnyField || (field && unsigned(event_) == field)) hit = true;
        if (event_ == VideoEvent::Line && field == lineField_) {
            anchor_ = s; remaining_ = lineHalves_;
            lineArmed_ = lineHalves_ != 0;
            if (!lineHalves_) hit = true;
        }
    }
    if (line) { lastLine_ = s; lastValid_ = true; if (event_ == VideoEvent::AnyLine) hit = true; }
    lastBroad_ = broad;
    return hit; // The trigger point is end_, the pulse's trailing edge, where the comparator fires.
}
#endif
bool TriggerQualifier::feed(int16_t code) {
    const int o = sign_ * code;
    const uint32_t i = at_++;
#if !defined(OPENOSC_LITE)
    if (type_ == TriggerType::Video) {
        switch (phase_) {
        case Phase::Idle:
            if (o <= arm_) { armed_ = true; return false; }
            if (o <= low_) return false;
            if (armed_) { start_ = i; phase_ = Phase::Inside; }
            armed_ = false;
            return false;
        case Phase::Inside:
            if (o > low_) return false;
            end_ = i; phase_ = Phase::Ending;
            break;
        default:
            if (o > low_) { phase_ = Phase::Inside; return false; }
            break;
        }
        if (o > arm_) return false;
        phase_ = Phase::Idle; armed_ = true;
        return videoPulse();
    }
#endif
    if (type_ == TriggerType::Transition) {
        switch (phase_) {
        case Phase::Idle:
            if (o <= arm_) { armed_ = true; return false; }
            if (o <= low_ || !armed_) return false;
            armed_ = false; start_ = i; phase_ = Phase::Inside;
            break;
        case Phase::Ending: // Back at or below the low level: chatter until the signal is armed again.
            if (o <= arm_) { phase_ = Phase::Idle; armed_ = true; return false; }
            if (o <= low_) return false;
            phase_ = Phase::Inside;
            break;
        case Phase::Inside:
            if (o <= low_) { phase_ = o <= arm_ ? Phase::Idle : Phase::Ending; armed_ = o <= arm_; return false; }
            break;
        case Phase::Done:
            if (o <= arm_) { phase_ = Phase::Idle; armed_ = true; }
            return false;
        }
        if (!past(o)) return false;
        phase_ = Phase::Done; end_ = i;
        return qualifies(i - start_);
    }
    switch (phase_) {
    case Phase::Idle:
        if (o <= arm_) { armed_ = true; return false; }
        if (o <= low_) return false;
        // A width with only a minimum to prove can start before the buffer. Its observed
        // part may be long enough to qualify at the trailing edge (for example a bus idle).
        if (armed_ || (i == 0 && type_ == TriggerType::Width && rate_.valid() &&
                       (condition_ == TriggerCondition::Greater || condition_ == TriggerCondition::Outside))) {
            start_ = i; reached_ = past(o); phase_ = Phase::Inside;
        }
        armed_ = false;
        return false;
    case Phase::Inside:
        if (o > low_) { reached_ = reached_ || past(o); return false; }
        end_ = i; phase_ = Phase::Ending;
        break;
    default: // Ending: back over the level, decided once the signal is armed again.
        if (o > low_) { reached_ = reached_ || past(o); phase_ = Phase::Inside; return false; }
        break;
    }
    if (o > arm_) return false;
    phase_ = Phase::Idle; armed_ = true;
    if (start_ == 0) { // A complete pulse needs an earlier sample to arm it.
        // The pulse was active from point 0 through end_-1. Only those intervals are
        // known to be inside the pulse; Outside can be proved only above its upper limit.
        const auto &limit = condition_ == TriggerCondition::Greater ? minimum_ : maximum_;
        return limit.above(end_ - 1);
    }
    return (type_ != TriggerType::Runt || !reached_) && qualifies(end_ - start_);
}
void TriggerQualifier::nearest(const FrameView &frame, const TriggerSettings &settings, uint32_t target, Window *windows,
                               unsigned count) {
    for (unsigned w = 0; w < count; ++w) windows[w].found = false;
    if (!frame.valid() || !settings.valid() || !settings.qualified() || frame.metadata().samples < 2) return;
    const uint32_t samples = frame.metadata().samples;
    constexpr unsigned Most = 4;
    bool open[Most]{};
    unsigned remaining = 0;
    uint32_t reach = 0; // The highest last index of a window still open.
    for (unsigned w = 0; w < count && w < Most; ++w) {
        auto &window = windows[w];
        window.first = std::max<uint32_t>(window.first, 1);
        window.last = std::min(window.last, samples - 1);
        if ((open[w] = window.first <= window.last)) { ++remaining; reach = std::max(reach, window.last); }
    }
    TriggerQualifier qualifier(settings, frame.metadata().samplesPerSecond);
    const auto offer = [&](uint32_t point) {
        for (unsigned w = 0; w < count && w < Most; ++w) {
            if (!open[w]) continue;
            auto &window = windows[w];
            if (point > window.last) { open[w] = false; --remaining; continue; }
            if (point < window.first) continue;
            const uint32_t distance = point > target ? point - target : target - point;
            const uint32_t best = window.index > target ? window.index - target : target - window.index;
            if (!window.found || distance < best) { window.index = point; window.found = true; } // Later ties are higher.
            if (point >= target) { open[w] = false; --remaining; } // Every later point is farther.
        }
    };
    auto cursor = frame.cursor(settings.channel);
    constexpr uint32_t Chunk = 256;
    for (uint32_t at = 0; remaining && at < samples;) {
        const uint32_t n = cursor.run(Chunk, [&](int16_t code) __attribute__((always_inline)) {
            if (qualifier.feed(code)) offer(qualifier.point());
        });
        if (!n) break;
        at += n;
        if (at > reach + 1 && !qualifier.pending()) break; // No point at or below any window's end is to come.
    }
}
bool TriggerQualifier::find(const FrameView &frame, const TriggerSettings &settings, uint32_t &index) {
    Window window{1, UINT32_MAX};
    nearest(frame, settings, 0, &window, 1);
    if (window.found) index = window.index;
    return window.found;
}
} // namespace openosc::scope
