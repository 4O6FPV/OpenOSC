// DShot decoder (src/decode/protocols/dshot.cpp) on a synthesized ESC signal line. Normal DShot: idle low,
// each bit T points, a 1 active for 0.75 T and a 0 for 0.375 T, MSB first, 16-bit frames. Bidirectional
// DShot: the line idles high (built inverted), the command CRC is complemented, and the ESC replies with a
// 21-bit GCR eRPM frame at 5/4 of the command rate.
#include "openosc/decode/protocols/dshot.hpp"
#include "openosc/decode/table_text.hpp"
#include <unity.h>
#include <cmath>
#include <cstring>
#include <vector>

using namespace openosc;
using namespace openosc::decoding;
using namespace openosc::decoding::protocols;

namespace {
ResultSet result;

unsigned coreCrc(unsigned v) { return (v ^ (v >> 4) ^ (v >> 8)) & 0xFu; }
uint16_t buildFrame(unsigned throttle, unsigned telem) {
    const uint16_t v = uint16_t((throttle << 1) | (telem & 1u));
    return uint16_t(v << 4 | coreCrc(v));
}
uint16_t buildBidiFrame(unsigned throttle, unsigned telem) { // Command CRC is complemented in bidi mode.
    const uint16_t v = uint16_t((throttle << 1) | (telem & 1u));
    return uint16_t(v << 4 | ((~coreCrc(v)) & 0xFu));
}
uint32_t gcr20(unsigned v12) { // 20-bit GCR of a reply value (inverted CRC appended, nibbles encoded).
    static const uint8_t enc[16] = {0x19, 0x1B, 0x12, 0x13, 0x1D, 0x15, 0x16, 0x17,
                                    0x1A, 0x09, 0x0A, 0x0B, 0x1E, 0x0D, 0x0E, 0x0F};
    const uint16_t d16 = uint16_t((v12 << 4) | ((~coreCrc(v12)) & 0xFu));
    uint32_t g = 0;
    for (int n = 3; n >= 0; --n) g = (g << 5) | enc[(d16 >> (n * 4)) & 0xF];
    return g;
}

struct Line {
    std::vector<uint8_t> levels;
    uint32_t T = 20;
    bool invert = false;
    void hold(int level, uint32_t points) { levels.insert(levels.end(), points, uint8_t(level)); }
    void idle(uint32_t points = 120) { hold(0, points); }
    void bit(int one) { const uint32_t high = one ? (3 * T) / 4 : (3 * T) / 8; hold(1, high); hold(0, T - high); }
    void frame(uint16_t f) { for (int i = 15; i >= 0; --i) bit((f >> i) & 1); }
    void reply(unsigned v12, double Tr) { // 21 GCR cells; the first cell is active (idle->active edge).
        const uint32_t g = gcr20(v12);
        int levels[21];
        int s = 1; // Effective-stream seed: on a real idle-high wire the reply begins by pulling active.
        levels[0] = s;
        for (int i = 19, c = 1; i >= 0; --i, ++c) { s ^= (g >> i) & 1; levels[c] = s; }
        // Cell c spans [round(c*Tr), round((c+1)*Tr)): a fractional Tr puts the cell boundaries off the
        // sample grid, exactly as a reply at a non-integer sample rate would appear on the wire.
        for (int c = 0; c < 21; ++c) {
            const uint32_t a = uint32_t(std::llround(c * Tr)), b = uint32_t(std::llround((c + 1) * Tr));
            hold(levels[c], b - a);
        }
    }
    uint32_t points() const { return uint32_t(levels.size()); }
    uint8_t first() const { return levels.empty() ? 0 : uint8_t(levels.front() ^ uint8_t(invert)); }
    std::vector<Transition> transitions() const {
        std::vector<Transition> out;
        for (uint32_t i = 1; i < levels.size(); ++i) {
            const uint8_t a = uint8_t(levels[i] ^ uint8_t(invert)), b = uint8_t(levels[i - 1] ^ uint8_t(invert));
            if (a != b) out.push_back({i, a, 0});
        }
        return out;
    }
};

void decode(const Line &line, bool bidi = false, const Rational &fs = Rational{8400000, 1}) {
    DshotDecoder decoder;
    DshotOptions o; o.bidirectional = bidi;
    TEST_ASSERT_TRUE(decoder.configure(o, fs));
    result.reset(RecordKey{}, 0, Protocol::Dshot);
    result.samplesPerSecond = fs;
    decoder.start(result, line.first());
    const auto t = line.transitions();
    decoder.feed(t.data(), unsigned(t.size()), result);
    decoder.finish(line.points(), result);
}
const DecodeEvent *firstOf(uint8_t kind) {
    for (unsigned i = 0; i < result.count(); ++i)
        if (result.event(i).kind == kind) return &result.event(i);
    return nullptr;
}
int indexOf(uint8_t kind) {
    for (unsigned i = 0; i < result.count(); ++i)
        if (result.event(i).kind == kind) return int(i);
    return -1;
}
// The table row of the first event of `kind` (which runs describe() -> the EDT/eRPM label) contains `needle`.
void rowHas(uint8_t kind, const char *needle) {
    const int idx = indexOf(kind);
    TEST_ASSERT_TRUE(idx >= 0);
    TableText::Unit u;
    TableText::Line out;
    TableText::row(result, unsigned(idx), u, false, out);
    TEST_ASSERT_NOT_NULL(std::strstr(out, needle));
}
// Build one bidirectional command + reply at the given bit period and decode it; return the reply event.
const DecodeEvent *decodeReply(unsigned v12, uint32_t T, const Rational &fs = Rational{8400000, 1}) {
    Line line; line.invert = true; line.T = T;
    line.idle();
    line.frame(buildBidiFrame(1500, 1));
    line.hold(0, 10 * T);
    line.reply(v12, T * 4.0 / 5.0);
    line.idle(8 * T);
    decode(line, /*bidi=*/true, fs);
    return firstOf(DshotTelemetry);
}
} // namespace

