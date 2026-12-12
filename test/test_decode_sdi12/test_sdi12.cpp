// SDI-12 decoder (src/decode/protocols/sdi12.cpp) on a synthetic line: 120 kS/s at 1200 Bd, 100 points a
// bit, 7E1 (1000 points a character, 8.33 ms). SDI-12 idles low, so the line is built in logical levels
// (mark = 1) and inverted on output, as the decoder is told by default.
#include "openosc/decode/protocols/sdi12.hpp"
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
constexpr uint32_t Bit = 100, Ms = 120; // 120 points a millisecond.
ResultSet result;

struct Line {
    std::vector<uint8_t> levels;
    void hold(int level, uint32_t points) { levels.insert(levels.end(), points, uint8_t(level)); }
    void idle(uint32_t ms) { hold(1, ms * Ms); }
    void brk(uint32_t ms) { hold(0, ms * Ms); }
    void character(uint8_t value, bool badParity = false) { // 7E1, LSB first, logical.
        hold(0, Bit);
        unsigned ones = 0;
        for (unsigned i = 0; i < 7; ++i) { hold((value >> i) & 1, Bit); ones += (value >> i) & 1; }
        hold(int((ones & 1) ^ unsigned(badParity)), Bit); // Even parity.
        hold(1, Bit);
    }
    void text(const char *s) { for (; *s; ++s) character(uint8_t(*s)); }
    // A wake-up: 15 ms break, 9 ms marking.
    void wake() { brk(15); idle(9); }
    uint32_t points() const { return uint32_t(levels.size()); }
    std::vector<Transition> transitions(bool inverted) const {
        std::vector<Transition> out;
        for (uint32_t i = 1; i < levels.size(); ++i)
            if (levels[i] != levels[i - 1]) out.push_back({i, uint8_t(levels[i] ^ uint8_t(inverted)), 0});
        return out;
    }
};

void decode(const Line &line, bool inverted = true) {
    Sdi12Decoder decoder;
    Sdi12Options o;
    o.inverted = inverted;
    const Rational fs{120000, 1};
    TEST_ASSERT_TRUE(decoder.configure(o, fs));
    result.reset(RecordKey{}, 0, Protocol::Sdi12);
    result.samplesPerSecond = fs;
    decoder.start(result, line.levels.front() ^ int(inverted));
    const auto t = line.transitions(inverted);
    decoder.feed(t.data(), unsigned(t.size()), result);
    decoder.finish(line.points(), result);
}
const DecodeEvent *nth(uint8_t kind, unsigned n = 0) {
    for (unsigned i = 0; i < result.count(); ++i)
        if (result.event(i).kind == kind && n-- == 0) return &result.event(i);
    return nullptr;
}
unsigned indexOf(const DecodeEvent *e) { return unsigned(e - &result.event(0)); }
std::string chars(const DecodeEvent &e) {
    std::string s;
    for (unsigned i = 0; i < e.count; ++i) s += char(result.pool(uint16_t(e.payload + i))[0]);
    return s;
}
std::string detail(const DecodeEvent *e, unsigned line, const Settings &s = Settings{}) {
    TableText::Line out;
    TEST_ASSERT_TRUE(TableText::detail(result, indexOf(e), s, line, out));
    return out;
}
} // namespace

void setUp() { result.reset(RecordKey{}, 0, Protocol::Sdi12); }
void tearDown() {}

// The CRC example of the SDI-12 specification: "0+3.14" carries "OqZ".
void test_crc_spec_example() {
    uint16_t crc = 0;
    for (const char *p = "0+3.14"; *p; ++p) crc = Sdi12Decoder::crc16(crc, uint8_t(*p));
    char text[3];
    Sdi12Decoder::encodeCrc(crc, text);
    TEST_ASSERT_EQUAL_MEMORY("OqZ", text, 3);
    uint16_t back = 0;
    TEST_ASSERT_TRUE(Sdi12Decoder::decodeCrc(text, back));
    TEST_ASSERT_EQUAL_HEX16(crc, back);
    TEST_ASSERT_FALSE(Sdi12Decoder::decodeCrc("0+3", back)); // Not CRC characters.
}

