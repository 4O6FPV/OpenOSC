// SBUS decoder (src/decode/protocols/sbus.cpp) on a synthetic inverted UART line: 2 MS/s at 100 kBd,
// 20 points a bit, 8E2 (240 points a character). SBUS idles low, so the line is built inverted and the
// decoder is told so. Frames are 25 bytes: 0x0F, 22 channel bytes, flags, end byte.
#include "openosc/decode/protocols/sbus.hpp"
#include "openosc/decode/table_text.hpp"
#include <unity.h>
#include <cstring>
#include <vector>

using namespace openosc;
using namespace openosc::decoding;
using namespace openosc::decoding::protocols;

namespace {
constexpr uint32_t Bit = 20, Char = 12 * Bit; // 8E2: start + 8 data + parity + 2 stop.
ResultSet result;
using Bytes = std::vector<uint8_t>;

// The 16 reference channels: values chosen to span bit boundaries of the 11-bit packing.
const uint16_t Ref[16] = {1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2047, 0, 1365, 682, 1023};

void pack(const uint16_t *ch, uint8_t *d) { // Inverse of SbusDecoder::unpack.
    std::memset(d, 0, 22);
    unsigned bit = 0;
    for (unsigned c = 0; c < 16; ++c)
        for (unsigned k = 0; k < 11; ++k, ++bit)
            if ((ch[c] >> k) & 1u) d[bit / 8] = uint8_t(d[bit / 8] | (1u << (bit % 8)));
}
Bytes frame(const uint16_t *ch, uint8_t flags, uint8_t end = 0x00) {
    uint8_t d[22];
    pack(ch, d);
    Bytes f = {SbusDecoder::Header};
    f.insert(f.end(), d, d + 22);
    f.push_back(flags);
    f.push_back(end);
    return f; // 25 bytes.
}
Bytes partialFrame(const uint16_t *ch, unsigned channelBytes) { // Header + the first channelBytes channel bytes.
    uint8_t d[22];
    pack(ch, d);
    Bytes f = {SbusDecoder::Header};
    f.insert(f.end(), d, d + channelBytes);
    return f;
}

struct Line {
    std::vector<uint8_t> levels;
    void hold(int level, uint32_t points) { levels.insert(levels.end(), points, uint8_t(level)); }
    void idle(uint32_t characters = 2) { hold(1, characters * Char); }
    void character(uint8_t value) { // 8E2, LSB first, logical (mark = 1); inversion is applied later.
        hold(0, Bit);
        unsigned ones = 0;
        for (unsigned i = 0; i < 8; ++i) { hold((value >> i) & 1, Bit); ones += (value >> i) & 1; }
        hold(ones & 1, Bit); // Even parity.
        hold(1, Bit); hold(1, Bit); // Two stop bits.
    }
    void bytes(const Bytes &b) { for (uint8_t v : b) character(v); }
    uint32_t points() const { return uint32_t(levels.size()); }
    std::vector<Transition> transitions(bool inverted) const {
        std::vector<Transition> out;
        for (uint32_t i = 1; i < levels.size(); ++i)
            if (levels[i] != levels[i - 1]) out.push_back({i, uint8_t(levels[i] ^ uint8_t(inverted)), 0});
        return out;
    }
};

void decode(const Line &line, const SbusOptions &o = SbusOptions{}, const Rational &fs = Rational{2000000, 1}) {
    SbusDecoder decoder;
    TEST_ASSERT_TRUE(decoder.configure(o, fs));
    result.reset(RecordKey{}, 0, Protocol::Sbus);
    result.samplesPerSecond = fs;
    decoder.start(result, line.levels.front() ^ int(o.inverted));
    const auto t = line.transitions(o.inverted);
    decoder.feed(t.data(), unsigned(t.size()), result);
    decoder.finish(line.points(), result);
}
const DecodeEvent *firstOf(uint8_t kind) {
    for (unsigned i = 0; i < result.count(); ++i)
        if (result.event(i).kind == kind) return &result.event(i);
    return nullptr;
}
unsigned channel(const DecodeEvent &e, unsigned c) { // Words16 little-endian element c.
    const uint8_t *p = result.pool(uint16_t(e.payload + c * 2));
    return unsigned(p[0] | p[1] << 8);
}
} // namespace

void setUp() { result.reset(RecordKey{}, 0, Protocol::Sbus); }
void tearDown() {}