void setUp() { result.reset(RecordKey{}, 0, Protocol::Dshot); }
void tearDown() {}

void test_crc_vector() {
    const uint16_t f = buildFrame(1046, 0);
    TEST_ASSERT_EQUAL_UINT8(f & 0x0Fu, DshotDecoder::crcCore(f));
}

void test_gcr_table_is_invertible() {
    for (unsigned n = 0; n < 16; ++n)
        TEST_ASSERT_EQUAL_UINT8(n, DshotDecoder::decodeQuintet(DshotDecoder::encodeNibble(uint8_t(n))));
    TEST_ASSERT_EQUAL_UINT8(0xFF, DshotDecoder::decodeQuintet(0x00)); // Not a valid code.
}

void test_basic_throttles() {
    const struct { unsigned thr, tel; } cases[] = {{0, 0}, {1, 0}, {47, 1}, {48, 0}, {1024, 1}, {2047, 0}};
    for (auto c : cases) {
        Line line;
        line.idle(); line.frame(buildFrame(c.thr, c.tel)); line.idle();
        decode(line);
        const DecodeEvent *e = firstOf(DshotFrame);
        TEST_ASSERT_NOT_NULL(e);
        TEST_ASSERT_EQUAL_UINT(c.thr, DshotDecoder::throttle(*e));
        TEST_ASSERT_EQUAL_UINT(c.tel, DshotDecoder::telemetry(*e));
        TEST_ASSERT_FALSE(e->flags & CheckFailed);
        TEST_ASSERT_EQUAL_STRING("ok", TableText::code(*e));
    }
}

void test_auto_rate() {
    for (uint32_t T : {10u, 14u, 28u, 56u, 112u}) {
        Line line; line.T = T;
        line.idle(4 * T); line.frame(buildFrame(1234, 1)); line.idle(4 * T);
        decode(line);
        const DecodeEvent *e = firstOf(DshotFrame);
        TEST_ASSERT_NOT_NULL(e);
        TEST_ASSERT_EQUAL_UINT(1234, DshotDecoder::throttle(*e));
        TEST_ASSERT_TRUE(DshotDecoder::telemetry(*e));
        TEST_ASSERT_FALSE(e->flags & CheckFailed);
        TEST_ASSERT_EQUAL_UINT(T, DshotDecoder::period(*e));
    }
}