void test_protocol_tables() {
    TEST_ASSERT_EQUAL_UINT(1, Protocols::family(Protocol::Sdi12)); // Shares UART's family.
    TEST_ASSERT_EQUAL_STRING("SDI-12", Protocols::name(Protocol::Sdi12));
    TEST_ASSERT_EQUAL_STRING("sdi12", Protocols::key(Protocol::Sdi12));
    Settings s;
    s.protocol = Protocol::Sdi12;
    TEST_ASSERT_EQUAL_UINT(1, s.sources());
    const uint32_t inverted = s.hash();
    s.sdi12Normal = 1;
    TEST_ASSERT_TRUE(s.valid());
    TEST_ASSERT_NOT_EQUAL(inverted, s.hash()); // The polarity changes what a record decodes to.
    s.sdi12Normal = 2;
    TEST_ASSERT_FALSE(s.valid());
}

void test_break_command_response() {
    Line line;
    line.idle(20);
    line.wake();
    line.text("0M!");
    line.idle(10);
    line.text("00011\r\n");
    line.idle(20);
    decode(line);
    const DecodeEvent *b = nth(Sdi12Break), *c = nth(Sdi12Command), *r = nth(Sdi12Response);
    TEST_ASSERT_NOT_NULL(b);
    TEST_ASSERT_NOT_NULL(c);
    TEST_ASSERT_NOT_NULL(r);
    TEST_ASSERT_EQUAL_STRING("BRK", TableText::code(*b));
    TEST_ASSERT_FALSE(TableText::error(*b)); // The wake-up is normal on SDI-12.
    TEST_ASSERT_EQUAL_STRING("0M!", chars(*c).c_str());
    TEST_ASSERT_EQUAL_CHAR('0', Sdi12Decoder::address(*c));
    TEST_ASSERT_EQUAL_CHAR('M', Sdi12Decoder::command(*c));
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(*c));
    TEST_ASSERT_EQUAL_STRING("00011", chars(*r).c_str()); // CR LF not in the payload.
    TEST_ASSERT_TRUE(Sdi12Decoder::commandKnown(*r));
    TEST_ASSERT_EQUAL_CHAR('M', Sdi12Decoder::command(*r));
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(*r));
    TEST_ASSERT_EQUAL_UINT8(7, formatMeta(r->format));
    TEST_ASSERT_EQUAL_STRING("addr 0  start measurement (M)", detail(c, 5).c_str());
    TEST_ASSERT_EQUAL_STRING("addr 0 ready in 1 s, 1 values", detail(r, 5).c_str());
    TEST_ASSERT_EQUAL_STRING("SDI-12 response", detail(r, 0).c_str() + std::strlen("#3 of 3  "));
}

void test_crc_after_measure_with_crc() {
    Line line;
    line.idle(20);
    line.wake();
    line.text("0MC!");
    line.idle(10);
    line.text("00011\r\n");
    line.idle(20);
    line.text("0D0!");
    line.idle(10);
    line.text("0+3.14OqZ\r\n");
    line.idle(20);
    decode(line);
    const DecodeEvent *r = nth(Sdi12Response, 1);
    TEST_ASSERT_NOT_NULL(r);
    TEST_ASSERT_EQUAL_CHAR('D', Sdi12Decoder::command(*r));
    TEST_ASSERT_EQUAL_CHAR('0', Sdi12Decoder::modifier(*r));
    TEST_ASSERT_TRUE(Sdi12Decoder::hasCrc(*r));
    TEST_ASSERT_TRUE(Sdi12Decoder::crcOk(*r));
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(*r));
    TEST_ASSERT_EQUAL_STRING("CRC OqZ ok  1200 7E1 inv DATA CH1", detail(r, 6).c_str());
    char label[16];
    TableText::label(result, indexOf(r), label, sizeof label, 12);
    TEST_ASSERT_EQUAL_STRING("0+3.14", label); // The CRC is left out.
    TableText::label(result, indexOf(nth(Sdi12Command, 1)), label, sizeof label, 12);
    TEST_ASSERT_EQUAL_STRING("0D0!", label);
}

