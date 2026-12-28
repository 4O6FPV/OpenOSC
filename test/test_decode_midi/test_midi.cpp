// MIDI decoder (src/decode/protocols/midi.cpp) on a synthetic line, idle high: 1 MS/s at 31250 Bd,
// 32 points a bit, 8N1 (320 points a character).
#include "openosc/decode/protocols/midi.hpp"
#include "openosc/decode/settings.hpp"
#include "openosc/decode/table_text.hpp"
#include <unity.h>
#include <cstring>
#include <string>
#include <vector>

using namespace openosc;
using namespace openosc::decoding;
using namespace openosc::decoding::protocols;

namespace {
constexpr uint32_t Bit = 32, Char = 10 * Bit;
ResultSet result;
using Bytes = std::vector<uint8_t>;

struct Line {
    std::vector<uint8_t> levels;
    void hold(int level, uint32_t points) { levels.insert(levels.end(), points, uint8_t(level)); }
    void idle(uint32_t characters = 2) { hold(1, characters * Char); }
    void character(uint8_t value, bool badStop = false) {
        hold(0, Bit);
        for (unsigned i = 0; i < 8; ++i) hold((value >> i) & 1, Bit);
        hold(badStop ? 0 : 1, Bit);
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

void decode(const Line &line, bool inverted = false, const Rational &fs = Rational{1000000, 1}) {
    MidiDecoder decoder;
    MidiOptions o;
    o.inverted = inverted;
    TEST_ASSERT_TRUE(decoder.configure(o, fs));
    result.reset(RecordKey{}, 0, Protocol::Midi);
    result.samplesPerSecond = fs;
    decoder.start(result, line.levels.front() ^ int(inverted));
    const auto t = line.transitions(inverted);
    decoder.feed(t.data(), unsigned(t.size()), result);
    decoder.finish(line.points(), result);
    result.dropped = decoder.dropped();
}
Line stream(const Bytes &b) {
    Line line;
    line.idle();
    line.bytes(b);
    line.idle();
    return line;
}
unsigned byte(const DecodeEvent &e, unsigned i) { return result.pool(uint16_t(e.payload + i))[0]; }
std::string data(unsigned index) { // The label on the trace.
    char label[16];
    TableText::label(result, index, label, sizeof label, 12);
    return label;
}
std::string detail(unsigned index, unsigned line, const Settings &s = Settings{}) {
    TableText::Line out{};
    TableText::detail(result, index, s, line, out);
    return out;
}
} // namespace

void setUp() { result.reset(RecordKey{}, 0, Protocol::Midi); }
void tearDown() {}

void test_status_lengths() {
    TEST_ASSERT_EQUAL_INT(2, MidiDecoder::dataBytes(0x90));
    TEST_ASSERT_EQUAL_INT(1, MidiDecoder::dataBytes(0xC5));
    TEST_ASSERT_EQUAL_INT(1, MidiDecoder::dataBytes(0xD0));
    TEST_ASSERT_EQUAL_INT(2, MidiDecoder::dataBytes(0xE3));
    TEST_ASSERT_EQUAL_INT(1, MidiDecoder::dataBytes(0xF1));
    TEST_ASSERT_EQUAL_INT(2, MidiDecoder::dataBytes(0xF2));
    TEST_ASSERT_EQUAL_INT(0, MidiDecoder::dataBytes(0xF6));
    TEST_ASSERT_EQUAL_INT(0, MidiDecoder::dataBytes(0xF8));
    TEST_ASSERT_EQUAL_INT(-1, MidiDecoder::dataBytes(0x40));
    char n[8];
    MidiDecoder::noteName(60, n, sizeof n); TEST_ASSERT_EQUAL_STRING("C4", n);
    MidiDecoder::noteName(0, n, sizeof n); TEST_ASSERT_EQUAL_STRING("C-1", n);
    MidiDecoder::noteName(69, n, sizeof n); TEST_ASSERT_EQUAL_STRING("A4", n);
    MidiDecoder::noteName(127, n, sizeof n); TEST_ASSERT_EQUAL_STRING("G9", n);
}

void test_note_on_off() {
    decode(stream({0x90, 60, 100, 0x80, 60, 64}));
    TEST_ASSERT_EQUAL_UINT(2, result.count());
    const auto &on = result.event(0), &off = result.event(1);
    TEST_ASSERT_EQUAL_UINT8(MidiMessage, on.kind);
    TEST_ASSERT_EQUAL_UINT(0x90, MidiDecoder::status(on));
    TEST_ASSERT_FALSE(MidiDecoder::runningStatus(on));
    TEST_ASSERT_EQUAL_UINT(3, on.count);
    TEST_ASSERT_EQUAL_INT(60, MidiDecoder::data(result, on, 0));
    TEST_ASSERT_EQUAL_INT(100, MidiDecoder::data(result, on, 1));
    TEST_ASSERT_EQUAL_UINT(1, MidiDecoder::channel(on));
    TEST_ASSERT_EQUAL_UINT(2 * Char, on.first);
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(on));
    TEST_ASSERT_EQUAL_STRING("On C4", data(0).c_str());
    TEST_ASSERT_EQUAL_STRING("Off C4", data(1).c_str());
    TEST_ASSERT_EQUAL_UINT(0x80, MidiDecoder::status(off));
}

void test_running_status() {
    // Note On ch 3, then two more notes without the status, then a Note On with velocity 0 (a Note Off).
    decode(stream({0x92, 64, 90, 67, 80, 64, 0}));
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    const auto &second = result.event(1);
    TEST_ASSERT_TRUE(MidiDecoder::runningStatus(second));
    TEST_ASSERT_EQUAL_UINT(0x92, MidiDecoder::status(second));
    TEST_ASSERT_EQUAL_UINT(2, second.count);
    TEST_ASSERT_EQUAL_INT(67, MidiDecoder::data(result, second, 0));
    TEST_ASSERT_EQUAL_INT(80, MidiDecoder::data(result, second, 1));
    TEST_ASSERT_EQUAL_UINT(3, MidiDecoder::channel(second));
    TEST_ASSERT_EQUAL_INT(0, MidiDecoder::data(result, result.event(2), 1));
}

void test_program_change_running() {
    decode(stream({0xC1, 5, 6, 0xB0, 7, 100}));
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    TEST_ASSERT_EQUAL_UINT(2, result.event(0).count);
    TEST_ASSERT_EQUAL_UINT(1, result.event(1).count); // Running status: one data byte.
    TEST_ASSERT_TRUE(MidiDecoder::runningStatus(result.event(1)));
    TEST_ASSERT_EQUAL_STRING("PC5", data(0).c_str());
    TEST_ASSERT_EQUAL_STRING("PC6", data(1).c_str());
    TEST_ASSERT_EQUAL_STRING("CC7", data(2).c_str());
}

void test_realtime_inside_message() {
    // A Clock between the status and the data of a Note On: its own event, after the message.
    decode(stream({0x90, 0xF8, 60, 100, 0xFE}));
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    const auto &m = result.event(0), &clock = result.event(1), &sense = result.event(2);
    TEST_ASSERT_EQUAL_UINT8(MidiMessage, m.kind);
    TEST_ASSERT_EQUAL_UINT(3, m.count);
    TEST_ASSERT_EQUAL_INT(60, MidiDecoder::data(result, m, 0));
    TEST_ASSERT_EQUAL_UINT8(MidiRealtime, clock.kind);
    TEST_ASSERT_EQUAL_UINT(0xF8, MidiDecoder::status(clock));
    TEST_ASSERT_TRUE(clock.first > m.first && clock.first < m.last);
    TEST_ASSERT_EQUAL_STRING("Clock", data(1).c_str());
    TEST_ASSERT_EQUAL_UINT8(MidiRealtime, sense.kind);
    TEST_ASSERT_EQUAL_STRING("ASens", data(2).c_str());
}

void test_common_cancels_running_status() {
    decode(stream({0x90, 60, 100, 0xF3, 2, 61, 100}));
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    TEST_ASSERT_EQUAL_UINT(0xF3, MidiDecoder::status(result.event(1)));
    TEST_ASSERT_EQUAL_UINT8(MidiFragment, result.event(2).kind); // No status for these.
    TEST_ASSERT_EQUAL_STRING("CUT", TableText::code(result.event(2)));
}

void test_sysex() {
    decode(stream({0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF8, 0xF7, 0x90, 60, 1}));
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    const auto &x = result.event(0);
    TEST_ASSERT_EQUAL_UINT8(MidiSysex, x.kind);
    TEST_ASSERT_EQUAL_UINT(6, x.count); // F0 .. F7, the Clock left out.
    TEST_ASSERT_EQUAL_UINT(0xF7, byte(x, 5));
    TEST_ASSERT_TRUE(MidiDecoder::eox(x));
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(x));
    TEST_ASSERT_EQUAL_UINT8(MidiRealtime, result.event(1).kind);
    TEST_ASSERT_EQUAL_UINT8(MidiMessage, result.event(2).kind);
    TEST_ASSERT_EQUAL_STRING("SysEx universal non-real-time  6 bytes", detail(0, 5).c_str());
}

