// SBUS decoder (src/decode/protocols/sbus.cpp) on a synthetic inverted UART line: 2 MS/s at 100 kBd,
// 20 points a bit, 8E2 (240 points a character). SBUS idles low, so the line is built inverted and the
// decoder is told so. Frames are 25 bytes: 0x0F, 22 channel bytes, flags, end byte; 36 bytes with 24
// channels (33 channel bytes, GitHub #800).
#include "openosc/decode/export/csv_stream.hpp"
#include "openosc/decode/protocols/sbus.hpp"
#include "openosc/decode/table_text.hpp"
#include <unity.h>
#include <cstring>
#include <string>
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
// 24 channels. The low byte of channel 17 has the bits of frame lost and failsafe set where a 16-channel
// frame has its flags.
const uint16_t Ref24[24] = {172, 992, 1811, 300, 401, 502, 603, 704, 805, 906, 1007, 1108,
                            1209, 1310, 1411, 1512, 0x3EC, 173, 1810, 991, 993, 1500, 500, 1024};
// Channels 17 to 19 put 0x00, 0x04, 0x0F where a 16-channel frame has its flags and end and the next one starts.
const uint16_t Lookalike[24] = {172, 992, 1811, 300, 401, 502, 603, 704, 805, 906, 1007, 1108,
                                1209, 1310, 1411, 1512, 1024, 480, 1000, 991, 993, 1500, 500, 1024};