void test_crc_mismatch() {
    Line line;
    line.wake();
    line.text("0MC!");
    line.idle(10);
    line.text("00011\r\n");
    line.idle(20);
    line.text("0D0!");
    line.idle(10);
    line.text("0+3.15OqZ\r\n");
    line.idle(20);
    decode(line);
    const DecodeEvent *r = nth(Sdi12Response, 1);
    TEST_ASSERT_NOT_NULL(r);
    TEST_ASSERT_TRUE(r->flags & CheckFailed);
    TEST_ASSERT_EQUAL_STRING("CRC", TableText::code(*r));
    TEST_ASSERT_EQUAL_STRING("CRC rx OqZ calc Cr[  1200 7E1 inv DATA CH1", detail(r, 6).c_str());
}

// After aM! (no CRC) the data reply has none: nothing to check, no flag.
void test_no_crc_after_plain_measure() {
    Line line;
    line.wake();
    line.text("0M!");
    line.idle(10);
    line.text("00011\r\n");
    line.idle(20);
    line.text("0D0!");
    line.idle(10);
    line.text("0+3.14\r\n");
    line.idle(20);
    decode(line);
    const DecodeEvent *r = nth(Sdi12Response, 1);
    TEST_ASSERT_NOT_NULL(r);
    TEST_ASSERT_FALSE(Sdi12Decoder::hasCrc(*r));
    TEST_ASSERT_FALSE(r->flags & (CheckFailed | NotChecked));
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(*r));
}

// aD0! whose measurement command is not in the record: a CRC is checked only when one is there.
void test_data_reply_without_its_measurement() {
    Line line;
    line.wake();
    line.text("0D0!");
    line.idle(10);
    line.text("0+3.14OqZ\r\n");
    line.idle(20);
    line.text("1D0!");
    line.idle(10);
    line.text("1+2.5+7\r\n");
    line.idle(20);
    line.text("2D0!");
    line.idle(10);
    line.text("2+2.5OqZ\r\n");
    line.idle(20);
    decode(line);
    const DecodeEvent *withCrc = nth(Sdi12Response, 0), *without = nth(Sdi12Response, 1), *unsure = nth(Sdi12Response, 2);
    TEST_ASSERT_NOT_NULL(withCrc);
    TEST_ASSERT_NOT_NULL(without);
    TEST_ASSERT_NOT_NULL(unsure);
    TEST_ASSERT_TRUE(Sdi12Decoder::crcOk(*withCrc));
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(*withCrc));
    // Ends in digits: it has no CRC, so nothing is left unchecked.
    TEST_ASSERT_FALSE(Sdi12Decoder::hasCrc(*without));
    TEST_ASSERT_FALSE(without->flags & (NotChecked | CheckFailed));
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(*without));
    // Ends in three CRC characters that do not match: a damaged CRC or data, not known.
    TEST_ASSERT_TRUE(unsure->flags & NotChecked);
    TEST_ASSERT_FALSE(unsure->flags & CheckFailed);
    TEST_ASSERT_EQUAL_STRING("N/C", TableText::code(*unsure));
}

// The spec's examples b and c (section 4.4.12.3): aMC! with a service request, data over D0 and D1.
void test_spec_examples_with_service_request() {
    Line line;
    line.wake();
    line.text("0MC!");
    line.idle(10);
    line.text("00359\r\n");
    line.idle(200);
    line.text("0\r\n"); // The service request.
    line.idle(20);
    line.wake();
    line.text("0D0!");
    line.idle(10);
    line.text("0+1.11+2.22+3.33+4.44+5.55+6.66I]q\r\n");
    line.idle(20);
    line.text("0D1!");
    line.idle(10);
    line.text("0+7.77+8.88+9.99IvW\r\n");
    line.idle(20);
    line.text("0MC!");
    line.idle(10);
    line.text("00053\r\n");
    line.idle(20);
    line.text("0D0!");
    line.idle(10);
    line.text("0+3.14+2.718+1.414Ipz\r\n");
    line.idle(20);
    decode(line);
    const DecodeEvent *ready = nth(Sdi12Response, 0), *request = nth(Sdi12Response, 1);
    TEST_ASSERT_EQUAL_STRING("addr 0 ready in 35 s, 9 values", detail(ready, 5).c_str());
    TEST_ASSERT_EQUAL_STRING("0", chars(*request).c_str());
    TEST_ASSERT_FALSE(request->flags & (NotChecked | CheckFailed));
    TEST_ASSERT_EQUAL_STRING("addr 0 service request", detail(request, 5).c_str());
    for (unsigned k : {2u, 3u, 5u}) {
        const DecodeEvent *r = nth(Sdi12Response, k);
        TEST_ASSERT_NOT_NULL(r);
        TEST_ASSERT_TRUE(Sdi12Decoder::hasCrc(*r));
        TEST_ASSERT_TRUE(Sdi12Decoder::crcOk(*r));
        TEST_ASSERT_EQUAL_STRING("ok", TableText::code(*r));
    }
    TEST_ASSERT_EQUAL_STRING("addr 0 ready in 5 s, 3 values", detail(nth(Sdi12Response, 4), 5).c_str());
}