void test_bad_crc() {
    Line line;
    line.idle(); line.frame(uint16_t(buildFrame(1024, 0) ^ 0x1u)); line.idle();
    decode(line);
    const DecodeEvent *e = firstOf(DshotFrame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_TRUE(e->flags & CheckFailed);
    TEST_ASSERT_EQUAL_STRING("CRC", TableText::code(*e));
}

void test_two_frames() {
    Line line;
    line.idle(); line.frame(buildFrame(500, 0)); line.idle(); line.frame(buildFrame(1500, 1)); line.idle();
    decode(line);
    unsigned frames = 0;
    for (unsigned i = 0; i < result.count(); ++i) frames += result.event(i).kind == DshotFrame;
    TEST_ASSERT_EQUAL_UINT(2, frames);
}

void test_incomplete_fragment() {
    Line line;
    line.idle(); line.frame(buildFrame(800, 0)); line.idle();
    for (int i = 0; i < 8; ++i) line.bit(i & 1);
    decode(line);
    TEST_ASSERT_NOT_NULL(firstOf(DshotFrame));
    const DecodeEvent *frag = firstOf(DshotFragment);
    TEST_ASSERT_NOT_NULL(frag);
    TEST_ASSERT_TRUE(frag->flags & DecodeEvent::Cut);
}

void test_bidir_command() { // Inverted line + inverted CRC: the throttle still decodes cleanly.
    Line line; line.invert = true;
    line.idle(); line.frame(buildBidiFrame(1234, 1)); line.idle();
    decode(line, /*bidi=*/true);
    const DecodeEvent *e = firstOf(DshotFrame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_UINT(1234, DshotDecoder::throttle(*e));
    TEST_ASSERT_TRUE(DshotDecoder::telemetry(*e));
    TEST_ASSERT_FALSE(e->flags & CheckFailed);
}

// The second Detail line of a command frame says "bidir" from the DShot Mode row (dshotBidirectional), not
// from the UART's own Idle level, which the Mode row does not change (GitHub #503).
void test_detail_bidir_follows_mode_row() {
    const struct { bool bidi; uint8_t dshotBidirectional, uartInverted; bool says; } cases[] = {
        {false, 0, 0, false}, {false, 0, 1, false}, {true, 1, 0, true}, {true, 1, 1, true}};
    for (const auto &c : cases) {
        Line line; line.invert = c.bidi;
        line.idle(); line.frame(c.bidi ? buildBidiFrame(1234, 1) : buildFrame(1234, 1)); line.idle();
        decode(line, c.bidi);
        const int idx = indexOf(DshotFrame);
        TEST_ASSERT_TRUE(idx >= 0);
        result.status = DecodeStatus::Done;
        result.samples = result.processed = line.points();
        Settings s;
        s.protocol = Protocol::Dshot;
        s.dshotBidirectional = c.dshotBidirectional;
        s.uart.inverted = c.uartInverted;
        TableText::Line text;
        TEST_ASSERT_TRUE(TableText::detail(result, unsigned(idx), s, 6, text));
        TEST_ASSERT_NOT_NULL_MESSAGE(std::strstr(text, "CRC ok"), text);
        TEST_ASSERT_EQUAL_MESSAGE(c.says, std::strstr(text, "bidir") != nullptr, text);
    }
}

void test_bidir_erpm_reply() {
    const unsigned v12 = (3u << 9) | 0x1C4u; // exponent 3, mantissa 0x1C4 (normalized, bit 8 set): period = 0x1C4 << 3.
    const uint32_t expectedPeriod = uint32_t(0x1C4u) << 3;
    Line line; line.invert = true; line.T = 20;
    line.idle();
    line.frame(buildBidiFrame(1500, 1)); // Command.
    line.hold(0, 10 * line.T);           // ~Line-switch gap.
    line.reply(v12, (line.T * 4) / 5);   // ESC reply at 5/4 the command bit rate.
    line.idle(8 * line.T);
    decode(line, /*bidi=*/true);
    const DecodeEvent *cmd = firstOf(DshotFrame);
    TEST_ASSERT_NOT_NULL(cmd);
    TEST_ASSERT_EQUAL_UINT(1500, DshotDecoder::throttle(*cmd));
    const DecodeEvent *tel = firstOf(DshotTelemetry);
    TEST_ASSERT_NOT_NULL(tel);
    TEST_ASSERT_FALSE(tel->flags & CheckFailed);
    TEST_ASSERT_FALSE(DshotDecoder::extended(*tel)); // A real eRPM value, not mistaken for EDT.
    TEST_ASSERT_EQUAL_UINT(v12, DshotDecoder::value12(*tel));
    TEST_ASSERT_EQUAL_UINT32(expectedPeriod, DshotDecoder::periodMicros(*tel));
}

void test_bidir_stopped() {
    Line line; line.invert = true; line.T = 24;
    line.idle();
    line.frame(buildBidiFrame(0, 0));
    line.hold(0, 10 * line.T);
    line.reply(0x0FFF, (line.T * 4) / 5); // 0x0FFF: motor stopped.
    line.idle(8 * line.T);
    decode(line, /*bidi=*/true);
    const DecodeEvent *tel = firstOf(DshotTelemetry);
    TEST_ASSERT_NOT_NULL(tel);
    TEST_ASSERT_FALSE(tel->flags & CheckFailed);
    TEST_ASSERT_TRUE(DshotDecoder::stopped(*tel));
    TEST_ASSERT_EQUAL_UINT32(0, DshotDecoder::periodMicros(*tel));
}

// A reply at a fractional sample rate (DShot600 at 8 or 10 MS/s): 14.4 reply samples a bit here. The
// period must stay fractional through sampling and edge verification, or the sample points drift out of
// their cells across the 21 cells and the clean reply is wrongly rejected.
void test_bidir_reply_fractional() {
    const unsigned v12 = (2u << 9) | 0x155u; // exponent 2, mantissa 0x155 (normalized, bit 8 set): period = 0x155 << 2.
    const uint32_t expectedPeriod = uint32_t(0x155u) << 2;
    Line line; line.invert = true; line.T = 18; // Reply bit = 18*4/5 = 14.4 samples: not a whole number.
    line.idle();
    line.frame(buildBidiFrame(1200, 0));
    line.hold(0, 10 * line.T);
    line.reply(v12, line.T * 4.0 / 5.0);
    line.idle(8 * line.T);
    decode(line, /*bidi=*/true);
    const DecodeEvent *tel = firstOf(DshotTelemetry);
    TEST_ASSERT_NOT_NULL(tel);
    TEST_ASSERT_FALSE(tel->flags & CheckFailed);
    TEST_ASSERT_EQUAL_UINT(v12, DshotDecoder::value12(*tel));
    TEST_ASSERT_EQUAL_UINT32(expectedPeriod, DshotDecoder::periodMicros(*tel));
}

// A reply where the first timing candidate to pass the CRC decodes to the wrong value (97), while another
// candidate fits the observed edges better and decodes correctly (109). The decoder must weigh all passing
// candidates by timing fit, not report the first that passes.
void test_bidir_reply_best_fit() {
    const unsigned v12 = 109; // 0x06D: exponent 0, mantissa 109 -> period 109 us.
    Line line; line.invert = true; line.T = 18; // 14.4 reply samples/bit.
    line.idle();
    line.frame(buildBidiFrame(800, 1));
    line.hold(0, 10 * line.T);
    line.reply(v12, line.T * 4.0 / 5.0);
    line.idle(8 * line.T);
    decode(line, /*bidi=*/true);
    const DecodeEvent *tel = firstOf(DshotTelemetry);
    TEST_ASSERT_NOT_NULL(tel);
    TEST_ASSERT_FALSE(tel->flags & CheckFailed);
    TEST_ASSERT_EQUAL_UINT(v12, DshotDecoder::value12(*tel));
    TEST_ASSERT_EQUAL_UINT32(109, DshotDecoder::periodMicros(*tel));
}

// Extended DShot Telemetry (EDT): the reply carries a quantity (temperature, voltage, current, ...) in
// place of an eRPM period, sharing the same GCR/CRC envelope. Built here at T=83 (DShot600 near 50 MS/s),
// so the reply cell is 66.4 samples -- fractional, as it is on real hardware. Each must decode cleanly
// (no CheckFailed), be recognized as extended, carry no eRPM period, and render its type and value.
void test_bidir_edt_temperature() {
    const DecodeEvent *tel = decodeReply(0x219u, 83); // type 0x2 temperature, value 0x19 = 25 C.
    TEST_ASSERT_NOT_NULL(tel);
    TEST_ASSERT_FALSE(tel->flags & CheckFailed);
    TEST_ASSERT_TRUE(DshotDecoder::extended(*tel));
    TEST_ASSERT_EQUAL_UINT(DshotDecoder::EdtTemperature, DshotDecoder::edtType(*tel));
    TEST_ASSERT_EQUAL_UINT(25, DshotDecoder::edtValue(*tel));
    TEST_ASSERT_EQUAL_UINT32(0, DshotDecoder::periodMicros(*tel)); // Not an eRPM period.
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(*tel));         // Not an error row.
    rowHas(DshotTelemetry, "25 C");
}

void test_bidir_edt_voltage() {
    const DecodeEvent *tel = decodeReply(0x430u, 83); // type 0x4 voltage, value 0x30 = 48 -> 12.00 V.
    TEST_ASSERT_NOT_NULL(tel);
    TEST_ASSERT_FALSE(tel->flags & CheckFailed);
    TEST_ASSERT_TRUE(DshotDecoder::extended(*tel));
    TEST_ASSERT_EQUAL_UINT(DshotDecoder::EdtVoltage, DshotDecoder::edtType(*tel));
    TEST_ASSERT_EQUAL_UINT(48, DshotDecoder::edtValue(*tel));
    rowHas(DshotTelemetry, "12.00 V"); // 48 * 0.25 V, shown without %f.
}

void test_bidir_edt_current() {
    const DecodeEvent *tel = decodeReply(0x612u, 83); // type 0x6 current, value 0x12 = 18 A.
    TEST_ASSERT_NOT_NULL(tel);
    TEST_ASSERT_FALSE(tel->flags & CheckFailed);
    TEST_ASSERT_TRUE(DshotDecoder::extended(*tel));
    TEST_ASSERT_EQUAL_UINT(DshotDecoder::EdtCurrent, DshotDecoder::edtType(*tel));
    TEST_ASSERT_EQUAL_UINT(18, DshotDecoder::edtValue(*tel));
    rowHas(DshotTelemetry, "18 A");
}

// A high-exponent eRPM value still sets bit 8 (a normalized eRPM always does unless the exponent is zero),
// so it stays an eRPM frame and is never read as EDT, whatever its large top nibble.
void test_bidir_erpm_high_exponent_not_edt() {
    const unsigned v12 = (6u << 9) | 0x1A0u; // 0xDA0: exponent 6, mantissa 0x1A0 (bit 8 set) -> eRPM.
    const DecodeEvent *tel = decodeReply(v12, 40);
    TEST_ASSERT_NOT_NULL(tel);
    TEST_ASSERT_FALSE(tel->flags & CheckFailed);
    TEST_ASSERT_FALSE(DshotDecoder::extended(*tel));
    TEST_ASSERT_EQUAL_UINT32(uint32_t(0x1A0u) << 6, DshotDecoder::periodMicros(*tel));
}

// A real ESC capture showed the reply preceded by a wide low "lead-in" (several cells) before the GCR
// data. The reply opens on the lead-in edge, the collection times out during the lead-in with one edge,
// and the GCR burst then falls through to the command parser as a fragment. The decoder must discard the
// too-short lead-in run and keep waiting within the reply window so the real reply is decoded.
void test_bidir_reply_leadin() {
    const unsigned v12 = (2u << 9) | 0x155u; // normalized eRPM: period 0x155 << 2.
    const uint32_t expectedPeriod = uint32_t(0x155u) << 2;
    Line line; line.invert = true; line.T = 40;
    line.idle();
    line.frame(buildBidiFrame(0, 1)); // Disarm + telemetry request.
    line.hold(0, 10 * line.T);        // Idle-high plateau before the reply.
    line.hold(1, 6 * line.T);         // Wide low lead-in (6 cells, > the cmdPeriod*3 reply-gap timeout).
    line.hold(0, line.T / 2);         // Brief return before the GCR burst.
    line.reply(v12, line.T * 4.0 / 5.0);
    line.idle(8 * line.T);
    decode(line, /*bidi=*/true);
    const DecodeEvent *tel = firstOf(DshotTelemetry);
    TEST_ASSERT_NOT_NULL(tel);
    TEST_ASSERT_FALSE(tel->flags & CheckFailed); // The lead-in no longer defeats the reply.
    TEST_ASSERT_EQUAL_UINT(v12, DshotDecoder::value12(*tel));
    TEST_ASSERT_EQUAL_UINT32(expectedPeriod, DshotDecoder::periodMicros(*tel));
    TEST_ASSERT_NULL(firstOf(DshotFragment)); // The GCR burst is the reply, not a command fragment.
}

// A real ZT706S capture (CAP00002) showed an ESC that replies slower than it is commanded: a DShot600
// command (bit ~1.68 us) answered by a reply whose GCR cell is ~2.57 us. Its legitimate two- and
// three-cell runs then exceed the old cmdPeriod*3 collect timeout, so the burst was truncated into a
// fragment and the valid reply read as CheckFailed. The reply cell is now bounded from its own edges.
void test_bidir_reply_slow_cell() {
    const unsigned v12 = (2u << 9) | 0x155u; // normalized eRPM: period 0x155 << 2.
    const uint32_t expectedPeriod = uint32_t(0x155u) << 2;
    Line line; line.invert = true; line.T = 40;
    line.idle();
    line.frame(buildBidiFrame(0, 1));         // Disarm + telemetry request.
    line.hold(0, 10 * line.T);                // Idle-high gap before the reply.
    line.reply(v12, line.T * 1.6);            // Reply cell 1.6x the command bit: two-cell runs exceed cmdPeriod*3.
    line.idle(8 * line.T);
    decode(line, /*bidi=*/true);
    const DecodeEvent *tel = firstOf(DshotTelemetry);
    TEST_ASSERT_NOT_NULL(tel);
    TEST_ASSERT_FALSE(tel->flags & CheckFailed); // A reply slower than the command still decodes.
    TEST_ASSERT_EQUAL_UINT(v12, DshotDecoder::value12(*tel));
    TEST_ASSERT_EQUAL_UINT32(expectedPeriod, DshotDecoder::periodMicros(*tel));
    TEST_ASSERT_NULL(firstOf(DshotFragment));
}

// Bidirectional DShot at a slow rate in a fast loop, the ESC not replying: the next command starts well
// inside the 40-bit reply window and is collected as if it were the reply. It is no reply (no GCR fits)
// and is a command's 16 evenly spaced bits, so it is decoded as the command it is: no command is lost and
// no undecodable reply is reported.
void test_bidir_next_command_in_reply_window() {
    Line line; line.invert = true; line.T = 40;
    line.idle();
    const unsigned throttles[3] = {300, 1200, 2000};
    for (unsigned throttle : throttles) {
        line.frame(buildBidiFrame(throttle, 0));
        line.hold(0, 20 * line.T); // Inside the 40-bit reply window.
    }
    line.idle(8 * line.T);
    decode(line, /*bidi=*/true);
    unsigned frames = 0;
    for (unsigned i = 0; i < result.count(); ++i) {
        const DecodeEvent &e = result.event(i);
        TEST_ASSERT_NOT_EQUAL(DshotTelemetry, e.kind);
        TEST_ASSERT_NOT_EQUAL(DshotFragment, e.kind);
        if (e.kind != DshotFrame) continue;
        TEST_ASSERT_TRUE(frames < 3);
        TEST_ASSERT_EQUAL_UINT(throttles[frames], DshotDecoder::throttle(e));
        TEST_ASSERT_FALSE(e.flags & CheckFailed);
        ++frames;
    }
    TEST_ASSERT_EQUAL_UINT(3, frames);
}

// A reply, then the next command soon after it: the reply decodes and the command after it is whole.
void test_bidir_reply_then_next_command() {
    const unsigned v12 = (2u << 9) | 0x155u;
    Line line; line.invert = true; line.T = 40;
    line.idle();
    line.frame(buildBidiFrame(1000, 1));
    line.hold(0, 10 * line.T);
    line.reply(v12, line.T * 4.0 / 5.0);
    line.hold(0, 5 * line.T);
    line.frame(buildBidiFrame(1001, 0));
    line.idle(60 * line.T);
    decode(line, /*bidi=*/true);
    unsigned frames = 0, replies = 0;
    for (unsigned i = 0; i < result.count(); ++i) {
        const DecodeEvent &e = result.event(i);
        TEST_ASSERT_NOT_EQUAL(DshotFragment, e.kind);
        if (e.kind == DshotTelemetry) {
            TEST_ASSERT_FALSE(e.flags & CheckFailed);
            TEST_ASSERT_EQUAL_UINT(v12, DshotDecoder::value12(e));
            ++replies;
        } else if (e.kind == DshotFrame) {
            TEST_ASSERT_EQUAL_UINT(1000 + frames, DshotDecoder::throttle(e));
            TEST_ASSERT_FALSE(e.flags & CheckFailed);
            ++frames;
        }
    }
    TEST_ASSERT_EQUAL_UINT(2, frames);
    TEST_ASSERT_EQUAL_UINT(1, replies);
}

// A lone glitch before an idle gap: its first "bit" (glitch to the next frame's first edge) is longer than
// any DShot bit, so it is a fragment and the frame after it decodes from its own first edge.
void test_glitch_before_idle() {
    Line line; line.T = 20;
    line.idle();
    line.hold(1, 3);
    line.idle(400); // 47.6 us at 8.4 MS/s: past MaxBitNs.
    line.frame(buildFrame(777, 0));
    line.idle();
    decode(line);
    const DecodeEvent *e = firstOf(DshotFrame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_UINT(777, DshotDecoder::throttle(*e));
    TEST_ASSERT_FALSE(e->flags & CheckFailed);
    TEST_ASSERT_EQUAL_UINT(20, DshotDecoder::period(*e));
    TEST_ASSERT_NOT_NULL(firstOf(DshotFragment));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_crc_vector);
    RUN_TEST(test_gcr_table_is_invertible);
    RUN_TEST(test_basic_throttles);
    RUN_TEST(test_auto_rate);
    RUN_TEST(test_bad_crc);
    RUN_TEST(test_two_frames);
    RUN_TEST(test_incomplete_fragment);
    RUN_TEST(test_bidir_command);
    RUN_TEST(test_detail_bidir_follows_mode_row);
    RUN_TEST(test_bidir_erpm_reply);
    RUN_TEST(test_bidir_stopped);
    RUN_TEST(test_bidir_reply_fractional);
    RUN_TEST(test_bidir_reply_best_fit);
    RUN_TEST(test_bidir_edt_temperature);
    RUN_TEST(test_bidir_edt_voltage);
    RUN_TEST(test_bidir_edt_current);
    RUN_TEST(test_bidir_erpm_high_exponent_not_edt);
    RUN_TEST(test_bidir_reply_leadin);
    RUN_TEST(test_bidir_reply_slow_cell);
    RUN_TEST(test_bidir_next_command_in_reply_window);
    RUN_TEST(test_bidir_reply_then_next_command);
    RUN_TEST(test_glitch_before_idle);
    return UNITY_END();
}