void test_sysex_ended_by_status() {
    decode(stream({0xF0, 0x41, 0x10, 0x90, 60, 100}));
    TEST_ASSERT_EQUAL_UINT(2, result.count());
    TEST_ASSERT_FALSE(MidiDecoder::eox(result.event(0)));
    TEST_ASSERT_EQUAL_STRING("EOX?", TableText::code(result.event(0)));
    TEST_ASSERT_EQUAL_UINT(0x90, MidiDecoder::status(result.event(1)));
}

void test_long_sysex_segments() {
    Bytes b = {0xF0, 0x43};
    for (unsigned i = 0; i < 300; ++i) b.push_back(uint8_t(i & 0x7F));
    b.push_back(0xF7);
    decode(stream(b));
    TEST_ASSERT_EQUAL_UINT(2, result.count());
    TEST_ASSERT_EQUAL_UINT(255, result.event(0).count);
    TEST_ASSERT_TRUE(result.event(1).flags & DecodeEvent::Continued);
    TEST_ASSERT_EQUAL_UINT(303 - 255, result.event(1).count);
    TEST_ASSERT_TRUE(MidiDecoder::eox(result.event(1)));
    TEST_ASSERT_EQUAL_STRING("SysEx ID 43  303 bytes", detail(0, 5).c_str());
}

