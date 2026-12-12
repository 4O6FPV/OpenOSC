#include "openosc/decode/protocols/dcf77.hpp"
#include <cstring>

namespace openosc::decoding::protocols {
namespace {
uint32_t pointsOfMs(const Rational &fs, uint32_t ms) {
    if (!fs.valid()) return 0;
    const double points = double(ms) * fs.numerator / (double(fs.denominator) * 1000.0);
    if (points >= 4294967295.0) return 0xFFFFFFFFu;
    const uint32_t whole = uint32_t(points);
    return whole + (double(whole) < points ? 1u : 0u);
}

bool decodeBcd(const uint8_t *bits, unsigned count, unsigned &out) {
    unsigned ones = 0, tens = 0;
    for (unsigned i = 0; i < count && i < 4u; ++i)
        if (bits[i]) ones |= 1u << i;
    for (unsigned i = 4; i < count && i < 8u; ++i)
        if (bits[i]) tens |= 1u << (i - 4u);
    if (ones > 9u || tens > 9u) return false;
    out = tens * 10u + ones;
    return true;
}

bool evenParity(const uint8_t *bits, unsigned from, unsigned toInclusive) {
    unsigned p = 0;
    for (unsigned i = from; i <= toInclusive; ++i) p ^= bits[i] & 1u;
    return p == 0;
}
} // namespace

const char *Dcf77Decoder::dowName(unsigned d) {
    static constexpr const char *Names[8] = {"?", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    return d < 8u ? Names[d] : "?";
}

bool Dcf77Decoder::configure(const Dcf77Options &options, const Rational &fs) {
    options_ = options;
    const auto atLeast = [&](uint32_t ms, uint32_t points) {
        return uint64_t(ms) * fs.numerator >= uint64_t(points) * 1000u * fs.denominator;
    };
    const bool fitsSpan = fs.valid() && (double(MinGapMaxMs) * fs.numerator / (double(fs.denominator) * 1000.0) < 2147483648.0);
    configured_ = fs.valid() && fitsSpan && atLeast(Pulse0Ms, 2);
    if (!configured_) return false;
    low_ = !atLeast(Pulse0Ms, MinPointsPerBit);
    pulseMin_ = pointsOfMs(fs, PulseMinMs);
    pulseDecide_ = pointsOfMs(fs, PulseDecideMs);
    pulseMax_ = pointsOfMs(fs, PulseMaxMs);
    ambLow_ = pointsOfMs(fs, AmbLowMs);
    ambHigh_ = pointsOfMs(fs, AmbHighMs);
    secMin_ = pointsOfMs(fs, SecMinMs);
    secMax_ = pointsOfMs(fs, SecMaxMs);
    minGapMin_ = pointsOfMs(fs, MinGapMinMs);
    minGapMax_ = pointsOfMs(fs, MinGapMaxMs);
    return true;
}

void Dcf77Decoder::start(ResultSet &result, int initialLevel) {
    writer_.reset();
    pulseStart_ = prevPulseStart_ = prevPulseEnd_ = frameFirst_ = frameLast_ = 0;
    frameFlags_ = 0;
    bitCount_ = 0;
    level_ = int8_t(initialLevel < 0 ? -1 : initialLevel ? 1 : 0);
    state_ = State::Hunting;
    pulseKnown_ = false;
    hasPrevPulse_ = false;
    result.initialLevel = int8_t(initialLevel);
}

void Dcf77Decoder::resetBuffer(uint32_t first) {
    frameFirst_ = frameLast_ = first;
    frameFlags_ = 0;
    bitCount_ = 0;
}

void Dcf77Decoder::feed(const Transition *transitions, unsigned count, ResultSet &result) {
    if (!configured_) return;
    for (unsigned i = 0; i < count; ++i) {
        const int level = transitions[i].level ? 1 : 0;
        if (level_ < 0) level_ = int8_t(level ^ 1);
        if (level == level_) continue;
        level_ = int8_t(level);
        const bool active = options_.inverted ? (level == 1) : (level == 0);
        if (active) onPulseStart(transitions[i].index);
        else onPulseEnd(transitions[i].index, result);
    }
}

bool Dcf77Decoder::isCompleteFrame() const {
    return bitCount_ == FrameBits ||
           (bitCount_ == FrameBits + 1u && bits_[19] != 0 && bits_[FrameBits] == 0);
}

void Dcf77Decoder::onPulseStart(uint32_t index) {
    // Defer spacing checks until onPulseEnd() so short RF/noise glitches (< pulseMin_) can be
    // ignored without aborting an in-progress minute or disturbing prevPulseStart_.
    pulseStart_ = index;
    pulseKnown_ = true;
}

void Dcf77Decoder::onPulseEnd(uint32_t index, ResultSet &result) {
    if (!pulseKnown_) return; // Record began mid-pulse: ignore truncated leading edge.
    pulseKnown_ = false;
    const uint32_t width = index - pulseStart_;
    if (width + 1 < pulseMin_) {
        // Short glitch (< 50 ms): ignore without changing pulse timing or frame state.
        if (bitCount_ > 0) frameFlags_ |= DecodeEvent::Glitch;
        return;
    }
    if (width > pulseMax_ + 1) {
        if (state_ == State::Synced && bitCount_ > 0) {
            emitFrame(prevPulseEnd_, uint16_t(SyncError | Framing), result);
            state_ = State::Hunting;
            resetBuffer(index);
        } else {
            frameFlags_ |= SyncError;
        }
        hasPrevPulse_ = false; // Never measure the next pulse's spacing against an invalid wide pulse.
        return;
    }

    const uint8_t bit = width >= pulseDecide_ ? 1u : 0u;
    const bool ambiguous = (width >= ambLow_ && width <= ambHigh_);

    if (!hasPrevPulse_) {
        if (!bitCount_) resetBuffer(pulseStart_);
    } else {
        const uint32_t spacing = pulseStart_ - prevPulseStart_;
        const bool isMinuteGap = spacing + 1 >= minGapMin_ && spacing <= minGapMax_ + 1;
        const bool isSecondStep = spacing + 1 >= secMin_ && spacing <= secMax_ + 1;

        if (isMinuteGap) {
            if (state_ == State::Synced) {
                const uint16_t extra = isCompleteFrame() ? uint16_t(0) : uint16_t(Framing);
                emitFrame(prevPulseEnd_, extra, result);
            } else if (bitCount_ > 0) {
                emitFragment(prevPulseEnd_, DecodeEvent::Cut, result);
            }
            state_ = State::Synced;
            resetBuffer(pulseStart_);
        } else if (isSecondStep) {
            // A legal leap-second minute (bit 19 A2 = 1) adds one 0-bit at second 59 (60 pulses total).
            const bool legalLeapBit = (state_ == State::Synced && bitCount_ == FrameBits && bits_[19] != 0 && bit == 0);
            if (state_ == State::Synced && bitCount_ >= FrameBits && !legalLeapBit) {
                emitFrame(prevPulseEnd_, Framing, result);
                state_ = State::Hunting;
                resetBuffer(pulseStart_);
            }
        } else {
            // Unexpected spacing (too short, dead zone 1.25..1.7 s, or dropout > 2.35 s).
            if (state_ == State::Synced) {
                const bool cleanEnd = (isCompleteFrame() && spacing > minGapMax_ + 1);
                const uint16_t extra = cleanEnd ? uint16_t(0)
                                                : uint16_t(SyncError | (!isCompleteFrame() ? uint16_t(Framing) : uint16_t(0)));
                emitFrame(prevPulseEnd_, extra, result);
                state_ = State::Hunting;
                resetBuffer(pulseStart_);
            } else if (spacing > minGapMax_ + 1) {
                if (bitCount_ > 0) emitFragment(prevPulseEnd_, DecodeEvent::Cut, result);
                resetBuffer(pulseStart_);
            } else {
                frameFlags_ |= SyncError;
            }
        }
    }

    if (ambiguous) frameFlags_ |= Ambiguous;
    if (!bitCount_) frameFirst_ = pulseStart_;
    if (bitCount_ < sizeof(bits_)) bits_[bitCount_++] = bit;
    prevPulseStart_ = pulseStart_;
    prevPulseEnd_ = index;
    frameLast_ = index;
    hasPrevPulse_ = true;
}

void Dcf77Decoder::buildFrameFromBits(const uint8_t *raw, unsigned bitCount, uint32_t first, uint32_t last,
                                      uint16_t baseFlags, uint8_t group, DecodeEvent &h) {
    const unsigned n = bitCount > FrameBits ? FrameBits : bitCount;
    uint8_t bits[FrameBits] = {};
    for (unsigned i = 0; i < n; ++i)
        bits[i] = (raw[i / 8u] >> (i % 8u)) & 1u;

    uint16_t flags = baseFlags;
    unsigned minVal = 63u, hourVal = 31u, dayVal = 0u, dowVal = 0u, monVal = 0u, yearVal = 127u;
    bool cestBit = false, cetBit = false;
    bool p1 = false, p2 = false, p3 = false;
    bool minOk = false, hourOk = false, dateOk = false;

    if (n >= 1u && bits[0] != 0) flags |= Framing;
    if (n >= 19u) {
        cestBit = bits[17] != 0;
        cetBit = bits[18] != 0;
        if (cestBit == cetBit) flags |= Framing; // Exactly one of CEST / CET must be 1.
    }
    if (n >= 21u && bits[20] != 1) flags |= Framing; // Start of time info bit must be 1.

    if (n >= 29u) {
        p1 = evenParity(bits, 21, 28);
        if (!p1) flags |= ParityError;
        unsigned m = 0;
        if (decodeBcd(bits + 21, 7, m) && m <= 59u) { minVal = m; minOk = true; }
        else flags |= Framing;
    }
    if (n >= 36u) {
        p2 = evenParity(bits, 29, 35);
        if (!p2) flags |= ParityError;
        unsigned hr = 0;
        if (decodeBcd(bits + 29, 6, hr) && hr <= 23u) { hourVal = hr; hourOk = true; }
        else flags |= Framing;
    }
    if (n >= 59u) {
        p3 = evenParity(bits, 36, 58);
        if (!p3) flags |= ParityError;
        unsigned d = 0, mo = 0, yr = 0;
        const unsigned dw = unsigned(bits[42] | (bits[43] << 1) | (bits[44] << 2));
        const bool dOk = decodeBcd(bits + 36, 6, d) && d >= 1u && d <= 31u;
        const bool dwOk = dw >= 1u && dw <= 7u;
        const bool moOk = decodeBcd(bits + 45, 5, mo) && mo >= 1u && mo <= 12u;
        const bool yrOk = decodeBcd(bits + 50, 8, yr) && yr <= 99u;
        if (dOk && dwOk && moOk && yrOk) {
            dayVal = d; dowVal = dw; monVal = mo; yearVal = yr; dateOk = true;
        } else {
            flags |= Framing;
        }
    }

    h = DecodeEvent{};
    h.kind = Dcf77Frame;
    h.first = first;
    h.last = last < first ? first : last;
    h.field = (minVal & 63u) | ((hourVal & 31u) << 6) | ((dayVal & 31u) << 11) |
              ((dowVal & 7u) << 16) | ((monVal & 15u) << 19) | ((yearVal & 127u) << 23) |
              (uint32_t(cestBit ? 1u : 0u) << 30) | (uint32_t(cetBit ? 1u : 0u) << 31);
    h.aux = (n & 63u) |
            (uint32_t(p1 ? 1u : 0u) << 6) |
            (uint32_t(p2 ? 1u : 0u) << 7) |
            (uint32_t(p3 ? 1u : 0u) << 8) |
            (uint32_t(n > 15u && bits[15] ? 1u : 0u) << 9) |
            (uint32_t(n > 16u && bits[16] ? 1u : 0u) << 10) |
            (uint32_t(n > 19u && bits[19] ? 1u : 0u) << 11) |
            (uint32_t(minOk ? 1u : 0u) << 12) |
            (uint32_t(hourOk ? 1u : 0u) << 13) |
            (uint32_t(dateOk ? 1u : 0u) << 14) |
            (uint32_t(group) << GroupShift);
    h.format = makeFormat(DecodeEvent::Bytes, 8);
    h.flags = flags;
}

void Dcf77Decoder::buildFrame(uint32_t last, uint16_t extraFlags, uint8_t group, DecodeEvent &h, uint8_t raw[8],
                              unsigned &rawBytes) const {
    const unsigned n = bitCount_ > FrameBits ? FrameBits : bitCount_;
    std::memset(raw, 0, 8);
    for (unsigned i = 0; i < n; ++i)
        if (bits_[i]) raw[i / 8u] |= uint8_t(1u << (i % 8u));
    rawBytes = (n + 7u) / 8u;
    buildFrameFromBits(raw, n, frameFirst_, last, uint16_t(base() | frameFlags_ | extraFlags), group, h);
}

void Dcf77Decoder::buildFragment(uint32_t last, uint16_t extraFlags, uint8_t group, DecodeEvent &h, uint8_t raw[8],
                                 unsigned &rawBytes) const {
    const unsigned n = bitCount_ > 63u ? 63u : bitCount_;
    std::memset(raw, 0, 8);
    for (unsigned i = 0; i < n; ++i)
        if (bits_[i]) raw[i / 8u] |= uint8_t(1u << (i % 8u));
    rawBytes = (n + 7u) / 8u;

    h = DecodeEvent{};
    h.kind = Dcf77Fragment;
    h.first = frameFirst_;
    h.last = last < frameFirst_ ? frameFirst_ : last;
    h.aux = (n & 63u) | (uint32_t(group) << GroupShift);
    h.format = makeFormat(DecodeEvent::Bytes, 8);
    h.flags = uint16_t(base() | frameFlags_ | extraFlags);
}

void Dcf77Decoder::emitFrame(uint32_t last, uint16_t extraFlags, ResultSet &result) {
    if (!bitCount_) return;
    DecodeEvent h;
    uint8_t raw[8];
    unsigned rawBytes = 0;
    buildFrame(last, extraFlags, writer_.nextGroup(), h, raw, rawBytes);
    writer_.block(result, h, raw, rawBytes, nullptr, 0);
    bitCount_ = 0;
}

void Dcf77Decoder::emitFragment(uint32_t last, uint16_t extraFlags, ResultSet &result) {
    if (!bitCount_) return;
    DecodeEvent h;
    uint8_t raw[8];
    unsigned rawBytes = 0;
    buildFragment(last, extraFlags, writer_.nextGroup(), h, raw, rawBytes);
    writer_.block(result, h, raw, rawBytes, nullptr, 0);
    bitCount_ = 0;
}

bool Dcf77Decoder::snapshot(DecodeEvent &outEvent, uint8_t outRaw[8], unsigned &outBytes, uint8_t group) const {
    if (!configured_ || !bitCount_) return false;
    if (state_ == State::Synced) {
        const uint16_t extra = isCompleteFrame() ? uint16_t(0) : uint16_t(DecodeEvent::Cut);
        buildFrame(frameLast_, extra, group, outEvent, outRaw, outBytes);
    } else {
        buildFragment(frameLast_, DecodeEvent::Cut, group, outEvent, outRaw, outBytes);
    }
    return true;
}

void Dcf77Decoder::finish(uint32_t samples, ResultSet &result) {
    if (!configured_) return;
    if (state_ == State::Synced && bitCount_ > 0) {
        const uint16_t extra = isCompleteFrame() ? uint16_t(0) : uint16_t(DecodeEvent::Cut);
        emitFrame(frameLast_, extra, result);
    } else if (state_ == State::Hunting && bitCount_ > 0) {
        emitFragment(frameLast_, DecodeEvent::Cut, result);
    }
    clampToRecord(result, samples);
}
} // namespace openosc::decoding::protocols