// Identify Measurement with CRC (spec 6.x): aIMC_nnn! replies end in a CRC, aIM_nnn! replies do not.
void test_identify_measurement_crc() {
    Line line;
    line.wake();
    line.text("0IMC_001!");
    line.idle(10);
    char reply[32] = "0,RA,mm;";
    uint16_t crc = 0;
    for (const char *p = reply; *p; ++p) crc = Sdi12Decoder::crc16(crc, uint8_t(*p));
    Sdi12Decoder::encodeCrc(crc, reply + std::strlen(reply));
    line.text(reply);
    line.text("\r\n");
    line.idle(20);
    line.text("0IM_001!");
    line.idle(10);
    line.text("0,RA,mm;\r\n");
    line.idle(20);
    decode(line);
    const DecodeEvent *withCrc = nth(Sdi12Response, 0), *plain = nth(Sdi12Response, 1);
    TEST_ASSERT_NOT_NULL(withCrc);
    TEST_ASSERT_NOT_NULL(plain);
    TEST_ASSERT_TRUE(Sdi12Decoder::crcOk(*withCrc));
    TEST_ASSERT_FALSE(Sdi12Decoder::hasCrc(*plain));
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(*plain));
}

void test_continuous_with_crc() {
    Line line;
    line.wake();
    line.text("0RC0!");
    line.idle(10);
    line.text("0+3.14OqZ\r\n");
    line.idle(20);
    decode(line);
    const DecodeEvent *r = nth(Sdi12Response);
    TEST_ASSERT_NOT_NULL(r);
    TEST_ASSERT_TRUE(Sdi12Decoder::crcOk(*r));
    TEST_ASSERT_EQUAL_STRING("addr 0  continuous with CRC (RC)", detail(nth(Sdi12Command), 5).c_str());
}

// A break shorter than the 12 ms the recorder must hold (but longer than a character).
void test_short_break() {
    Line line;
    line.idle(20);
    line.brk(10);
    line.idle(9);
    line.text("0!");
    line.idle(10);
    line.text("0\r\n");
    line.idle(20);
    decode(line);
    const DecodeEvent *b = nth(Sdi12Break);
    TEST_ASSERT_NOT_NULL(b);
    TEST_ASSERT_TRUE(b->flags & SyncError);
    TEST_ASSERT_EQUAL_STRING("TIM", TableText::code(*b));
    const DecodeEvent *c = nth(Sdi12Command);
    TEST_ASSERT_NOT_NULL(c);
    TEST_ASSERT_EQUAL_CHAR(0, Sdi12Decoder::command(*c));
    TEST_ASSERT_EQUAL_STRING("addr 0  acknowledge active", detail(c, 5).c_str());
}

void test_parity_error() {
    Line line;
    line.wake();
    line.character('0');
    line.character('M', true);
    line.character('!');
    line.idle(20);
    decode(line);
    const DecodeEvent *c = nth(Sdi12Command);
    TEST_ASSERT_NOT_NULL(c);
    TEST_ASSERT_TRUE(c->flags & ParityError);
    TEST_ASSERT_EQUAL_STRING("PE", TableText::code(*c));
}