void test_data_before_status_and_cut() {
    Line line;
    line.idle();
    line.bytes({64, 100, 0x90, 60});
    decode(line); // The record ends inside the Note On.
    TEST_ASSERT_EQUAL_UINT(2, result.count());
    TEST_ASSERT_EQUAL_UINT8(MidiFragment, result.event(0).kind);
    TEST_ASSERT_EQUAL_UINT(2, result.event(0).count);
    TEST_ASSERT_TRUE(result.event(1).flags & DecodeEvent::Cut);
    TEST_ASSERT_EQUAL_UINT(2, result.event(1).count);
}

void test_incomplete_message_cut_by_status() {
    decode(stream({0x90, 60, 0xB0, 64, 127}));
    TEST_ASSERT_EQUAL_UINT(2, result.count());
    TEST_ASSERT_TRUE(result.event(0).flags & DecodeEvent::Cut);
    TEST_ASSERT_EQUAL_UINT(0xB0, MidiDecoder::status(result.event(1)));
    TEST_ASSERT_EQUAL_STRING("ch1 CC 64 Sustain = 127", detail(1, 5).c_str());
}

void test_pitch_bend_and_detail() {
    decode(stream({0xE0, 0x00, 0x48, 0x9F, 60, 0}));
    TEST_ASSERT_EQUAL_STRING("ch1 Pitch Bend +1024", detail(0, 5).c_str());
    TEST_ASSERT_EQUAL_STRING("ch16 Note Off (On 0) C4 (60) vel 0", detail(1, 5).c_str());
    Settings s;
    s.protocol = Protocol::Midi;
    TEST_ASSERT_EQUAL_STRING("31250 bd 8N1 MIDI CH1", detail(0, 6, s).c_str());
}

