#include "openosc/acquisition/mailbox.hpp"
#include "openosc/decode/export/csv_stream.hpp"
#include "openosc/decode/job.hpp"
#include "openosc/decode/protocols/dcf77.hpp"
#include "openosc/decode/table_text.hpp"
#include "openosc/decode/threshold.hpp"
#include <unity.h>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace openosc;
using namespace openosc::decoding;
using namespace openosc::decoding::protocols;

namespace {
ResultSet result;
constexpr uint16_t Problems = uint16_t(ErrorFlags | NotChecked | FsLow | Note) | uint16_t(DecodeEvent::Cut);

void encodeBcd(uint8_t *dst, unsigned val, unsigned bits) {
    const unsigned ones = val % 10u, tens = val / 10u;
    for (unsigned i = 0; i < bits; ++i)
        dst[i] = i < 4u ? uint8_t((ones >> i) & 1u) : uint8_t((tens >> (i - 4u)) & 1u);
}

uint8_t parity(const uint8_t *src, unsigned from, unsigned to) {
    uint8_t p = 0;
    for (unsigned i = from; i <= to; ++i) p ^= src[i] & 1u;
    return p;
}

std::vector<uint8_t> makeFrameBits(unsigned year, unsigned month, unsigned day, unsigned dow,
                                   unsigned hour, unsigned minute, bool dst,
                                   bool call = false, bool a1 = false, bool a2 = false) {
    std::vector<uint8_t> b(59, 0);
    b[15] = call ? 1 : 0;
    b[16] = a1 ? 1 : 0;
    b[17] = dst ? 1 : 0;
    b[18] = dst ? 0 : 1;
    b[19] = a2 ? 1 : 0;
    b[20] = 1;
    encodeBcd(&b[21], minute, 7);
    b[28] = parity(b.data(), 21, 27);
    encodeBcd(&b[29], hour, 6);
    b[35] = parity(b.data(), 29, 34);
    encodeBcd(&b[36], day, 6);
    b[42] = uint8_t(dow & 1u);
    b[43] = uint8_t((dow >> 1) & 1u);
    b[44] = uint8_t((dow >> 2) & 1u);
    encodeBcd(&b[45], month, 5);
    encodeBcd(&b[50], year % 100u, 8);
    b[58] = parity(b.data(), 36, 57);
    return b;
}

// Synthetic transition generator at `fsHz` sample rate (avoids storing millions of sample bytes in tests).
struct Stream {
    uint32_t fsHz = 500;
    bool inverted = false; // false = idle high (ESP8266 D4), true = idle low (active-high receiver)
    uint32_t pos = 0;
    std::vector<Transition> edges;

    uint8_t idleLvl() const { return inverted ? 0u : 1u; }
    uint8_t activeLvl() const { return inverted ? 1u : 0u; }
    uint32_t msToPts(uint32_t ms) const { return uint32_t((uint64_t(ms) * fsHz) / 1000u); }

    void idle(uint32_t ms) { pos += msToPts(ms); }
    void pulse(uint32_t activeMs, uint32_t periodMs = 1000) {
        edges.push_back({pos, activeLvl(), 0});
        pos += msToPts(activeMs);
        edges.push_back({pos, idleLvl(), 0});
        if (periodMs > activeMs) pos += msToPts(periodMs - activeMs);
    }
    void bit(uint8_t v, uint32_t periodMs = 1000) { pulse(v ? 200u : 100u, periodMs); }
    void minute(const std::vector<uint8_t> &bits, bool addBlank59 = true) {
        for (size_t i = 0; i < bits.size(); ++i) bit(bits[i], 1000u);
        if (addBlank59) idle(1000u);
    }
};

void runDecode(const Stream &s) {
    Dcf77Decoder dec;
    Dcf77Options opt;
    opt.inverted = s.inverted;
    const Rational fs{s.fsHz, 1};
    TEST_ASSERT_TRUE(dec.configure(opt, fs));
    result.reset(RecordKey{1, 1, 0, 0, s.pos, 0x1234, true}, 0, Protocol::Dcf77);
    result.samplesPerSecond = fs;
    result.samples = s.pos;
    result.processed = s.pos;
    result.status = DecodeStatus::Done;
    dec.start(result, s.idleLvl());
    dec.feed(s.edges.data(), unsigned(s.edges.size()), result);
    dec.finish(s.pos, result);
}

const DecodeEvent *firstOf(uint8_t kind) {
    for (unsigned i = 0; i < result.count(); ++i)
        if (result.event(i).kind == kind) return &result.event(i);
    return nullptr;
}
} // namespace

void setUp() {}
void tearDown() {}

