#pragma once
#include "openosc/decode/protocols/types.hpp"

namespace openosc::decoding::protocols {
struct Dcf77Options {
    bool inverted = false; // False: idle high, active-low pulses (e.g. ESP8266 D4 LED / inverted receiver); true: idle low, active-high.
};

// DCF77 (77.5 kHz German time signal) baseband pulse decoder.
// One pulse per second for seconds 0..58:
//   100 ms active pulse = bit 0
//   200 ms active pulse = bit 1
//   Second 59 has no pulse (a ~2000 ms gap between second 58's pulse start and the next minute's bit 0).
// Bits 0..58 encode the NEXT minute (BCD, LSB first):
//   0: 0 (start of minute), 1..14: civil/weather, 15: call bit, 16: DST announcement (A1),
//   17: CEST (DST), 18: CET (standard, must be !bit17), 19: leap second announcement (A2),
//   20: 1 (start of time info),
//   21..27: minute (0..59) + 28: P1 (even parity over 21..27),
//   29..34: hour (0..23)   + 35: P2 (even parity over 29..34),
//   36..41: day (1..31), 42..44: day of week (1=Mon..7=Sun), 45..49: month (1..12),
//   50..57: year (0..99)   + 58: P3 (even parity over 36..57).
//
// Events:
//   Dcf77Frame    synchronized minute starting after a ~2 s minute-sync gap:
//                 field: bits 0..5 minute (63=invalid), 6..10 hour (31=invalid), 11..15 day (0=invalid),
//                        16..18 dow (1..7, 0=invalid), 19..22 month (1..12, 0=invalid), 23..29 year (0..99, 127=invalid),
//                        30 CEST, 31 CET.
//                 aux:   bits 0..5 bit count (0..59), 6 P1 ok, 7 P2 ok, 8 P3 ok, 9 call (bit 15),
//                        10 A1 (bit 16), 11 A2 (bit 19), 12 minute valid, 13 hour valid, 14 date valid,
//                        24..31 segment group.
//                 payload: raw bits 0..58 packed LSB-first into ceil(bits/8) bytes (8 bytes for a full frame).
//   Dcf77Fragment pulses before the first minute-sync gap (Cut), or invalid pulse runs.
//                 aux: bits 0..5 bit count (capped at 63), 24..31 segment group.
class Dcf77Decoder final : public ProtocolDecoder {
public:
    static constexpr uint32_t Pulse0Ms = 100, Pulse1Ms = 200, PeriodMs = 1000, MinuteGapMs = 2000;
    static constexpr uint32_t PulseMinMs = 50, PulseDecideMs = 150, PulseMaxMs = 260;
    static constexpr uint32_t AmbLowMs = 140, AmbHighMs = 160;
    static constexpr uint32_t SecMinMs = 800, SecMaxMs = 1250;
    static constexpr uint32_t MinGapMinMs = 1700, MinGapMaxMs = 2350;
    static constexpr unsigned FrameBits = 59;

    // False when 100 ms is fewer than 2 points (Fs < 20 S/s) or 2.35 s overflows 31-bit sample indices.
    bool configure(const Dcf77Options &options, const Rational &samplesPerSecond);
    void start(ResultSet &result, int initialLevel) override;
    void feed(const Transition *transitions, unsigned count, ResultSet &result) override;
    void finish(uint32_t samples, ResultSet &result) override;
    // Builds a live snapshot of the currently accumulating minute or pre-sync fragment without altering
    // the decoder state (for continuous Roll streaming). False when no pulses have been seen yet.
    bool snapshot(DecodeEvent &outEvent, uint8_t outRaw[8], unsigned &outBytes, uint8_t group) const;
    // Rebuilds a Dcf77Frame descriptor (field, aux, parity/framing flags) from packed LSB-first raw bits.
    static void buildFrameFromBits(const uint8_t *raw, unsigned bitCount, uint32_t first, uint32_t last,
                                   uint16_t baseFlags, uint8_t group, DecodeEvent &out);
    uint32_t dropped() const { return writer_.dropped(); }

    // Decoded field readers (Dcf77Frame).
    static unsigned bits(const DecodeEvent &e) { return e.aux & 63u; }
    static unsigned minute(const DecodeEvent &e) { return e.field & 63u; }
    static unsigned hour(const DecodeEvent &e) { return (e.field >> 6) & 31u; }
    static unsigned day(const DecodeEvent &e) { return (e.field >> 11) & 31u; }
    static unsigned dow(const DecodeEvent &e) { return (e.field >> 16) & 7u; }
    static unsigned month(const DecodeEvent &e) { return (e.field >> 19) & 15u; }
    static unsigned year(const DecodeEvent &e) { return (e.field >> 23) & 127u; }
    static bool cest(const DecodeEvent &e) { return (e.field >> 30 & 1u) != 0; }
    static bool cet(const DecodeEvent &e) { return (e.field >> 31 & 1u) != 0; }
    static bool p1Ok(const DecodeEvent &e) { return (e.aux >> 6 & 1u) != 0; }
    static bool p2Ok(const DecodeEvent &e) { return (e.aux >> 7 & 1u) != 0; }
    static bool p3Ok(const DecodeEvent &e) { return (e.aux >> 8 & 1u) != 0; }
    static bool callBit(const DecodeEvent &e) { return (e.aux >> 9 & 1u) != 0; }
    static bool dstAnnounce(const DecodeEvent &e) { return (e.aux >> 10 & 1u) != 0; }
    static bool leapAnnounce(const DecodeEvent &e) { return (e.aux >> 11 & 1u) != 0; }
    static bool hasMinute(const DecodeEvent &e) { return (e.aux >> 12 & 1u) != 0; }
    static bool hasHour(const DecodeEvent &e) { return (e.aux >> 13 & 1u) != 0; }
    static bool hasDate(const DecodeEvent &e) { return (e.aux >> 14 & 1u) != 0; }
    static const char *dowName(unsigned d);

private:
    enum class State : uint8_t { Hunting, Synced };
    void onPulseStart(uint32_t index);
    void onPulseEnd(uint32_t index, ResultSet &result);
    bool isCompleteFrame() const;
    void buildFrame(uint32_t last, uint16_t extraFlags, uint8_t group, DecodeEvent &h, uint8_t raw[8], unsigned &rawBytes) const;
    void buildFragment(uint32_t last, uint16_t extraFlags, uint8_t group, DecodeEvent &h, uint8_t raw[8], unsigned &rawBytes) const;
    void emitFrame(uint32_t last, uint16_t extraFlags, ResultSet &result);
    void emitFragment(uint32_t last, uint16_t extraFlags, ResultSet &result);
    void resetBuffer(uint32_t first);
    uint16_t base() const { return low_ ? uint16_t(FsLow) : uint16_t(0); }

    EventWriter writer_;
    Dcf77Options options_;
    uint32_t pulseMin_ = 0, pulseDecide_ = 0, pulseMax_ = 0, ambLow_ = 0, ambHigh_ = 0;
    uint32_t secMin_ = 0, secMax_ = 0, minGapMin_ = 0, minGapMax_ = 0;
    uint32_t pulseStart_ = 0, prevPulseStart_ = 0, prevPulseEnd_ = 0;
    uint32_t frameFirst_ = 0, frameLast_ = 0;
    uint16_t frameFlags_ = 0;
    uint8_t bits_[64] = {};
    uint8_t bitCount_ = 0;
    int8_t level_ = -1;
    State state_ = State::Hunting;
    bool configured_ = false, low_ = false, pulseKnown_ = false, hasPrevPulse_ = false;
};
} // namespace openosc::decoding::protocols