void pack(const uint16_t *ch, uint8_t *d, unsigned count = 16) { // Inverse of SbusDecoder::unpack.
    std::memset(d, 0, count * 11 / 8);
    unsigned bit = 0;
    for (unsigned c = 0; c < count; ++c)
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
Bytes frame24(const uint16_t *ch, uint8_t flags, uint8_t end = 0x00) {
    uint8_t d[33];
    pack(ch, d, 24);
    Bytes f = {SbusDecoder::Header};
    f.insert(f.end(), d, d + 33);
    f.push_back(flags);
    f.push_back(end);
    return f; // 36 bytes.
}
Bytes firstBytes(const Bytes &f, unsigned count) { return Bytes(f.begin(), f.begin() + count); }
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
// Event `index` is a frame of these channels: whole with `size` of them, or the first ones of a cut one.
void expectFrame(unsigned index, const uint16_t *ch, unsigned size, const char *code) {
    TEST_ASSERT_LESS_THAN_UINT(result.count(), index);
    const auto &e = result.event(index);
    TEST_ASSERT_EQUAL_UINT8(SbusFrame, e.kind);
    TEST_ASSERT_EQUAL_UINT(size, e.count);
    for (unsigned c = 0; c < size; ++c) TEST_ASSERT_EQUAL_UINT16(ch[c], channel(e, c));
    TEST_ASSERT_EQUAL_STRING(code, TableText::code(e));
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

// A 24-channel frame is one event, whatever its channel data looks like at the 25th byte.
void test_24_channels() {
    const uint16_t *const cases[] = {Ref24, Lookalike};
    for (const uint16_t *ch : cases) {
        Line line;
        line.idle();
        for (unsigned i = 0; i < 3; ++i) { line.bytes(frame24(ch, 0)); line.idle(20); }
        decode(line);
        TEST_ASSERT_EQUAL_UINT(3, result.count());
        for (unsigned i = 0; i < 3; ++i) {
            expectFrame(i, ch, 24, "ok");
            const auto &e = result.event(i);
            TEST_ASSERT_EQUAL_UINT(0, SbusDecoder::flags(e));
            TEST_ASSERT_UINT32_WITHIN(1, 2 * Char + i * 56 * Char, e.first);
            TEST_ASSERT_UINT32_WITHIN(1, 2 * Char + i * 56 * Char + 36 * Char, e.last);
        }
    }
}

// Its flags and end byte are the 35th and the 36th.
void test_24_channel_flags() {
    Line line;
    line.idle();
    line.bytes(frame24(Ref24, SbusDecoder::Failsafe | SbusDecoder::Ch18));
    line.idle(20);
    line.bytes(frame24(Ref24, SbusDecoder::FrameLost, 0x04));
    line.idle(20);
    line.bytes(frame24(Ref24, 0, 0x01)); // Not an end byte.
    line.idle(20);
    decode(line);
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    expectFrame(0, Ref24, 24, "FS");
    TEST_ASSERT_EQUAL_UINT(SbusDecoder::Failsafe | SbusDecoder::Ch18, SbusDecoder::flags(result.event(0)));
    expectFrame(1, Ref24, 24, "ok");
    TEST_ASSERT_TRUE(SbusDecoder::frameLost(result.event(1)));
    expectFrame(2, Ref24, 24, "FE");
}

// The gap after each frame tells its length: a receiver may be switched over while it is recorded.
void test_both_lengths_in_a_record() {
    Line line;
    line.idle();
    for (unsigned i = 0; i < 2; ++i) {
        line.bytes(frame(Ref, 0)); line.idle(20);
        line.bytes(frame24(Ref24, 0)); line.idle(20);
    }
    decode(line);
    TEST_ASSERT_EQUAL_UINT(4, result.count());
    for (unsigned i = 0; i < 4; ++i) expectFrame(i, i & 1 ? Ref24 : Ref, i & 1 ? 24 : 16, "ok");
}

// The record ends after each byte of its last frame: cut, with the channels received whole and no flags,
// until the frame's last byte. The 25th byte of a 24-channel frame ends nothing.
void test_24_channel_frame_cut_by_record_end() {
    for (const bool first : {true, false})
        for (unsigned bytes = 1; bytes <= 36; ++bytes) {
            Line line;
            line.idle();
            if (!first) { line.bytes(frame24(Ref24, 0)); line.idle(20); }
            line.bytes(firstBytes(frame24(Ref24, 0), bytes));
            decode(line);
            TEST_ASSERT_EQUAL_UINT(first ? 1 : 2, result.count());
            const unsigned index = result.count() - 1;
            if (bytes == 36) expectFrame(index, Ref24, 24, "ok");
            else if (first && bytes == 25) expectFrame(index, Ref24, 16, "FE"); // 0x43 there is no end byte.
            else expectFrame(index, Ref24, (bytes - 1) * 8 / 11, "CUT");
            TEST_ASSERT_EQUAL_UINT(0, SbusDecoder::flags(result.event(index)));
            TEST_ASSERT_FALSE(result.event(index).flags & Note);
            TEST_ASSERT_LESS_OR_EQUAL_UINT32(line.points(), result.event(index).last);
        }
}

// The record ends right after 25 bytes. A whole frame before it tells the length. Without one the 16
// channels are right either way and the flags are not known; a 26th byte that has begun tells it too.
void test_length_at_record_end() {
    const auto end = [](bool before, uint32_t idleBits, bool started) {
        Line line;
        line.idle();
        if (before) { line.bytes(frame(Ref, 0)); line.idle(20); }
        line.bytes(frame(Ref, SbusDecoder::Failsafe));
        line.hold(1, idleBits * Bit);
        if (started) line.hold(0, 3 * Bit);
        decode(line);
        TEST_ASSERT_EQUAL_UINT(before ? 2 : 1, result.count());
    };
    end(true, 0, false);
    expectFrame(1, Ref, 16, "FS");
    end(false, 0, false);
    expectFrame(0, Ref, 16, "LEN?");
    TEST_ASSERT_EQUAL_UINT(0, SbusDecoder::flags(result.event(0)));
    end(false, 23, false);
    expectFrame(0, Ref, 16, "LEN?");
    end(false, 24, false);
    expectFrame(0, Ref, 16, "FS");
    end(false, 24, true);
    expectFrame(0, Ref, 16, "FS");
    end(false, 0, true); // Bytes 24 and 25 are data here: channel 17 is whole.
    TEST_ASSERT_EQUAL_UINT(17, result.event(0).count);
    TEST_ASSERT_EQUAL_STRING("CUT", TableText::code(result.event(0)));
}

// Bytes up to 23 bit times apart are one frame; 24 end it.
void test_gap_inside_24_channel_frame() {
    const Bytes f = frame24(Ref24, 0);
    for (const uint32_t bits : {23u, 24u})
        for (const unsigned at : {10u, 24u, 25u, 26u, 35u}) {
            Line line;
            line.idle();
            line.bytes(firstBytes(f, at));
            line.hold(1, bits * Bit);
            line.bytes(Bytes(f.begin() + at, f.end()));
            line.idle(20);
            decode(line);
            if (bits == 23) {
                TEST_ASSERT_EQUAL_UINT(1, result.count());
                expectFrame(0, Ref24, 24, "ok");
            } else {
                TEST_ASSERT_EQUAL_UINT(2, result.count()); // The rest is no frame.
                TEST_ASSERT_EQUAL_UINT(at == 25 ? 16 : (at - 1) * 8 / 11, result.event(0).count);
                TEST_ASSERT_EQUAL_STRING(at == 25 ? "FE" : "CUT", TableText::code(result.event(0)));
                TEST_ASSERT_EQUAL_UINT8(SbusFragment, result.event(1).kind);
            }
        }
}

// Frames without a gap between them, as no transmitter sends them, still come apart.
void test_24_channel_frames_back_to_back() {
    Line line;
    line.idle();
    for (unsigned i = 0; i < 3; ++i) line.bytes(frame24(Ref24, 0));
    line.idle();
    decode(line);
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    for (unsigned i = 0; i < 3; ++i) expectFrame(i, Ref24, 24, "ok");
}

// The record begins inside a frame whose data has a 0x0F: a fragment up to the gap, no cut frame.
void test_record_starts_inside_frame() {
    for (const bool wide : {false, true}) {
        Bytes f = wide ? frame24(Ref24, 0) : frame(Ref, 0);
        f[15] = SbusDecoder::Header;
        for (unsigned from = 1; from < 15; ++from) {
            Line line;
            line.bytes(Bytes(f.begin() + from, f.end()));
            line.idle(20);
            line.bytes(wide ? frame24(Ref24, 0) : frame(Ref, 0));
            line.idle(20);
            decode(line);
            TEST_ASSERT_EQUAL_UINT(2, result.count());
            TEST_ASSERT_EQUAL_UINT8(SbusFragment, result.event(0).kind);
            expectFrame(1, wide ? Ref24 : Ref, wide ? 24 : 16, "ok");
        }
    }
}

// Noise right after a 16-channel frame does not turn it into a cut 24-channel one.
void test_noise_after_16_channel_frame() {
    Line line;
    line.idle();
    line.bytes(frame(Ref, 0));
    line.idle(20);
    line.bytes(frame(Ref, SbusDecoder::FrameLost));
    line.hold(1, 5 * Bit);
    line.character(0xFF);
    line.idle(20);
    line.bytes(frame(Ref, 0));
    line.idle(20);
    decode(line);
    TEST_ASSERT_EQUAL_UINT(4, result.count());
    expectFrame(0, Ref, 16, "ok");
    expectFrame(1, Ref, 16, "ok");
    TEST_ASSERT_TRUE(SbusDecoder::frameLost(result.event(1)));
    TEST_ASSERT_EQUAL_UINT8(SbusFragment, result.event(2).kind);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(result.event(1).last, result.event(2).first);
    expectFrame(3, Ref, 16, "ok");
}

// An error in the bytes past the 25th belongs to the 24-channel frame.
void test_24_channel_parity_error() {
    const Bytes f = frame24(Ref24, 0);
    Line line;
    line.idle();
    line.bytes(firstBytes(f, 30));
    line.character(f[30]);
    for (uint32_t i = 0; i < Bit; ++i) line.levels[line.points() - 3 * Bit + i] ^= 1; // Its parity bit.
    line.bytes(Bytes(f.begin() + 31, f.end()));
    line.idle();
    decode(line);
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    expectFrame(0, Ref24, 24, "PE");
}

// Detail: all 24 channels in its data lines, the digital channels apart from the proportional 17 and 18.
void test_24_channel_detail() {
    Line line;
    line.idle();
    line.bytes(frame24(Ref24, SbusDecoder::Ch17));
    line.idle(20);
    line.bytes(firstBytes(frame24(Ref24, 0), 30));
    decode(line);
    result.status = DecodeStatus::Done;
    result.samples = result.processed = line.points();
    Settings s;
    s.protocol = Protocol::Sbus;
    TableText::Line text;
    TEST_ASSERT_TRUE(TableText::detail(result, 0, s, 6, text));
    TEST_ASSERT_EQUAL_STRING("24 ch dig 1 0  100000 8E2 inv RX CH1", text);
    TEST_ASSERT_TRUE(TableText::detail(result, 1, s, 6, text));
    TEST_ASSERT_EQUAL_STRING("flags unknown  100000 8E2 inv RX CH1", text);
    unsigned lines = 0, first = 0;
    while (TableText::detail(result, 0, s, lines, text)) {
        if (std::strstr(text, "000 00AC 03E0")) first = lines;
        ++lines;
    }
    TEST_ASSERT_EQUAL_UINT(first + 4, lines); // Six channels a line.
    TEST_ASSERT_TRUE(TableText::detail(result, 0, s, first + 3, text));
    TEST_ASSERT_EQUAL_STRING("018 0712 03DF 03E1 05DC 01F4 0400", text);
}

// CSV: one row a frame, all of its channels in data_hex.
void test_24_channel_csv() {
    RecordKey key;
    key.valid = true;
    Line line;
    line.idle();
    line.bytes(frame24(Ref24, 0));
    line.idle(20);
    decode(line);
    ResultSet set = result;
    set.reset(key, 0, Protocol::Sbus);
    set.samplesPerSecond = Rational{2000000, 1};
    DecodeEvent e = result.event(0);
    e.payload = set.reserve(e.count * 2u);
    std::memcpy(set.pool(e.payload), result.pool(result.event(0).payload), e.count * 2u);
    set.append(e);
    set.status = DecodeStatus::Done;
    set.samples = set.processed = line.points();
    exporting::DecodeCsvStream stream;
    TEST_ASSERT_TRUE(stream.begin(set, exporting::CsvContext{}));
    std::string text;
    uint8_t buffer[64];
    while (const size_t n = stream.read(buffer, sizeof buffer)) text.append(reinterpret_cast<const char *>(buffer), n);
    TEST_ASSERT_TRUE(stream.done());
    TEST_ASSERT_TRUE(text.find(",sbus_frame,ok,") != std::string::npos);
    TEST_ASSERT_TRUE(text.find(",16,24,00AC 03E0 0713 012C 0191 01F6 025B 02C0 0325 038A 03EF 0454 04B9 051E 0583 05E8 "
                               "03EC 00AD 0712 03DF 03E1 05DC 01F4 0400,") != std::string::npos);
}

// The pool holds 85 frames of 24 channels; the storage's end is marked and nothing is written past it.
void test_24_channel_storage() {
    Line line;
    line.idle();
    for (unsigned i = 0; i < 90; ++i) { line.bytes(frame24(Ref24, 0)); line.idle(); }
    decode(line);
    TEST_ASSERT_EQUAL_UINT(ResultSet::Pool / 48 + 1, result.count());
    for (unsigned i = 0; i + 1 < result.count(); ++i) expectFrame(i, Ref24, 24, "ok");
    TEST_ASSERT_EQUAL_UINT(ResultSet::Pool % 48 / 2, result.lastEvent()->count);
    TEST_ASSERT_EQUAL_STRING("EVT>", TableText::code(*result.lastEvent()));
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
    RUN_TEST(test_24_channels);
    RUN_TEST(test_24_channel_flags);
    RUN_TEST(test_both_lengths_in_a_record);
    RUN_TEST(test_24_channel_frame_cut_by_record_end);
    RUN_TEST(test_length_at_record_end);
    RUN_TEST(test_gap_inside_24_channel_frame);
    RUN_TEST(test_24_channel_frames_back_to_back);
    RUN_TEST(test_record_starts_inside_frame);
    RUN_TEST(test_noise_after_16_channel_frame);
    RUN_TEST(test_24_channel_parity_error);
    RUN_TEST(test_24_channel_detail);
    RUN_TEST(test_24_channel_csv);
    RUN_TEST(test_24_channel_storage);
    return UNITY_END();
}