// A reply cut off by the next break: no CR LF.
void test_unterminated_response() {
    Line line;
    line.wake();
    line.text("0M!");
    line.idle(10);
    line.text("0001");
    line.idle(4);
    line.wake();
    line.text("0!");
    line.idle(20);
    decode(line);
    const DecodeEvent *r = nth(Sdi12Response);
    TEST_ASSERT_NOT_NULL(r);
    TEST_ASSERT_EQUAL_STRING("0001", chars(*r).c_str());
    TEST_ASSERT_TRUE(r->flags & Framing);
    TEST_ASSERT_EQUAL_STRING("FE", TableText::code(*r));
    TEST_ASSERT_NOT_NULL(nth(Sdi12Break, 1));
    TEST_ASSERT_NOT_NULL(nth(Sdi12Command, 1));
}

// The record begins less than a character after idle: the first message's bit phase is not known.
void test_fragment_at_record_start() {
    Line line;
    line.idle(1);
    line.text("0M!");
    line.idle(20);
    line.text("1I!");
    line.idle(20);
    decode(line);
    const DecodeEvent *f = nth(Sdi12Fragment);
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_TRUE(f->flags & DecodeEvent::Cut);
    const DecodeEvent *c = nth(Sdi12Command);
    TEST_ASSERT_NOT_NULL(c);
    TEST_ASSERT_EQUAL_STRING("1I!", chars(*c).c_str());
    TEST_ASSERT_EQUAL_STRING("addr 1  send identification (I)", detail(c, 5).c_str());
}

// A record that ends inside a reply.
void test_record_ends_in_reply() {
    Line line;
    line.wake();
    line.text("0D0!");
    line.idle(10);
    line.text("0+3.1");
    decode(line);
    const DecodeEvent *r = nth(Sdi12Response);
    TEST_ASSERT_NOT_NULL(r);
    TEST_ASSERT_TRUE(r->flags & DecodeEvent::Cut);
    TEST_ASSERT_TRUE(r->last <= line.points());
}

void test_address_change_reply() {
    Line line;
    line.wake();
    line.text("0A3!");
    line.idle(10);
    line.text("3\r\n");
    line.idle(20);
    decode(line);
    const DecodeEvent *r = nth(Sdi12Response);
    TEST_ASSERT_NOT_NULL(r);
    TEST_ASSERT_TRUE(Sdi12Decoder::commandKnown(*r));
    TEST_ASSERT_EQUAL_STRING("addr 3 reply to A3", detail(r, 5).c_str());
}

void test_non_inverted_tap() {
    Line line;
    line.idle(20);
    line.wake();
    line.text("0I!");
    line.idle(10);
    line.text("013COMPANY SENSOR1001\r\n");
    line.idle(20);
    decode(line, false);
    const DecodeEvent *r = nth(Sdi12Response);
    TEST_ASSERT_NOT_NULL(r);
    TEST_ASSERT_EQUAL_STRING("013COMPANY SENSOR1001", chars(*r).c_str());
    Settings s;
    s.sdi12Normal = 1;
    TEST_ASSERT_EQUAL_STRING("1200 7E1 DATA CH1", detail(r, 6, s).c_str());
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_crc_spec_example);
    RUN_TEST(test_protocol_tables);
    RUN_TEST(test_break_command_response);
    RUN_TEST(test_crc_after_measure_with_crc);
    RUN_TEST(test_crc_mismatch);
    RUN_TEST(test_no_crc_after_plain_measure);
    RUN_TEST(test_data_reply_without_its_measurement);
    RUN_TEST(test_spec_examples_with_service_request);
    RUN_TEST(test_identify_measurement_crc);
    RUN_TEST(test_continuous_with_crc);
    RUN_TEST(test_short_break);
    RUN_TEST(test_parity_error);
    RUN_TEST(test_unterminated_response);
    RUN_TEST(test_fragment_at_record_start);
    RUN_TEST(test_record_ends_in_reply);
    RUN_TEST(test_address_change_reply);
    RUN_TEST(test_non_inverted_tap);
    return UNITY_END();
}