void test_framing_and_undefined() {
    Line line;
    line.idle();
    line.character(0x90, true);
    line.idle();
    line.bytes({0xF9});
    line.idle();
    decode(line);
    TEST_ASSERT_TRUE(result.count() >= 2);
    TEST_ASSERT_EQUAL_STRING("FE", TableText::code(result.event(0)));
    TEST_ASSERT_EQUAL_STRING("UND", TableText::code(result.event(result.count() - 1)));
}

void test_inverted_line() {
    decode(stream({0x90, 60, 100}), true); // The line as captured idles low (transitions() inverts it).
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    TEST_ASSERT_EQUAL_UINT(0x90, MidiDecoder::status(result.event(0)));
}

void test_starts_inside_a_character() {
    // The record begins in the middle of a byte stream: nothing before the line was idle a character is
    // taken as a message.
    Line full = stream({0x90, 60, 100});
    Line line;
    line.levels.assign(full.levels.begin() + 2 * Char + 4 * Bit, full.levels.end());
    Line tail; tail.idle(); tail.bytes({0xC0, 3}); tail.idle();
    line.levels.insert(line.levels.end(), tail.levels.begin(), tail.levels.end());
    decode(line);
    const auto &last = result.event(result.count() - 1);
    TEST_ASSERT_EQUAL_UINT(0xC0, MidiDecoder::status(last));
    for (unsigned i = 0; i + 1 < result.count(); ++i) TEST_ASSERT_EQUAL_UINT8(MidiFragment, result.event(i).kind);
}

void test_zero_velocity_is_an_off_without_changing_running_status() {
    decode(stream({0x92, 60, 0, 60, 1, 60, 0}));
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    TEST_ASSERT_EQUAL_STRING("Off C4", data(0).c_str());
    TEST_ASSERT_EQUAL_STRING("On C4", data(1).c_str());
    TEST_ASSERT_EQUAL_STRING("Off C4", data(2).c_str());
    TableText::Line row{};
    TableText::row(result, 2, TableText::unit(result), false, row);
    TEST_ASSERT_NOT_NULL(std::strstr(row, "Off C4 0"));
    TEST_ASSERT_EQUAL_UINT(0x92, MidiDecoder::status(result.event(2)));
    TEST_ASSERT_TRUE(MidiDecoder::runningStatus(result.event(2)));
}

void test_cut_fields_do_not_invent_values() {
    decode(stream({0xB0, 0xC1, 0xD2, 0xF0, 0xF7, 0xF0, 0, 1, 0xF7}));
    TEST_ASSERT_EQUAL_UINT(5, result.count());
    TEST_ASSERT_EQUAL_STRING("ch1 CC", detail(0, 5).c_str());
    TEST_ASSERT_EQUAL_STRING("ch2 Program", detail(1, 5).c_str());
    TEST_ASSERT_EQUAL_STRING("ch3 Channel Pressure", detail(2, 5).c_str());
    TEST_ASSERT_NULL(std::strstr(detail(3, 5).c_str(), "ID"));
    TEST_ASSERT_NULL(std::strstr(detail(4, 5).c_str(), "ID"));
}