void test_complete_minute_idle_high_d4() {
    // Matches the exact 2026-11-25 13:36 (Wed, STD) frame logged by ESP8266 dcf77-tx.
    const auto bits = makeFrameBits(2026, 11, 25, 3, 13, 36, false);
    Stream s;
    s.fsHz = 500;
    s.inverted = false;
    s.idle(500);
    // Pre-sync pulses + blank second 59 to establish minute-sync gap.
    s.bit(0);
    s.bit(1);
    s.idle(1000); // second 59
    s.minute(bits, true);
    s.bit(0); // bit 0 of next minute

    runDecode(s);
    const DecodeEvent *frag = firstOf(Dcf77Fragment);
    TEST_ASSERT_NOT_NULL(frag);
    TEST_ASSERT_EQUAL_UINT(2, Dcf77Decoder::bits(*frag));
    TEST_ASSERT_BITS_HIGH(DecodeEvent::Cut, frag->flags);

    const DecodeEvent *e = firstOf(Dcf77Frame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_BITS_LOW(Problems, e->flags);
    TEST_ASSERT_EQUAL_UINT(59, Dcf77Decoder::bits(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::hasMinute(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::hasHour(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::hasDate(*e));
    TEST_ASSERT_EQUAL_UINT(26, Dcf77Decoder::year(*e));
    TEST_ASSERT_EQUAL_UINT(11, Dcf77Decoder::month(*e));
    TEST_ASSERT_EQUAL_UINT(25, Dcf77Decoder::day(*e));
    TEST_ASSERT_EQUAL_UINT(3, Dcf77Decoder::dow(*e));
    TEST_ASSERT_EQUAL_UINT(13, Dcf77Decoder::hour(*e));
    TEST_ASSERT_EQUAL_UINT(36, Dcf77Decoder::minute(*e));
    TEST_ASSERT_FALSE(Dcf77Decoder::cest(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::cet(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::p1Ok(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::p2Ok(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::p3Ok(*e));
    TEST_ASSERT_EQUAL_UINT8(8, e->count);

    // Verify TableText row, label, detail, and CSV export.
    TableText::Line row{}, lbl{}, d0{}, d1{};
    unsigned idx = 0;
    for (unsigned i = 0; i < result.count(); ++i)
        if (result.event(i).kind == Dcf77Frame) { idx = i; break; }
    TableText::row(result, idx, TableText::unit(result), false, row);
    TEST_ASSERT_NOT_NULL(std::strstr(row, "1336"));
    TEST_ASSERT_NOT_NULL(std::strstr(row, "2026-11-25 13:36 Wed"));
    TEST_ASSERT_NOT_NULL(std::strstr(row, "ok"));

    TableText::label(result, idx, lbl, sizeof lbl, 16);
    TEST_ASSERT_EQUAL_STRING("13:36", lbl);

    Settings st;
    st.protocol = Protocol::Dcf77;
    TEST_ASSERT_TRUE(TableText::detail(result, idx, st, 5, d0));
    TEST_ASSERT_NOT_NULL(std::strstr(d0, "2026-11-25 13:36 Wed CET"));
    TEST_ASSERT_TRUE(TableText::detail(result, idx, st, 6, d1));
    TEST_ASSERT_NOT_NULL(std::strstr(d1, "P1:ok P2:ok P3:ok"));

    exporting::DecodeCsvStream csv;
    exporting::CsvContext ctx;
    TEST_ASSERT_TRUE(csv.begin(result, ctx));
    std::string out;
    uint8_t buf[128];
    while (const size_t n = csv.read(buf, sizeof buf)) out.append(reinterpret_cast<const char *>(buf), n);
    TEST_ASSERT_NOT_NULL(std::strstr(out.c_str(), "# protocol=dcf77"));
    TEST_ASSERT_NOT_NULL(std::strstr(out.c_str(), "dcf77_frame"));
    TEST_ASSERT_NOT_NULL(std::strstr(out.c_str(), ",1336,16,")); // BCD HHMM in id_hex.
}

void test_dst_and_inverted_polarity() {
    const auto bits = makeFrameBits(2026, 7, 15, 3, 23, 59, true, true, true, false);
    Stream s;
    s.fsHz = 200;
    s.inverted = true; // Active-high pulses (idle low)
    s.idle(500);
    s.bit(0);
    s.idle(1000); // minute sync gap
    s.minute(bits, false); // record ends right after bit 58

    runDecode(s);
    const DecodeEvent *e = firstOf(Dcf77Frame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_BITS_LOW(Problems, e->flags);
    TEST_ASSERT_EQUAL_UINT(26, Dcf77Decoder::year(*e));
    TEST_ASSERT_EQUAL_UINT(7, Dcf77Decoder::month(*e));
    TEST_ASSERT_EQUAL_UINT(15, Dcf77Decoder::day(*e));
    TEST_ASSERT_EQUAL_UINT(23, Dcf77Decoder::hour(*e));
    TEST_ASSERT_EQUAL_UINT(59, Dcf77Decoder::minute(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::cest(*e));
    TEST_ASSERT_FALSE(Dcf77Decoder::cet(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::callBit(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::dstAnnounce(*e));
    TEST_ASSERT_FALSE(Dcf77Decoder::leapAnnounce(*e));
}

void test_parity_and_framing_errors() {
    // Flip P1 (minute parity) -> ParityError
    auto bits = makeFrameBits(2026, 12, 12, 6, 12, 55, false);
    bits[28] ^= 1u;
    Stream s;
    s.bit(0);
    s.idle(1000);
    s.minute(bits, true);
    s.bit(0);
    runDecode(s);
    const DecodeEvent *e = firstOf(Dcf77Frame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_BITS_HIGH(ParityError, e->flags);
    TEST_ASSERT_FALSE(Dcf77Decoder::p1Ok(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::p2Ok(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::p3Ok(*e));
    TEST_ASSERT_EQUAL_STRING("PE", TableText::code(*e));

    // Corrupt start bit 20 -> Framing
    auto badStart = makeFrameBits(2026, 12, 12, 6, 12, 55, false);
    badStart[20] = 0;
    Stream s2;
    s2.bit(0);
    s2.idle(1000);
    s2.minute(badStart, false);
    runDecode(s2);
    const DecodeEvent *e2 = firstOf(Dcf77Frame);
    TEST_ASSERT_NOT_NULL(e2);
    TEST_ASSERT_BITS_HIGH(Framing, e2->flags);
}

void test_partial_synced_frame_cut() {
    const auto bits = makeFrameBits(2026, 12, 12, 6, 14, 22, false);
    Stream s;
    s.bit(0);
    s.idle(1000); // minute sync
    for (unsigned i = 0; i < 40; ++i) s.bit(bits[i]); // stops after hour+P2
    runDecode(s);
    const DecodeEvent *e = firstOf(Dcf77Frame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_BITS_HIGH(DecodeEvent::Cut, e->flags);
    TEST_ASSERT_EQUAL_UINT(40, Dcf77Decoder::bits(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::hasHour(*e));
    TEST_ASSERT_TRUE(Dcf77Decoder::hasMinute(*e));
    TEST_ASSERT_FALSE(Dcf77Decoder::hasDate(*e));
    TEST_ASSERT_EQUAL_UINT(14, Dcf77Decoder::hour(*e));
    TEST_ASSERT_EQUAL_UINT(22, Dcf77Decoder::minute(*e));
}

void test_sample_rate_limits() {
    Dcf77Decoder dec;
    Dcf77Options opt;
    TEST_ASSERT_FALSE(dec.configure(opt, Rational{10, 1}));   // 100 ms = 1 pt -> refused
    TEST_ASSERT_TRUE(dec.configure(opt, Rational{25, 1}));    // 100 ms = 2.5 pts -> accepted (FsLow)
    TEST_ASSERT_TRUE(dec.configure(opt, Rational{500, 1}));   // 500 S/s -> accepted cleanly
    TEST_ASSERT_TRUE(dec.configure(opt, Rational{100000, 1})); // 100 kS/s -> accepted cleanly
}

void test_streaming_snapshot_does_not_disturb_frame() {
    const auto bits = makeFrameBits(2026, 12, 12, 6, 13, 45, false);
    Stream s;
    s.fsHz = 200;
    s.inverted = false;
    s.idle(500);
    s.bit(0);
    s.idle(1000); // minute sync
    s.minute(bits, true);
    s.bit(0);

    Dcf77Decoder dec;
    Dcf77Options opt;
    const Rational fs{s.fsHz, 1};
    TEST_ASSERT_TRUE(dec.configure(opt, fs));
    result.reset(RecordKey{1, 1, 0, 0, s.pos, 0x1234, true}, 0, Protocol::Dcf77);
    result.samplesPerSecond = fs;
    dec.start(result, s.idleLvl());

    // Feed edges in small incremental chunks (simulating 17 Hz Roll snapshots) and snapshot mid-minute.
    bool sawPartialHour = false;
    for (size_t i = 0; i < s.edges.size(); i += 4) {
        const size_t n = (i + 4 <= s.edges.size()) ? 4 : (s.edges.size() - i);
        dec.feed(&s.edges[i], unsigned(n), result);
        DecodeEvent snap;
        uint8_t raw[8] = {};
        unsigned rawBytes = 0;
        if (dec.snapshot(snap, raw, rawBytes, 0) && snap.kind == Dcf77Frame &&
            Dcf77Decoder::bits(snap) >= 36 && Dcf77Decoder::bits(snap) < 59) {
            TEST_ASSERT_TRUE(Dcf77Decoder::hasHour(snap));
            TEST_ASSERT_TRUE(Dcf77Decoder::hasMinute(snap));
            TEST_ASSERT_EQUAL_UINT(13, Dcf77Decoder::hour(snap));
            TEST_ASSERT_EQUAL_UINT(45, Dcf77Decoder::minute(snap));
            sawPartialHour = true;
        }
    }
    TEST_ASSERT_TRUE(sawPartialHour);
    const DecodeEvent *e = firstOf(Dcf77Frame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_BITS_LOW(Problems, e->flags);
    TEST_ASSERT_EQUAL_UINT(59, Dcf77Decoder::bits(*e));
    TEST_ASSERT_EQUAL_UINT(13, Dcf77Decoder::hour(*e));
    TEST_ASSERT_EQUAL_UINT(45, Dcf77Decoder::minute(*e));
    TEST_ASSERT_EQUAL_UINT(12, Dcf77Decoder::day(*e));
    TEST_ASSERT_EQUAL_UINT(12, Dcf77Decoder::month(*e));
}

void test_glitch_ignored_and_wide_pulse_does_not_false_sync() {
    // 1. A short 10 ms glitch mid-second must not abort an in-progress synced minute.
    const auto bits = makeFrameBits(2026, 12, 12, 6, 15, 20, false);
    Stream s;
    s.fsHz = 500;
    s.idle(500);
    s.bit(0);
    s.idle(1000); // minute sync
    for (size_t i = 0; i < bits.size(); ++i) {
        if (i == 10) {
            s.pulse(bits[i] ? 200u : 100u, 500u);
            s.pulse(10u, 500u); // 10 ms RF spike mid-second (< 50 ms pulseMin_)
        } else {
            s.bit(bits[i], 1000u);
        }
    }
    s.idle(1000);
    s.bit(0);
    runDecode(s);
    const DecodeEvent *e = firstOf(Dcf77Frame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_BITS_LOW(ErrorFlags, e->flags);
    TEST_ASSERT_BITS_HIGH(DecodeEvent::Glitch, e->flags);
    TEST_ASSERT_EQUAL_UINT(59, Dcf77Decoder::bits(*e));
    TEST_ASSERT_EQUAL_UINT(15, Dcf77Decoder::hour(*e));
    TEST_ASSERT_EQUAL_UINT(20, Dcf77Decoder::minute(*e));

    // 2. A 400 ms invalid wide pulse must clear prevPulseStart_ so the next valid pulse
    //    ~2 s after the previous good pulse does NOT falsely trigger minute sync.
    Stream s2;
    s2.fsHz = 500;
    s2.idle(500);
    s2.bit(0);          // t=0.5s (valid)
    s2.pulse(400u, 1000u); // t=1.5s (invalid > 260 ms)
    s2.bit(0);          // t=2.5s (2.0s after t=0.5s - must NOT false-sync!)
    s2.bit(1);          // t=3.5s
    runDecode(s2);
    TEST_ASSERT_NULL(firstOf(Dcf77Frame));
    TEST_ASSERT_NOT_NULL(firstOf(Dcf77Fragment));
}

void test_leap_second_60_pulse_minute() {
    // Legal leap-second minute: A2 (bit 19) = 1, followed by an extra 0-bit at second 59, then 2 s gap.
    const auto bits = makeFrameBits(2026, 12, 31, 4, 23, 59, false, false, false, true);
    Stream s;
    s.fsHz = 200;
    s.idle(500);
    s.bit(0);
    s.idle(1000); // minute sync
    s.minute(bits, false); // bits 0..58
    s.bit(0, 1000u);       // bit 59 = 0 (leap second)
    s.idle(1000u);         // blank second 60
    s.bit(0);              // next minute bit 0
    runDecode(s);
    const DecodeEvent *e = firstOf(Dcf77Frame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_BITS_LOW(Problems, e->flags);
    TEST_ASSERT_TRUE(Dcf77Decoder::leapAnnounce(*e));
    TEST_ASSERT_EQUAL_UINT(59, Dcf77Decoder::bits(*e));
    TEST_ASSERT_EQUAL_UINT(23, Dcf77Decoder::hour(*e));
    TEST_ASSERT_EQUAL_UINT(59, Dcf77Decoder::minute(*e));
}

void test_independent_polarity_setting_and_rebuild_from_bits() {
    Settings a, b;
    a.protocol = b.protocol = Protocol::Dcf77;
    a.enabled = b.enabled = 1;
    TEST_ASSERT_TRUE(a.valid());
    TEST_ASSERT_EQUAL_UINT32(a.hash(), b.hash());
    b.dcf77Inverted = 1;
    TEST_ASSERT_TRUE(b.valid());
    TEST_ASSERT_NOT_EQUAL(a.hash(), b.hash());
    TEST_ASSERT_TRUE(a != b);
    // Changing UART polarity must not change DCF77's own setting or Detail line.
    Settings c = a;
    c.uart.inverted = 1;
    TEST_ASSERT_EQUAL_UINT8(0, c.dcf77Inverted);

    // Round-trip buildFrameFromBits from packed raw bytes.
    const auto bits = makeFrameBits(2026, 12, 12, 6, 14, 47, false);
    uint8_t raw[8] = {};
    for (unsigned i = 0; i < 59u; ++i)
        if (bits[i]) raw[i / 8u] |= uint8_t(1u << (i % 8u));
    DecodeEvent rebuilt;
    Dcf77Decoder::buildFrameFromBits(raw, 59u, 100, 2000, 0, 3, rebuilt);
    TEST_ASSERT_EQUAL_UINT8(Dcf77Frame, rebuilt.kind);
    TEST_ASSERT_BITS_LOW(ErrorFlags, rebuilt.flags);
    TEST_ASSERT_EQUAL_UINT(14, Dcf77Decoder::hour(rebuilt));
    TEST_ASSERT_EQUAL_UINT(47, Dcf77Decoder::minute(rebuilt));
    TEST_ASSERT_EQUAL_UINT(26, Dcf77Decoder::year(rebuilt));
    TEST_ASSERT_EQUAL_UINT(3, groupOf(rebuilt));
}

void test_envelope_77k5_ook_am_alias_guard_and_squelch() {
    // Verify Fs alias guard rejects unusable rates (exact 500 S/s -> DC alias, 1000 S/s -> Nyquist
    // alias, 163.8 S/s -> < 250 S/s, 327.665 S/s -> 7.3 Hz from Nyquist) and accepts clean Roll rates.
    TEST_ASSERT_FALSE(EnvelopeStream::supportedRate(Rational{500, 1}));
    TEST_ASSERT_FALSE(EnvelopeStream::supportedRate(Rational{1000, 1}));
    TEST_ASSERT_FALSE(EnvelopeStream::supportedRate(Rational{1638, 10}));
    TEST_ASSERT_FALSE(EnvelopeStream::supportedRate(Rational{10000000, 30519})); // 327.665 S/s (10 s/div, near Nyquist)
    TEST_ASSERT_TRUE(EnvelopeStream::supportedRate(Rational{65536, 100}));       // 655.36 S/s (5 s/div)
    TEST_ASSERT_TRUE(EnvelopeStream::supportedRate(Rational{16384, 10}));        // 1638.4 S/s (2 s/div)
    TEST_ASSERT_TRUE(EnvelopeStream::supportedRate(Rational{16384, 1}));         // 16.384 kS/s (200 ms/div)
    TEST_ASSERT_TRUE(EnvelopeStream::supportedRate(Rational{200000, 1}));        // 200 kS/s (oversampled)
    // Oversampled side: Fs/2 within 80 Hz above the carrier beats the same way (guard boundary at 155.16 kS/s).
    TEST_ASSERT_FALSE(EnvelopeStream::supportedRate(Rational{155000, 1}));       // 155 kS/s: carrier at Nyquist
    TEST_ASSERT_FALSE(EnvelopeStream::supportedRate(Rational{155100, 1}));       // 50 Hz from Nyquist
    TEST_ASSERT_FALSE(EnvelopeStream::supportedRate(Rational{155159, 1}));       // 79.5 Hz from Nyquist
    TEST_ASSERT_TRUE(EnvelopeStream::supportedRate(Rational{155160, 1}));        // 80 Hz: the first supported rate
    TEST_ASSERT_TRUE(EnvelopeStream::supportedRate(Rational{156250, 1}));        // 156.25 kS/s, 625 Hz from Nyquist

    const auto bits = makeFrameBits(2026, 12, 12, 6, 14, 15, false);
    const auto runCase = [&](Rational fs, double modDepth, bool squareWave, int ampCodes) {
        const double rate = fs.value();
        const uint32_t total = uint32_t(rate * 64.5);
        std::vector<uint16_t> samples(total);
        constexpr double TwoPi = 6.28318530717958647692;
        for (uint32_t i = 0; i < total; ++i) {
            const double t = double(i) / rate;
            bool inPulse = false;
            if (t >= 1.0 && t < 1.1) inPulse = true;
            else if (t >= 3.0 && t < 62.0) {
                const int sec = int(t - 3.0);
                const double frac = (t - 3.0) - sec;
                if (sec >= 0 && sec < 59 && frac < (bits[size_t(sec)] ? 0.200 : 0.100)) inPulse = true;
            } else if (t >= 63.0 && t < 63.1) {
                inPulse = true;
            }
            const double amp = ampCodes * (inPulse ? (1.0 - modDepth) : 1.0);
            const double s = std::sin(TwoPi * 77500.0 * t + 0.7);
            const double v = squareWave ? (s >= 0.0 ? amp * 0.5 : -amp * 0.5) : (amp * 0.5 * s);
            const int c = int(std::lround(v));
            const int8_t sc = int8_t(c < -127 ? -127 : c > 127 ? 127 : c);
            samples[i] = uint16_t(uint8_t(sc));
        }
        scope::FrameMetadata m;
        m.layout = scope::Layout::Linear;
        m.samples = total;
        m.ring = total;
        m.samplesPerSecond = fs;
        m.channels[0].enabled = true;
        m.channels[0].calibrated = true;
        m.channels[0].voltsPerCode = 0.03125;
        m.channels[0].zeroCode = 0.0;
        m.channels[0].coupling = scope::Coupling::Ac;
        const uint16_t *banks[4] = {samples.data(), nullptr, nullptr, nullptr};
        scope::FrameView frame(m, banks, total);
        TEST_ASSERT_TRUE(frame.valid());

        EnvelopeStream env;
        env.begin(fs, scope::Channel::Ch1);
        Dcf77Decoder dec;
        Dcf77Options opt;
        TEST_ASSERT_TRUE(dec.configure(opt, fs));
        result.reset(RecordKey{1, 1, 0, 0, total, 0xABCD, true}, 0, Protocol::Dcf77);
        result.samplesPerSecond = fs;
        Transition tr[ThresholdStream::Block + 1];
        bool started = false;
        for (uint32_t pos = 0; pos < total; pos += ThresholdStream::Block) {
            const uint32_t n = (total - pos < ThresholdStream::Block) ? (total - pos) : ThresholdStream::Block;
            const unsigned cnt = env.scan(frame, pos, n, tr);
            if (!started && env.initialLevel() >= 0) {
                dec.start(result, env.initialLevel());
                started = true;
            }
            if (started && cnt) dec.feed(tr, cnt, result);
        }
        TEST_ASSERT_TRUE(started);
        dec.finish(total, result);
        const DecodeEvent *e = firstOf(Dcf77Frame);
        TEST_ASSERT_NOT_NULL(e);
        TEST_ASSERT_BITS_LOW(Problems, e->flags);
        TEST_ASSERT_EQUAL_UINT(59, Dcf77Decoder::bits(*e));
        TEST_ASSERT_EQUAL_UINT(14, Dcf77Decoder::hour(*e));
        TEST_ASSERT_EQUAL_UINT(15, Dcf77Decoder::minute(*e));
    };
    runCase(Rational{16384, 10}, 1.0, true, 110);          // OOK square at 2 s/div
    runCase(Rational{16384, 10}, 0.80, false, 100);        // 80% AM sine at 2 s/div
    runCase(Rational{65536, 100}, 1.0, true, 110);         // OOK square at 5 s/div
    runCase(Rational{65536, 100}, 0.80, false, 100);       // 80% AM sine at 5 s/div

    // The first supported oversampled rate keeps the envelope at the worst carrier phase (samples
    // start on zero crossings): a 100 ms carrier drop still gives one fall and one rise in place.
    {
        const Rational over{155160, 1};
        const uint32_t n = 93096; // 0.6 s
        std::vector<uint16_t> rf(n);
        for (uint32_t i = 0; i < n; ++i) {
            const double t = double(i) / over.value();
            const double amp = (t >= 0.3 && t < 0.4) ? 0.0 : 50.0;
            rf[i] = uint16_t(uint8_t(int8_t(std::lround(amp * std::sin(6.28318530717958647692 * 77500.0 * t)))));
        }
        scope::FrameMetadata om;
        om.layout = scope::Layout::Linear;
        om.samples = om.ring = n;
        om.samplesPerSecond = over;
        om.channels[0].enabled = om.channels[0].calibrated = true;
        om.channels[0].voltsPerCode = 0.03125;
        const uint16_t *obanks[4] = {rf.data(), nullptr, nullptr, nullptr};
        scope::FrameView oframe(om, obanks, n);
        TEST_ASSERT_TRUE(oframe.valid());
        EnvelopeStream oenv;
        oenv.begin(over, scope::Channel::Ch1);
        std::vector<Transition> edges;
        Transition otr[ThresholdStream::Block + 1];
        for (uint32_t pos = 0; pos < n; pos += ThresholdStream::Block) {
            const unsigned c = oenv.scan(oframe, pos, (n - pos < ThresholdStream::Block) ? (n - pos) : ThresholdStream::Block, otr);
            edges.insert(edges.end(), otr, otr + c);
        }
        TEST_ASSERT_EQUAL_UINT(2, edges.size());
        TEST_ASSERT_EQUAL_UINT8(0, edges[0].level);
        TEST_ASSERT_EQUAL_UINT8(1, edges[1].level);
        TEST_ASSERT_UINT32_WITHIN(over.numerator / 50, over.numerator * 3 / 10, edges[0].index); // within 20 ms
        TEST_ASSERT_UINT32_WITHIN(over.numerator / 50, over.numerator * 4 / 10, edges[1].index);
    }

    // Squelch check: +-2 code ADC noise alone must produce zero transitions.
    const Rational fs{16384, 10};
    const uint32_t nNoise = 8192;
    std::vector<uint16_t> noise(nNoise);
    for (uint32_t i = 0; i < nNoise; ++i) noise[i] = uint16_t(uint8_t(int8_t((i % 5u) - 2)));
    scope::FrameMetadata nm;
    nm.layout = scope::Layout::Linear;
    nm.samples = nm.ring = nNoise;
    nm.samplesPerSecond = fs;
    nm.channels[0].enabled = nm.channels[0].calibrated = true;
    nm.channels[0].voltsPerCode = 0.03125;
    const uint16_t *nbanks[4] = {noise.data(), nullptr, nullptr, nullptr};
    scope::FrameView nframe(nm, nbanks, nNoise);
    EnvelopeStream nenv;
    nenv.begin(fs, scope::Channel::Ch1);
    Transition tr[ThresholdStream::Block + 1];
    unsigned totalEdges = 0;
    for (uint32_t pos = 0; pos < nNoise; pos += ThresholdStream::Block)
        totalEdges += nenv.scan(nframe, pos, (nNoise - pos < ThresholdStream::Block) ? (nNoise - pos) : ThresholdStream::Block, tr);
    TEST_ASSERT_EQUAL_UINT(0, totalEdges);
}

void test_roll_history_formatting_and_scan_at() {
    // 1. Verify FrameMetadata::hasRollPhase() distinguishes live Roll from recalled rolling captures.
    scope::FrameMetadata recalled;
    recalled.rolling = true;
    recalled.rollPhase = scope::FrameMetadata::NoRollPhase;
    TEST_ASSERT_FALSE(recalled.hasRollPhase());
    recalled.rollPhase = 0;
    TEST_ASSERT_TRUE(recalled.hasRollPhase());

    // 2. Verify ThresholdStream::scanAt stamps monotonic baseIndex coordinates across sliding windows.
    const Rational fs{200, 1};
    const uint32_t total = 200; // 1 s: 100 ms active-low pulse at t=0.2..0.3 s (indices 40..60)
    std::vector<uint16_t> samples(total, uint16_t(uint8_t(int8_t(80))));
    for (uint32_t i = 40; i < 60; ++i) samples[i] = uint16_t(uint8_t(int8_t(-80)));
    scope::FrameMetadata m;
    m.layout = scope::Layout::Linear;
    m.samples = m.ring = total;
    m.samplesPerSecond = fs;
    m.channels[0].enabled = m.channels[0].calibrated = true;
    m.channels[0].voltsPerCode = 0.03125;
    const uint16_t *banks[4] = {samples.data(), nullptr, nullptr, nullptr};
    scope::FrameView frame(m, banks, total);
    ThresholdCodes codes = ThresholdCodes::of(m.channels[0], 0, 200);
    TEST_ASSERT_EQUAL_INT(int(ThresholdCodes::Status::Ok), int(codes.status));
    ThresholdStream ts;
    ts.begin(codes, 0, scope::Channel::Ch1);
    Transition tr[ThresholdStream::Block + 1];
    unsigned n1 = ts.scanAt(frame, 0, 100, tr, 5000u);
    TEST_ASSERT_EQUAL_UINT(2, n1);
    TEST_ASSERT_EQUAL_UINT32(5040u, tr[0].index);
    TEST_ASSERT_EQUAL_UINT8(0, tr[0].level);
    TEST_ASSERT_EQUAL_UINT32(5060u, tr[1].index);
    TEST_ASSERT_EQUAL_UINT8(1, tr[1].level);

    // 3. Verify off-window retained history entry (first=last=0, Note flag) renders cleanly in Table, Detail, CSV.
    const auto bits = makeFrameBits(2026, 12, 12, 6, 14, 47, false);
    uint8_t raw[8] = {};
    for (unsigned i = 0; i < 59u; ++i)
        if (bits[i]) raw[i / 8u] |= uint8_t(1u << (i % 8u));
    result.reset(RecordKey{1, 1, 0, 0, 1000, 0x5555, true}, 0, Protocol::Dcf77);
    result.samplesPerSecond = fs;
    result.samples = result.processed = 1000;
    result.status = DecodeStatus::Done;
    DecodeEvent ev;
    Dcf77Decoder::buildFrameFromBits(raw, 59u, 0, 0, Note, 0, ev);
    const uint16_t off = result.reserve(8);
    std::memcpy(result.pool(off), raw, 8);
    ev.payload = off;
    ev.count = 8;
    TEST_ASSERT_TRUE(result.append(ev));

    TableText::Line row{}, d1{};
    TableText::row(result, 0, TableText::unit(result), false, row);
    TEST_ASSERT_NOT_NULL(std::strstr(row, "hist"));
    TEST_ASSERT_NOT_NULL(std::strstr(row, "2026-12-12 14:47 Sat"));
    TEST_ASSERT_NOT_NULL(std::strstr(row, "ok"));
    TEST_ASSERT_FALSE(TableText::error(result.event(0)));

    Settings st;
    st.protocol = Protocol::Dcf77;
    st.dcf77Carrier = 1;
    TEST_ASSERT_TRUE(TableText::detail(result, 0, st, 1, d1));
    TEST_ASSERT_NOT_NULL(std::strstr(d1, "history (scrolled off Roll window)"));

    exporting::DecodeCsvStream csv;
    exporting::CsvContext ctx;
    TEST_ASSERT_TRUE(csv.begin(result, ctx));
    std::string out;
    uint8_t buf[128];
    while (const size_t n = csv.read(buf, sizeof buf)) out.append(reinterpret_cast<const char *>(buf), n);
    TEST_ASSERT_NOT_NULL(std::strstr(out.c_str(), ",NOTE,"));
    TEST_ASSERT_NOT_NULL(std::strstr(out.c_str(), ",1447,16,"));
}

namespace {
// Synthesize a continuous idle-high baseband DCF77 waveform at `fsHz` containing a leading sync
// pulse at t=1.0 s, each 59-bit minute in `minutes` (starting at t=3.0 s, 60 s per minute), plus
// `trailingBits` pulses of a following live minute.
std::vector<uint16_t> makeBasebandRollSignal(const std::vector<std::vector<uint8_t>> &minutes,
                                             uint32_t fsHz, unsigned trailingBits) {
    const double totalSec = 3.0 + double(minutes.size()) * 60.0 + double(trailingBits) + 2.0;
    const uint32_t total = uint32_t(totalSec * fsHz);
    const uint16_t hi = uint16_t(uint8_t(int8_t(80)));
    const uint16_t lo = uint16_t(uint8_t(int8_t(-80)));
    std::vector<uint16_t> samples(total, hi);
    const auto pulse = [&](double startSec, double widthSec) {
        const uint32_t a = uint32_t(std::lround(startSec * fsHz));
        const uint32_t b = uint32_t(std::lround((startSec + widthSec) * fsHz));
        for (uint32_t i = a; i < b && i < total; ++i) samples[i] = lo;
    };
    pulse(1.0, 0.100); // Precursor pulse so t=3.0 s creates a 2 s minute-sync gap.
    double t = 3.0;
    for (const auto &bits : minutes) {
        for (size_t s = 0; s < bits.size(); ++s) pulse(t + double(s), bits[s] ? 0.200 : 0.100);
        t += 60.0;
    }
    for (unsigned s = 0; s < trailingBits; ++s) pulse(t + double(s), (s & 1u) ? 0.200 : 0.100);
    return samples;
}

scope::FrameMetadata makeRollMeta(uint32_t fsHz, uint32_t len, uint32_t seq, uint64_t tsUs,
                                  uint64_t rollPhase, bool rolling = true) {
    scope::FrameMetadata m;
    m.layout = scope::Layout::Linear;
    m.samples = len;
    m.ring = len;
    m.sequence = seq;
    m.timestampUs = tsUs;
    m.rolling = rolling;
    m.rollPhase = rollPhase;
    m.timebaseNs = 2'000'000'000ULL; // 2 s/div (required by FrameMetadata::valid() when rolling)
    m.samplesPerSecond = Rational{fsHz, 1};
    m.channels[0].enabled = true;
    m.channels[0].calibrated = true;
    m.channels[0].voltsPerCode = 0.03125;
    m.channels[0].zeroCode = 0.0;
    m.channels[0].coupling = scope::Coupling::Dc;
    return m;
}

const ResultSet *decodeWindow(DecodeJob &job, const std::vector<uint16_t> &sig, uint32_t fsHz,
                              uint32_t offset, uint32_t len, uint32_t seq, uint64_t tsUs,
                              uint64_t rollPhase, bool rolling = true) {
    scope::FrameMailbox mailbox;
    TEST_ASSERT_TRUE(mailbox.begin());
    const auto m = makeRollMeta(fsHz, len, seq, tsUs, rollPhase, rolling);
    const uint16_t *banks[4] = {sig.data() + offset, nullptr, nullptr, nullptr};
    scope::FrameView view(m, banks, len);
    TEST_ASSERT_TRUE(view.valid());
    TEST_ASSERT_TRUE(mailbox.publish(view));
    scope::FrameLease lease;
    TEST_ASSERT_TRUE(mailbox.acquire(lease));
    TEST_ASSERT_TRUE(job.offer(lease));
    while (job.step({})) {}
    return job.results().published();
}

Settings makeDcf77BasebandSettings() {
    Settings st;
    st.enabled = true;
    st.protocol = Protocol::Dcf77;
    st.channel = 0;
    st.dcf77Carrier = 0;
    st.dcf77Inverted = 0;
    st.hysteresis = Hysteresis::Manual;
    st.hysteresisMv = 200;
    st.thresholdMv[0] = 0;
    return st;
}
} // namespace

void test_roll_decode_job_sliding_windows_and_history() {
    constexpr uint32_t Fs = 200;
    const auto m1 = makeFrameBits(2026, 12, 12, 6, 14, 47, false);
    const auto m2 = makeFrameBits(2026, 12, 12, 6, 14, 48, false);
    const auto sig = makeBasebandRollSignal({m1, m2}, Fs, 6);

    auto job = std::make_unique<DecodeJob>();
    job->configure(makeDcf77BasebandSettings());

    constexpr uint32_t Win = 4000;  // 20 s Roll window
    constexpr uint32_t Step = 2000; // 10 s slide (50% overlap)
    constexpr uint64_t BaseTs = 10'000'000ULL;
    uint32_t seq = 1;
    const ResultSet *pub = nullptr;

    // Slide overlapping windows from t=0 to t=130 s (winStart=0..22000).
    for (uint32_t start = 0; start + Win <= sig.size(); start += Step) {
        const uint64_t tsUs = BaseTs + uint64_t(start) * 1'000'000ULL / Fs;
        pub = decodeWindow(*job, sig, Fs, start, Win, seq++, tsUs, start);
        TEST_ASSERT_NOT_NULL(pub);
        TEST_ASSERT_EQUAL_INT(int(DecodeStatus::Done), int(pub->status));
        // Every published event must stay strictly within [0, Win].
        for (unsigned i = 0; i < pub->count(); ++i) {
            const auto &e = pub->event(i);
            TEST_ASSERT_LESS_OR_EQUAL_UINT32(Win, e.first);
            TEST_ASSERT_LESS_OR_EQUAL_UINT32(Win, e.last);
            TEST_ASSERT_TRUE(e.first <= e.last);
        }
    }

    // At the final window (t=110..130 s):
    // - Event 0: Minute 14:47 (scrolled off -> first=last=0, Note flag, TableText shows "hist")
    // - Event 1: Minute 14:48 (ended at t=121.1 s -> still in window, NO Note flag)
    // - Event 2: Live fragment of the third minute (started at t=123.0 s -> in window)
    TEST_ASSERT_NOT_NULL(pub);
    TEST_ASSERT_EQUAL_UINT(3, pub->count());

    const auto &e0 = pub->event(0);
    TEST_ASSERT_EQUAL_UINT8(Dcf77Frame, e0.kind);
    TEST_ASSERT_EQUAL_UINT(14, Dcf77Decoder::hour(e0));
    TEST_ASSERT_EQUAL_UINT(47, Dcf77Decoder::minute(e0));
    TEST_ASSERT_EQUAL_UINT32(0, e0.first);
    TEST_ASSERT_EQUAL_UINT32(0, e0.last);
    TEST_ASSERT_BITS_HIGH(Note, e0.flags);
    TableText::Line row0{};
    TableText::row(*pub, 0, TableText::unit(*pub), false, row0);
    TEST_ASSERT_NOT_NULL(std::strstr(row0, "hist"));
    TEST_ASSERT_NOT_NULL(std::strstr(row0, "14:47"));

    const auto &e1 = pub->event(1);
    TEST_ASSERT_EQUAL_UINT8(Dcf77Frame, e1.kind);
    TEST_ASSERT_EQUAL_UINT(14, Dcf77Decoder::hour(e1));
    TEST_ASSERT_EQUAL_UINT(48, Dcf77Decoder::minute(e1));
    TEST_ASSERT_EQUAL_UINT32(0, e1.first);
    TEST_ASSERT_TRUE(e1.last > 0 && e1.last <= Win);
    TEST_ASSERT_BITS_LOW(Note, e1.flags);

    const auto &e2 = pub->event(2);
    TEST_ASSERT_EQUAL_UINT8(Dcf77Frame, e2.kind);
    TEST_ASSERT_TRUE(Dcf77Decoder::bits(e2) > 0 && Dcf77Decoder::bits(e2) < 59);
    TEST_ASSERT_BITS_HIGH(DecodeEvent::Cut, e2.flags);
    TEST_ASSERT_TRUE(e2.first > 0 && e2.last > e2.first && e2.last <= Win);
    TEST_ASSERT_BITS_LOW(Note, e2.flags);
}

// While the Roll history fills, rollPhase stays 0 and the oldest point's timestamp is recomputed from the
// growing size: integer rounding can move it back by 1 us (seen on the ZT703S). The same stream goes on: the
// minute already harvested stays one in-window event, neither detached nor harvested again.
void test_roll_decode_job_fill_timestamp_rounding() {
    constexpr uint32_t Fs = 200;
    const auto m1 = makeFrameBits(2026, 12, 12, 6, 14, 47, false);
    const auto sig = makeBasebandRollSignal({m1}, Fs, 8); // 14:47 ends at 61.2 s (point 12240) of 71 s.
    auto job = std::make_unique<DecodeJob>();
    job->configure(makeDcf77BasebandSettings());
    constexpr uint64_t BaseTs = 10'000'000ULL;
    uint32_t seq = 1;
    const ResultSet *pub = nullptr;
    for (uint32_t len = 1000; len <= 14000; len += 1000) {
        const uint64_t ts = len == 14000 ? BaseTs - 1 : BaseTs; // After 14:47 is harvested (13000): 1 us back.
        pub = decodeWindow(*job, sig, Fs, 0, len, seq++, ts, 0);
    }
    TEST_ASSERT_NOT_NULL(pub);
    unsigned frames = 0;
    for (unsigned i = 0; i < pub->count(); ++i) {
        const auto &e = pub->event(i);
        if (e.kind != Dcf77Frame || Dcf77Decoder::bits(e) != 59) continue;
        ++frames;
        TEST_ASSERT_EQUAL_UINT(47, Dcf77Decoder::minute(e));
        TEST_ASSERT_BITS_LOW(Note, e.flags);
        TEST_ASSERT_TRUE(e.last > e.first);
    }
    TEST_ASSERT_EQUAL_UINT(1, frames);
}

void test_roll_decode_job_reset_detaches_history() {
    constexpr uint32_t Fs = 200;
    constexpr uint32_t Win = 4000;
    constexpr uint32_t Step = 2000;
    const auto mOld = makeFrameBits(2026, 12, 12, 6, 14, 47, false);
    const auto mNew = makeFrameBits(2026, 12, 12, 6, 15, 01, false);
    const auto sigOld = makeBasebandRollSignal({mOld}, Fs, 8);
    const auto sigNew = makeBasebandRollSignal({mNew}, Fs, 8);

    auto job = std::make_unique<DecodeJob>();
    job->configure(makeDcf77BasebandSettings());

    // Session 1: decode Minute 14:47 completely (rollPhase advances past 10000).
    uint32_t seq = 1;
    constexpr uint64_t Session1Ts = 10'000'000ULL;
    const ResultSet *pub = nullptr;
    for (uint32_t start = 0; start + Win <= sigOld.size(); start += Step) {
        const uint64_t tsUs = Session1Ts + uint64_t(start) * 1'000'000ULL / Fs;
        pub = decodeWindow(*job, sigOld, Fs, start, Win, seq++, tsUs, start);
    }
    TEST_ASSERT_NOT_NULL(pub);
    TEST_ASSERT_TRUE(pub->count() >= 1);
    TEST_ASSERT_EQUAL_UINT(14, Dcf77Decoder::hour(pub->event(0)));
    TEST_ASSERT_EQUAL_UINT(47, Dcf77Decoder::minute(pub->event(0)));

    // Session 2: RollingBuffer::reset() sets rollPhase back to 0 (e.g. V/div, HOLD->RUN, overflow)
    // and jumps timestampUs forward. First snapshot is short (ring still filling: 2000 samples).
    constexpr uint64_t Session2Ts = 120'000'000ULL;
    pub = decodeWindow(*job, sigNew, Fs, 0, 2000, seq++, Session2Ts, 0);
    TEST_ASSERT_NOT_NULL(pub);
    TEST_ASSERT_TRUE(pub->count() >= 1);
    // Retained 14:47 from Session 1 MUST be detached (first=last=0, Note), NEVER mapped onto Session 2!
    TEST_ASSERT_EQUAL_UINT8(Dcf77Frame, pub->event(0).kind);
    TEST_ASSERT_EQUAL_UINT(14, Dcf77Decoder::hour(pub->event(0)));
    TEST_ASSERT_EQUAL_UINT(47, Dcf77Decoder::minute(pub->event(0)));
    TEST_ASSERT_EQUAL_UINT32(0, pub->event(0).first);
    TEST_ASSERT_EQUAL_UINT32(0, pub->event(0).last);
    TEST_ASSERT_BITS_HIGH(Note, pub->event(0).flags);

    // Pre-fill reset check: another reset while rollPhase is STILL 0, detected by timestamp jump!
    constexpr uint64_t Session3Ts = 125'000'000ULL;
    for (uint32_t start = 0; start + Win <= sigNew.size(); start += Step) {
        const uint64_t tsUs = Session3Ts + uint64_t(start) * 1'000'000ULL / Fs;
        pub = decodeWindow(*job, sigNew, Fs, start, Win, seq++, tsUs, start);
        // Throughout Session 3, even when Session 3 reaches the same rollPhase numbers Session 1 had,
        // the detached 14:47 row must remain first=last=0 with Note!
        TEST_ASSERT_EQUAL_UINT32(0, pub->event(0).first);
        TEST_ASSERT_EQUAL_UINT32(0, pub->event(0).last);
        TEST_ASSERT_BITS_HIGH(Note, pub->event(0).flags);
    }

    // Session 3's own minute (15:01) must be harvested cleanly right after detached 14:47!
    TEST_ASSERT_TRUE(pub->count() >= 2);
    TEST_ASSERT_EQUAL_UINT8(Dcf77Frame, pub->event(1).kind);
    TEST_ASSERT_EQUAL_UINT(15, Dcf77Decoder::hour(pub->event(1)));
    TEST_ASSERT_EQUAL_UINT(1, Dcf77Decoder::minute(pub->event(1)));
    TEST_ASSERT_BITS_LOW(Note, pub->event(1).flags);
    TEST_ASSERT_TRUE(pub->event(1).last > 0 && pub->event(1).last <= Win);
}

void test_roll_decode_job_skipped_window_revoke_and_recalled() {
    constexpr uint32_t Fs = 200;
    constexpr uint32_t Win = 4000;
    constexpr uint32_t Step = 2000;
    const auto m1 = makeFrameBits(2026, 12, 12, 6, 14, 47, false);
    const auto m2 = makeFrameBits(2026, 12, 12, 6, 14, 48, false);
    const auto mRecalled = makeFrameBits(2026, 12, 12, 6, 22, 33, false);
    const auto sig = makeBasebandRollSignal({m1, m2}, Fs, 3);
    const auto recalledSig = makeBasebandRollSignal({mRecalled}, Fs, 2);

    auto job = std::make_unique<DecodeJob>();
    job->configure(makeDcf77BasebandSettings());

    constexpr uint64_t BaseTs = 20'000'000ULL;
    uint32_t seq = 1;
    const ResultSet *pub = nullptr;

    // 1. Decode through Minute 1 (ends at ~12220; minute gap completes at 12620).
    for (uint32_t start = 0; start <= 10000; start += Step) {
        const uint64_t tsUs = BaseTs + uint64_t(start) * 1'000'000ULL / Fs;
        pub = decodeWindow(*job, sig, Fs, start, Win, seq++, tsUs, start);
    }
    TEST_ASSERT_NOT_NULL(pub);
    TEST_ASSERT_TRUE(pub->count() >= 1);
    TEST_ASSERT_EQUAL_UINT(14, Dcf77Decoder::hour(pub->event(0)));
    TEST_ASSERT_EQUAL_UINT(47, Dcf77Decoder::minute(pub->event(0)));

    // 2. Recalled rolling capture (rolling=true, rollPhase=NoRollPhase) must take the normal
    // single-record path without leaking Roll history or wrapping uint64_t rollPhase.
    pub = decodeWindow(*job, recalledSig, Fs, 0, uint32_t(recalledSig.size()), seq++,
                       BaseTs + 90'000'000ULL, scope::FrameMetadata::NoRollPhase, true);
    TEST_ASSERT_NOT_NULL(pub);
    TEST_ASSERT_EQUAL_INT(int(DecodeStatus::Done), int(pub->status));
    const DecodeEvent *recFrame = nullptr;
    for (unsigned i = 0; i < pub->count(); ++i) {
        if (pub->event(i).kind == Dcf77Frame) { recFrame = &pub->event(i); break; }
    }
    TEST_ASSERT_NOT_NULL(recFrame);
    TEST_ASSERT_EQUAL_UINT(22, Dcf77Decoder::hour(*recFrame));
    TEST_ASSERT_EQUAL_UINT(33, Dcf77Decoder::minute(*recFrame));
    TEST_ASSERT_BITS_LOW(Note, recFrame->flags);
    TEST_ASSERT_TRUE(recFrame->first > 0 && recFrame->last > recFrame->first);

    // 3. Resume the SAME continuous Roll stream with a wide window (70 s = 14000 samples) that
    // still contains the entire 59-bit Minute 1 + minute gap after the non-Roll pause: the decoder
    // re-emits Minute 1 from position_=0, and harvest deduplication MUST keep count1447 == 1!
    const uint32_t wideWin = 14000;
    const uint32_t resumeStart = 100;
    // Start a fresh job at wideWin so both Window 1 and post-recalled Window 2 hold all of Minute 1.
    {
        auto dedupeJob = std::make_unique<DecodeJob>();
        dedupeJob->configure(makeDcf77BasebandSettings());
        const ResultSet *dp = decodeWindow(*dedupeJob, sig, Fs, 0, wideWin, 1, BaseTs, 0);
        TEST_ASSERT_NOT_NULL(dp);
        unsigned c1 = 0;
        for (unsigned i = 0; i < dp->count(); ++i)
            if (dp->event(i).kind == Dcf77Frame && Dcf77Decoder::minute(dp->event(i)) == 47) ++c1;
        TEST_ASSERT_EQUAL_UINT(1, c1);

        // Interleave a non-Roll recalled capture (restarts stream, keeps timeline/history).
        decodeWindow(*dedupeJob, recalledSig, Fs, 0, uint32_t(recalledSig.size()), 2,
                     BaseTs + 90'000'000ULL, scope::FrameMetadata::NoRollPhase, true);

        // Resume same Roll stream at rollPhase=100 (window [100..14100] still covers all of Minute 1!).
        dp = decodeWindow(*dedupeJob, sig, Fs, resumeStart, wideWin, 3,
                          BaseTs + uint64_t(resumeStart) * 1'000'000ULL / Fs, resumeStart);
        TEST_ASSERT_NOT_NULL(dp);
        unsigned c2 = 0;
        for (unsigned i = 0; i < dp->count(); ++i)
            if (dp->event(i).kind == Dcf77Frame && Dcf77Decoder::minute(dp->event(i)) == 47) ++c2;
        TEST_ASSERT_EQUAL_UINT(1, c2);
    }

    // 4. Mid-Roll revoke(): start decoding a Roll window, stop after 1 block, revoke(), then
    // decode the next window cleanly with no backwards time or duplicate minutes.
    {
        static uint32_t fakeCycle = 0;
        fakeCycle = 0;
        DecodeJob::Budget tinyBudget;
        tinyBudget.cycles = []() -> uint32_t { return fakeCycle += 100; };
        tinyBudget.limit = 1;

        scope::FrameMailbox mailbox;
        TEST_ASSERT_TRUE(mailbox.begin());
        const uint32_t revStart = 12000;
        const auto m = makeRollMeta(Fs, Win, seq++, BaseTs + uint64_t(revStart) * 1'000'000ULL / Fs, revStart);
        const uint16_t *banks[4] = {sig.data() + revStart, nullptr, nullptr, nullptr};
        TEST_ASSERT_TRUE(mailbox.publish(scope::FrameView(m, banks, Win)));
        scope::FrameLease lease;
        TEST_ASSERT_TRUE(mailbox.acquire(lease));
        TEST_ASSERT_TRUE(job->offer(lease));
        TEST_ASSERT_TRUE(job->step(tinyBudget)); // Still running after 1 block.
        TEST_ASSERT_TRUE(job->running());
        job->revoke();
        TEST_ASSERT_FALSE(job->running());
    }

    // 5. Skipped window (winStart = 20000 > prevNextSample = 14000) on the same Roll stream:
    // Minute 14:47 stays in history as `hist` exactly once, and the stream resumes cleanly.
    const uint32_t skipStart = 20000;
    pub = decodeWindow(*job, sig, Fs, skipStart, Win, seq++,
                       BaseTs + uint64_t(skipStart) * 1'000'000ULL / Fs, skipStart);
    TEST_ASSERT_NOT_NULL(pub);
    TEST_ASSERT_EQUAL_INT(int(DecodeStatus::Done), int(pub->status));
    unsigned count1447 = 0;
    for (unsigned i = 0; i < pub->count(); ++i)
        if (pub->event(i).kind == Dcf77Frame && Dcf77Decoder::hour(pub->event(i)) == 14 &&
            Dcf77Decoder::minute(pub->event(i)) == 47) {
            ++count1447;
            TEST_ASSERT_EQUAL_UINT32(0, pub->event(i).first);
            TEST_ASSERT_EQUAL_UINT32(0, pub->event(i).last);
            TEST_ASSERT_BITS_HIGH(Note, pub->event(i).flags);
        }
    TEST_ASSERT_EQUAL_UINT(1, count1447);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_complete_minute_idle_high_d4);
    RUN_TEST(test_dst_and_inverted_polarity);
    RUN_TEST(test_parity_and_framing_errors);
    RUN_TEST(test_partial_synced_frame_cut);
    RUN_TEST(test_sample_rate_limits);
    RUN_TEST(test_streaming_snapshot_does_not_disturb_frame);
    RUN_TEST(test_glitch_ignored_and_wide_pulse_does_not_false_sync);
    RUN_TEST(test_leap_second_60_pulse_minute);
    RUN_TEST(test_independent_polarity_setting_and_rebuild_from_bits);
    RUN_TEST(test_envelope_77k5_ook_am_alias_guard_and_squelch);
    RUN_TEST(test_roll_history_formatting_and_scan_at);
    RUN_TEST(test_roll_decode_job_sliding_windows_and_history);
    RUN_TEST(test_roll_decode_job_reset_detaches_history);
    RUN_TEST(test_roll_decode_job_skipped_window_revoke_and_recalled);
    RUN_TEST(test_roll_decode_job_fill_timestamp_rounding);
    return UNITY_END();
}