// The bit unpacking in isolation.
void test_unpack() {
    uint8_t d[22];
    pack(Ref, d);
    uint16_t out[16];
    SbusDecoder::unpack(d, out);
    for (unsigned c = 0; c < 16; ++c) TEST_ASSERT_EQUAL_UINT16(Ref[c], out[c]);
}

void test_basic_frame() {
    Line line;
    line.idle();
    line.bytes(frame(Ref, 0));
    line.idle();
    decode(line);
    const DecodeEvent *e = firstOf(SbusFrame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_UINT(16, e->count);
    for (unsigned c = 0; c < 16; ++c) TEST_ASSERT_EQUAL_UINT16(Ref[c], channel(*e, c));
    TEST_ASSERT_FALSE(SbusDecoder::failsafe(*e));
    TEST_ASSERT_FALSE(SbusDecoder::frameLost(*e));
    TEST_ASSERT_FALSE(e->flags & (Framing | ParityError));
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(*e));
}

void test_failsafe() {
    Line line;
    line.idle();
    line.bytes(frame(Ref, SbusDecoder::Failsafe));
    line.idle();
    decode(line);
    const DecodeEvent *e = firstOf(SbusFrame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_TRUE(SbusDecoder::failsafe(*e));
    TEST_ASSERT_TRUE(e->flags & Note);
    TEST_ASSERT_EQUAL_STRING("FS", TableText::code(*e));
}

void test_frame_lost_and_digital() {
    Line line;
    line.idle();
    line.bytes(frame(Ref, uint8_t(SbusDecoder::FrameLost | SbusDecoder::Ch17 | SbusDecoder::Ch18)));
    line.idle();
    decode(line);
    const DecodeEvent *e = firstOf(SbusFrame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_TRUE(SbusDecoder::frameLost(*e));
    TEST_ASSERT_TRUE(SbusDecoder::ch17(*e));
    TEST_ASSERT_TRUE(SbusDecoder::ch18(*e));
    TEST_ASSERT_FALSE(e->flags & Note); // Frame lost is not failsafe.
}

void test_bad_end_byte() {
    Line line;
    line.idle();
    line.bytes(frame(Ref, 0, 0x01)); // Low nibble 1: not a valid end byte.
    line.idle();
    decode(line);
    const DecodeEvent *e = firstOf(SbusFrame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_TRUE(e->flags & Framing);
    TEST_ASSERT_EQUAL_STRING("FE", TableText::code(*e));
}

void test_sbus2_end_byte() {
    Line line;
    line.idle();
    line.bytes(frame(Ref, 0, 0x14)); // S.BUS2 telemetry slot marker: low nibble 4, accepted.
    line.idle();
    decode(line);
    const DecodeEvent *e = firstOf(SbusFrame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_FALSE(e->flags & Framing);
}

void test_leading_fragment() {
    Line line;
    line.idle();
    line.character(0x55); // Not a start byte.
    line.character(0xAA);
    line.bytes(frame(Ref, 0));
    line.idle();
    decode(line);
    const DecodeEvent *frag = firstOf(SbusFragment);
    TEST_ASSERT_NOT_NULL(frag);
    TEST_ASSERT_TRUE(frag->flags & DecodeEvent::Cut);
    const DecodeEvent *e = firstOf(SbusFrame);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_UINT16(Ref[0], channel(*e, 0));
}

// A non-inverted tap (some flight controllers expose one): the line idles high, decoder not inverted.
void test_non_inverted() {
    Line line;
    line.idle();
    line.bytes(frame(Ref, 0));
    line.idle();
    SbusOptions o;
    o.inverted = false;
    decode(line, o);
    const DecodeEvent *e = firstOf(SbusFrame);
    TEST_ASSERT_NOT_NULL(e);
    for (unsigned c = 0; c < 16; ++c) TEST_ASSERT_EQUAL_UINT16(Ref[c], channel(*e, c));
    TEST_ASSERT_FALSE(e->flags & (Framing | ParityError));
}

// The second Detail line names the polarity from the SBUS Idle level row (sbusNormal), not from the
// UART's own Idle level, which the SBUS row does not change (GitHub #503).
void test_detail_polarity_follows_sbus_row() {
    Line line;
    line.idle();
    line.bytes(frame(Ref, 0));
    line.idle();
    decode(line);
    const int idx = [] { for (unsigned i = 0; i < result.count(); ++i) if (result.event(i).kind == SbusFrame) return int(i); return -1; }();
    TEST_ASSERT_TRUE(idx >= 0);
    result.status = DecodeStatus::Done;
    result.samples = result.processed = line.points();
    const struct { uint8_t sbusNormal, uartInverted; const char *word; } cases[] = {
        {0, 0, "8E2 inv RX"}, {0, 1, "8E2 inv RX"}, {1, 0, "8E2 norm RX"}, {1, 1, "8E2 norm RX"}};
    for (const auto &c : cases) {
        Settings s;
        s.protocol = Protocol::Sbus;
        s.sbusNormal = c.sbusNormal;
        s.uart.inverted = c.uartInverted;
        TableText::Line text;
        TEST_ASSERT_TRUE(TableText::detail(result, unsigned(idx), s, 6, text));
        TEST_ASSERT_NOT_NULL_MESSAGE(std::strstr(text, c.word), text);
    }
}

void test_two_frames() {
    Line line;
    line.idle();
    line.bytes(frame(Ref, 0));
    line.bytes(frame(Ref, SbusDecoder::Failsafe));
    line.idle();
    decode(line);
    unsigned frames = 0;
    for (unsigned i = 0; i < result.count(); ++i) frames += result.event(i).kind == SbusFrame;
    TEST_ASSERT_EQUAL_UINT(2, frames);
}

// A frame cut by the record's end publishes only the channels whose 11 bits were all received, taking
// those from its own bytes and never from the previous frame left in the raw buffer.
void test_cut_frame_partial_channels() {
    const uint16_t other[16] = {2000, 1999, 1998, 1997, 1996, 1995, 1994, 1993, 1992, 1991, 1990, 1989, 1988, 1987, 1986, 1985};
    Line line;
    line.idle();
    line.bytes(frame(other, 0));          // A full frame, so the raw buffer holds stale channel data.
    line.bytes(partialFrame(Ref, 11));    // Header + 11 channel bytes = 88 bits = 8 whole channels, then the record ends.
    decode(line);
    const DecodeEvent *cut = nullptr;
    for (unsigned i = 0; i < result.count(); ++i) {
        const auto &e = result.event(i);
        if (e.kind == SbusFrame && (e.flags & DecodeEvent::Cut)) cut = &e;
    }
    TEST_ASSERT_NOT_NULL(cut);
    TEST_ASSERT_EQUAL_UINT(8, cut->count); // Only the fully captured channels, not all 16.
    for (unsigned c = 0; c < 8; ++c) TEST_ASSERT_EQUAL_UINT16(Ref[c], channel(*cut, c)); // Its own data, not 'other'.
    TEST_ASSERT_EQUAL_STRING("CUT", TableText::code(*cut));
}

// An idle gap abandons a partial candidate, so the frame after the gap is decoded on its own rather than
// being appended to the stale partial (a 0x0F after the gap starts a new frame).
void test_idle_gap_resync() {
    Line line;
    line.idle();
    line.bytes(partialFrame(Ref, 5)); // An incomplete frame: header + 5 channel bytes.
    line.idle(4);                     // A gap of several character times (well over IdleGapBits).
    line.bytes(frame(Ref, 0));        // A full, valid frame.
    line.idle();
    decode(line);
    const DecodeEvent *full = nullptr;
    for (unsigned i = 0; i < result.count(); ++i) {
        const auto &e = result.event(i);
        if (e.kind == SbusFrame && e.count == 16) full = &e;
    }
    TEST_ASSERT_NOT_NULL(full);
    for (unsigned c = 0; c < 16; ++c) TEST_ASSERT_EQUAL_UINT16(Ref[c], channel(*full, c));
    TEST_ASSERT_FALSE(full->flags & (Framing | ParityError | DecodeEvent::Cut));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_unpack);
    RUN_TEST(test_basic_frame);
    RUN_TEST(test_failsafe);
    RUN_TEST(test_frame_lost_and_digital);
    RUN_TEST(test_bad_end_byte);
    RUN_TEST(test_sbus2_end_byte);
    RUN_TEST(test_leading_fragment);
    RUN_TEST(test_non_inverted);
    RUN_TEST(test_detail_polarity_follows_sbus_row);
    RUN_TEST(test_two_frames);
    RUN_TEST(test_cut_frame_partial_channels);
    RUN_TEST(test_idle_gap_resync);
    return UNITY_END();
}