void test_long_sysex_with_interleaved_realtime() {
    Bytes bytes = {0xF0, 0x43};
    for (unsigned i = 0; i < 32; ++i) {
        bytes.push_back(i % 2 ? 0xFE : 0xF8);
        bytes.insert(bytes.end(), 10, 7);
    }
    bytes.push_back(0xF7);
    decode(stream(bytes));
    TEST_ASSERT_EQUAL_UINT(34, result.count());
    TEST_ASSERT_EQUAL_UINT(0, result.dropped);
    TEST_ASSERT_EQUAL_STRING("SysEx ID 43  323 bytes", detail(0, 5).c_str());
    TEST_ASSERT_EQUAL_STRING("points 640..114240 Fs 1.00MS/s", detail(0, 2).c_str());
    for (unsigned i = 0; i < 32; ++i) {
        const auto &e = result.event(i + 2);
        TEST_ASSERT_EQUAL_UINT((4 + 11 * i) * Char, e.first);
        TEST_ASSERT_EQUAL_UINT(i % 2 ? 0xFE : 0xF8, byte(e, 0));
    }
}

void test_message_and_realtime_with_short_final_stop() {
    Line line;
    line.idle();
    line.bytes({0x90, 60, 0xF8, 1});
    line.levels.resize(line.points() - Bit / 4);
    decode(line);
    TEST_ASSERT_EQUAL_UINT(2, result.count());
    TEST_ASSERT_EQUAL_UINT(line.points(), result.event(0).last);
    TEST_ASSERT_EQUAL_UINT(5 * Char, result.event(1).last);
}

void test_sysex_pool_exhaustion_cannot_claim_eox() {
    Bytes bytes(ResultSet::Pool, 0x01);
    bytes.front() = 0xF0;
    bytes.push_back(0xF7);
    decode(stream(bytes));
    const auto &last = result.event(result.count() - 1);
    TEST_ASSERT_TRUE(last.flags & Truncated);
    TEST_ASSERT_TRUE(last.flags & DecodeEvent::Cut);
    TEST_ASSERT_FALSE(MidiDecoder::eox(last));
    TEST_ASSERT_EQUAL_UINT(1, result.dropped);
    TEST_ASSERT_NOT_NULL(std::strstr(detail(0, 4).c_str(), "CUT"));
    TEST_ASSERT_NOT_NULL(std::strstr(detail(0, 5).c_str(), "cut"));
}

void test_realtime_queue_shares_the_result_limit() {
    for (unsigned extra : {0u, 4u}) {
        Bytes bytes = {0xF0};
        for (unsigned i = 0; i < ResultSet::Events - 2 + extra; ++i) bytes.push_back(i % 2 ? 0xFA : 0xF8);
        bytes.insert(bytes.end(), 255, 0x33);
        bytes.push_back(0xF7);
        decode(stream(bytes));
        TEST_ASSERT_EQUAL_UINT(ResultSet::Events, result.count());
        TEST_ASSERT_EQUAL_UINT(extra, result.dropped + result.lost());
        TEST_ASSERT_EQUAL(extra != 0, bool(result.lastEvent()->flags & Truncated));
        TEST_ASSERT_TRUE(MidiDecoder::eox(result.event(1)));
        for (unsigned i = 2; i < result.count(); ++i) {
            TEST_ASSERT_EQUAL_UINT((i + 1) * Char, result.event(i).first);
            TEST_ASSERT_EQUAL_UINT(i % 2 ? 0xFA : 0xF8, byte(result.event(i), 0));
        }
    }
}

void test_bad_stop_loses_sync_until_idle() {
    Line line;
    line.idle();
    line.hold(0, Bit); line.hold(1, 2 * Bit); // Noise offsets the first START by three bits.
    line.bytes({0x90, 60, 100, 64, 100});
    line.idle();
    line.bytes({7, 1, 0xC1, 7});
    line.idle();
    decode(line);
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    TEST_ASSERT_EQUAL_UINT8(MidiFragment, result.event(0).kind);
    TEST_ASSERT_EQUAL_STRING("FE", TableText::code(result.event(0)));
    TEST_ASSERT_TRUE(result.event(0).flags & Ambiguous);
    TEST_ASSERT_EQUAL_UINT8(MidiFragment, result.event(1).kind);
    TEST_ASSERT_FALSE(result.event(1).flags & Ambiguous);
    TEST_ASSERT_EQUAL_UINT(0xC1, MidiDecoder::status(result.event(2)));
}

void test_break_cuts_open_message_and_sysex() {
    for (const auto status : {0x90, 0xF0}) {
        Line line;
        line.idle();
        line.bytes({uint8_t(status), 60});
        line.hold(0, 2 * Char);
        line.idle();
        line.bytes({61, 1});
        line.idle();
        decode(line);
        TEST_ASSERT_EQUAL_UINT(3, result.count());
        TEST_ASSERT_EQUAL_UINT(2, result.event(0).count);
        TEST_ASSERT_TRUE(result.event(0).flags & DecodeEvent::Cut);
        TEST_ASSERT_TRUE(result.event(0).flags & Framing);
        TEST_ASSERT_EQUAL_UINT8(MidiFragment, result.event(1).kind);
        TEST_ASSERT_EQUAL_UINT8(MidiFragment, result.event(2).kind);
    }
}

void test_long_fragment_never_reports_ok() {
    Line line;
    line.hold(1, Bit);
    line.bytes(Bytes(600, 7));
    line.idle();
    decode(line);
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    for (unsigned i = 0; i < result.count(); ++i) {
        const auto &e = result.event(i);
        TEST_ASSERT_EQUAL_UINT8(MidiFragment, e.kind);
        TEST_ASSERT_TRUE(e.flags & Ambiguous);
        TEST_ASSERT_TRUE(e.flags & DecodeEvent::Cut);
        TEST_ASSERT_EQUAL_STRING("CUT", TableText::code(e));
    }
}

void test_reset_clears_running_status() {
    decode(stream({0xB0, 7, 100, 0xFF, 7, 1}));
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    TEST_ASSERT_EQUAL_STRING("Reset", data(1).c_str());
    TEST_ASSERT_EQUAL_UINT8(MidiFragment, result.event(2).kind);
}

void test_protocol_registration() {
    TEST_ASSERT_EQUAL_STRING("MIDI", Protocols::name(Protocol::Midi));
    TEST_ASSERT_EQUAL_STRING("midi", Protocols::key(Protocol::Midi));
    TEST_ASSERT_EQUAL_UINT(Protocols::family(Protocol::Midi), protocolOf(MidiMessage));
    TEST_ASSERT_EQUAL_UINT(Protocols::family(Protocol::Midi), protocolOf(MidiFragment));
    Settings s;
    s.protocol = Protocol::Midi; s.enabled = 1;
    TEST_ASSERT_TRUE(s.valid());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_status_lengths);
    RUN_TEST(test_note_on_off);
    RUN_TEST(test_running_status);
    RUN_TEST(test_program_change_running);
    RUN_TEST(test_realtime_inside_message);
    RUN_TEST(test_common_cancels_running_status);
    RUN_TEST(test_sysex);
    RUN_TEST(test_sysex_ended_by_status);
    RUN_TEST(test_long_sysex_segments);
    RUN_TEST(test_data_before_status_and_cut);
    RUN_TEST(test_incomplete_message_cut_by_status);
    RUN_TEST(test_pitch_bend_and_detail);
    RUN_TEST(test_framing_and_undefined);
    RUN_TEST(test_inverted_line);
    RUN_TEST(test_starts_inside_a_character);
    RUN_TEST(test_zero_velocity_is_an_off_without_changing_running_status);
    RUN_TEST(test_cut_fields_do_not_invent_values);
    RUN_TEST(test_long_sysex_with_interleaved_realtime);
    RUN_TEST(test_message_and_realtime_with_short_final_stop);
    RUN_TEST(test_sysex_pool_exhaustion_cannot_claim_eox);
    RUN_TEST(test_realtime_queue_shares_the_result_limit);
    RUN_TEST(test_bad_stop_loses_sync_until_idle);
    RUN_TEST(test_break_cuts_open_message_and_sysex);
    RUN_TEST(test_long_fragment_never_reports_ok);
    RUN_TEST(test_reset_clears_running_status);
    RUN_TEST(test_protocol_registration);
    return UNITY_END();
}
