// SMBus on the I2C decoder (src/decode/protocols/i2c.cpp, I2cOptions::smbus) and its Detail text
// (src/decode/table_text.cpp): the PEC (CRC-8, x^8 + x^2 + x + 1) Off, On and Auto across a repeated
// START, tTIMEOUT, and the message names. Synthetic SDA (CH1) and SCL (CH2) as test_decode_i2c: 20
// points a bit, SDA changing 5 points into SCL low.
#include "openosc/decode/export/csv_stream.hpp"
#include "openosc/decode/protocols/i2c.hpp"
#include "openosc/decode/settings.hpp"
#include "openosc/decode/table_text.hpp"
#include <unity.h>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

using namespace openosc::decoding;
using namespace openosc::decoding::protocols;

namespace {
ResultSet result;

struct Bus {
    std::vector<Transition> edges;
    uint32_t t = 100;
    int sda = 1, scl = 1;
    uint8_t pec = 0; // The PEC of what was sent since the last START.
    void set(uint8_t channel, int level, uint32_t at) {
        int &line = channel == 0 ? sda : scl;
        if (line == level) return;
        line = level;
        edges.push_back({at, uint8_t(level), channel});
    }
    void start() { set(0, 0, t); set(1, 0, t + 10); t += 10; pec = 0; }
    void repeatedStart() { set(0, 1, t + 5); set(1, 1, t + 10); set(0, 0, t + 15); set(1, 0, t + 20); t += 20; }
    void bit(int b) { set(0, b, t + 5); set(1, 1, t + 10); set(1, 0, t + 20); t += 20; }
    void byte(uint8_t value, int ack = 0) {
        for (int i = 7; i >= 0; --i) bit((value >> i) & 1);
        bit(ack);
        pec = I2cDecoder::crc8(pec, value);
    }
    void bytes(std::initializer_list<uint8_t> values) { for (uint8_t v : values) byte(v); }
    void block(uint8_t count) {
        byte(count);
        for (unsigned i = 0; i < count; ++i) byte(uint8_t(i));
    }
    void sendPec(uint8_t xorWith = 0) { byte(uint8_t(pec ^ xorWith)); }
    void stop() { set(0, 0, t + 5); set(1, 1, t + 10); set(0, 1, t + 20); t += 40; }
};

void decode(const Bus &bus, SmbusPec pec, bool smbus = true, uint32_t timeoutPoints = 0) {
    I2cDecoder decoder;
    I2cOptions o;
    o.smbus = smbus; o.pec = pec; o.timeoutPoints = timeoutPoints;
    TEST_ASSERT_TRUE(decoder.configure(o));
    RecordKey key;
    key.valid = true; key.samples = bus.t + 100;
    result.reset(key, 0, smbus ? Protocol::Smbus : Protocol::I2c);
    decoder.start(result, 1);
    decoder.initialLevel(1, 1);
    decoder.feed(bus.edges.data(), unsigned(bus.edges.size()), result);
    decoder.finish(key.samples, result);
    result.status = DecodeStatus::Done;
    result.processed = result.samples = key.samples;
    result.samplesPerSecond = {2000000, 1};
}
const char *detail(unsigned index, unsigned number) {
    static TableText::Line line;
    Settings s;
    s.protocol = Protocol::Smbus;
    TEST_ASSERT_TRUE(TableText::detail(result, index, s, number, line));
    return line;
}
const char *message(unsigned index) { return detail(index, 7); }
void contains(const char *expected, const char *text) {
    if (!std::strstr(text, expected)) TEST_FAIL_MESSAGE(text);
}

Bus fullBlockWrite(uint8_t address, uint8_t pecXor = 0) {
    Bus bus;
    bus.start(); bus.bytes({uint8_t(address << 1), 0x3C}); bus.block(255);
    bus.sendPec(pecXor); bus.stop();
    return bus;
}
} // namespace

void setUp() {}
void tearDown() {}

void test_crc8_is_the_smbus_pec() {
    uint8_t crc = 0;
    for (const char *c = "123456789"; *c; ++c) crc = I2cDecoder::crc8(crc, uint8_t(*c));
    TEST_ASSERT_EQUAL_HEX8(0xF4, crc); // CRC-8/SMBUS check value.
}

void test_write_word_with_pec_on() {
    Bus bus;
    bus.start(); bus.bytes({0x16 << 1, 0x3C, 0x34, 0x12}); bus.sendPec(); bus.stop();
    decode(bus, SmbusPec::On);
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    const auto &e = result.event(0);
    TEST_ASSERT_TRUE(I2cDecoder::hasPec(e));
    TEST_ASSERT_EQUAL_HEX16(0, e.flags & (ErrorFlags | NotChecked));
    TEST_ASSERT_EQUAL_STRING("ok", TableText::code(e));
    contains("Write Word cmd 3C 1234", message(0));
    contains("PEC", message(0));
    contains("ok", message(0));
}

void test_wrong_pec_is_flagged() {
    Bus bus;
    bus.start(); bus.bytes({0x16 << 1, 0x3C, 0x34, 0x12}); bus.sendPec(0x5A); bus.stop();
    decode(bus, SmbusPec::On);
    const auto &e = result.event(0);
    TEST_ASSERT_TRUE(e.flags & CheckFailed);
    TEST_ASSERT_EQUAL_STRING("PEC", TableText::code(e));
    contains("bad", message(0));
}

void test_block_write_continuation_checks_wrong_pec_even_at_host_address() {
    for (uint8_t address : {0x16, 0x08}) {
        decode(fullBlockWrite(address, 0x5A), SmbusPec::On);
        TEST_ASSERT_EQUAL_UINT(2, result.count());
        TEST_ASSERT_EQUAL_UINT(255, result.event(0).count);
        const auto &last = result.event(1);
        TEST_ASSERT_TRUE(last.flags & DecodeEvent::Continued);
        TEST_ASSERT_EQUAL_UINT(3, last.count); // Two remaining data bytes and the PEC.
        TEST_ASSERT_TRUE(last.flags & CheckFailed);
        TEST_ASSERT_EQUAL_STRING("PEC", TableText::code(last));
        contains("Block Write cmd 3C 255 B", message(0));
        contains("bad", message(0));
        contains("end STOP", detail(0, 6));
        contains("CHECK", detail(0, 4));
        contains("Continuation 2 B", message(1));
        contains("bad", message(1));
    }
}

void test_valid_block_write_pec_at_host_address() {
    const auto bus = fullBlockWrite(0x08);
    for (auto mode : {SmbusPec::On, SmbusPec::Auto}) {
        decode(bus, mode);
        TEST_ASSERT_EQUAL_UINT(2, result.count());
        TEST_ASSERT_TRUE(I2cDecoder::hasPec(result.event(1)));
        TEST_ASSERT_FALSE(result.event(1).flags & (CheckFailed | NotChecked));
        contains("Block Write cmd 3C 255 B  PEC 8A ok", message(0));
        contains("248 F6 F7 F8 F9 FA FB FC FD", detail(0, 10 + 31));
        contains("256 FE 8A", detail(0, 10 + 32));
        contains("ok", message(1));
    }
}

void test_block_write_at_segment_boundary() {
    for (uint8_t count : {252, 253}) {
        Bus bus;
        bus.start(); bus.bytes({0x2C, 0x3C}); bus.block(count); bus.sendPec(); bus.stop();
        decode(bus, SmbusPec::On);
        // The PEC is either the last byte of the first row or the only byte of the second.
        TEST_ASSERT_EQUAL_UINT(count == 252 ? 1 : 2, result.count());
        contains(count == 252 ? "Block Write cmd 3C 252 B" : "Block Write cmd 3C 253 B", message(0));
        contains("ok", message(0));
    }
}

void test_segmented_block_read_and_next_transaction() {
    Bus bus;
    bus.start(); bus.bytes({0x2C, 0x20});
    bus.repeatedStart(); bus.byte(0x2D); bus.block(255); bus.byte(bus.pec, 1); bus.stop();
    bus.start(); bus.byte(0x2C); bus.stop();
    decode(bus, SmbusPec::On);
    TEST_ASSERT_EQUAL_UINT(4, result.count());
    contains("Block Read cmd 20 255 B", message(1));
    contains("ok", message(1));
    contains("NACKs 1", detail(1, 6));
    contains("Continuation 1 B", message(2));
    contains("Quick Command", message(3));
}

void test_segmented_write_ending_in_repeated_start() {
    Bus bus;
    bus.start(); bus.bytes({0x2C, 0x11}); bus.block(254);
    bus.repeatedStart(); bus.byte(0x2D); bus.block(1); bus.stop();
    decode(bus, SmbusPec::Off);
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    contains("Read setup cmd 11 255 B", message(0));
    contains("end Sr", detail(0, 6));
    contains("Block Process Call cmd 11 1 B", message(2));
}

void test_segmented_write_without_stop_is_incomplete() {
    Bus bus;
    bus.start(); bus.bytes({0x2C, 0x3C}); bus.block(255);
    decode(bus, SmbusPec::On);
    contains("Incomplete 257 B", message(0));
    contains("PEC n/c", message(0));
    contains("CUT", detail(0, 4));
}

void test_csv_keeps_pec_on_the_continuation_only() {
    for (uint8_t mask : {0, 0x5A}) {
        decode(fullBlockWrite(0x08, mask), SmbusPec::On);
        exporting::DecodeCsvStream stream;
        TEST_ASSERT_TRUE(stream.begin(result, {}));
        std::string csv;
        uint8_t chunk[64];
        for (size_t n; (n = stream.read(chunk, sizeof chunk));) csv.append(reinterpret_cast<const char *>(chunk), n);
        TEST_ASSERT_TRUE(stream.done());
        const auto row = csv.rfind('\n', csv.size() - 2);
        TEST_ASSERT_NOT_EQUAL(std::string::npos, row);
        TEST_ASSERT_TRUE(csv.find("crc8_smbus") > row);
        contains(mask ? ",crc8_smbus,failed,D0," : ",crc8_smbus,ok,8A,", csv.c_str() + row);
    }
}

void test_read_word_pec_spans_the_repeated_start() {
    Bus bus;
    bus.start(); bus.bytes({0x0B << 1, 0x09});      // Command 0x09 ...
    bus.repeatedStart(); bus.byte((0x0B << 1) | 1); // ... then read the word and its PEC.
    bus.bytes({0xCD, 0xAB}); bus.byte(bus.pec, 1); bus.stop();
    decode(bus, SmbusPec::Auto);
    TEST_ASSERT_EQUAL_UINT(2, result.count());
    TEST_ASSERT_FALSE(I2cDecoder::hasPec(result.event(0))); // The command half ends with Sr.
    TEST_ASSERT_TRUE(I2cDecoder::hasPec(result.event(1)));
    TEST_ASSERT_FALSE(result.event(1).flags & CheckFailed);
    contains("Read setup cmd 09", message(0));
    contains("Read Word cmd 09 ABCD", message(1));
    contains("PEC", message(1));
}

void test_auto_without_pec_takes_every_byte_as_data() {
    Bus bus;
    bus.start(); bus.bytes({0x16 << 1, 0x3C, 0x55}); bus.stop(); // Write Byte, no PEC (0x55 is not it).
    TEST_ASSERT_NOT_EQUAL(0x55, I2cDecoder::crc8(I2cDecoder::crc8(0, 0x16 << 1), 0x3C));
    decode(bus, SmbusPec::Auto);
    const auto &e = result.event(0);
    TEST_ASSERT_FALSE(I2cDecoder::hasPec(e));
    TEST_ASSERT_EQUAL_HEX16(0, e.flags & (ErrorFlags | NotChecked));
    contains("Write Byte cmd 3C 55", message(0));
}

void test_pec_off_never_takes_a_pec() {
    Bus bus;
    bus.start(); bus.bytes({0x16 << 1, 0x3C}); bus.sendPec(); bus.stop();
    decode(bus, SmbusPec::Off);
    TEST_ASSERT_FALSE(I2cDecoder::hasPec(result.event(0)));
    contains("Write Byte cmd 3C", message(0)); // The PEC read as the data byte.
}

void test_plain_i2c_is_unchanged() {
    Bus bus;
    bus.start(); bus.bytes({0x16 << 1, 0x3C}); bus.sendPec(); bus.stop();
    decode(bus, SmbusPec::On, false);
    TEST_ASSERT_FALSE(I2cDecoder::hasPec(result.event(0)));
    TEST_ASSERT_EQUAL_HEX16(0, result.event(0).flags & (ErrorFlags | NotChecked));
}

void test_block_read_by_its_byte_count() {
    Bus bus;
    bus.start(); bus.bytes({0x0B << 1, 0x20});
    bus.repeatedStart(); bus.byte((0x0B << 1) | 1);
    bus.bytes({3, 'a', 'b', 'c'}); bus.byte(bus.pec, 1); bus.stop();
    decode(bus, SmbusPec::On);
    TEST_ASSERT_FALSE(result.event(1).flags & CheckFailed);
    contains("Block Read cmd 20 3 B", message(1));
}

void test_send_and_receive_byte_and_quick_command() {
    Bus bus;
    bus.start(); bus.byte(0x48 << 1); bus.byte(0xA5); bus.stop();       // Send Byte.
    bus.start(); bus.byte((0x48 << 1) | 1); bus.byte(0x5A, 1); bus.stop(); // Receive Byte.
    bus.start(); bus.byte(0x48 << 1); bus.stop();                        // Quick Command.
    decode(bus, SmbusPec::Off);
    TEST_ASSERT_EQUAL_UINT(3, result.count());
    contains("Send Byte A5", message(0));
    contains("Receive Byte 5A", message(1));
    contains("Quick Command (write)", message(2));
}

void test_alert_response_names_the_device() {
    Bus bus;
    bus.start(); bus.byte((0x0C << 1) | 1); bus.byte(0x2C << 1, 1); bus.stop();
    decode(bus, SmbusPec::Off);
    contains("Alert Response from 2C", message(0));
}

void test_clock_held_low_past_ttimeout() {
    Bus bus;
    bus.start(); bus.byte(0x16 << 1); bus.t += 1000; bus.byte(0x3C); bus.stop(); // SCL low 1000+ points.
    decode(bus, SmbusPec::Off, true, 500);
    TEST_ASSERT_TRUE(result.event(0).flags & SyncError);
    TEST_ASSERT_EQUAL_STRING("TIM", TableText::code(result.event(0)));
    decode(bus, SmbusPec::Off, true, 2000); // Under tTIMEOUT: no flag.
    TEST_ASSERT_FALSE(result.event(0).flags & SyncError);
}

void test_cut_message_with_pec_on_is_not_checked() {
    Bus bus;
    bus.start(); bus.bytes({0x16 << 1, 0x3C}); // The record ends before the PEC and the STOP.
    decode(bus, SmbusPec::On);
    TEST_ASSERT_TRUE(result.event(0).flags & DecodeEvent::Cut);
    TEST_ASSERT_TRUE(result.event(0).flags & NotChecked);
}

void test_pec_exceptions_and_short_transfers() {
    Bus bus;
    bus.start(); bus.bytes({0x10, 0x58, 0x34}); bus.sendPec(); bus.stop(); // High status byte happens to match the CRC.
    bus.start(); bus.byte(0x16 << 1); bus.stop();
    bus.start(); bus.byte(0x16 << 1); bus.sendPec(); bus.stop(); // A Send Byte has at least one data byte.
    for (auto mode : {SmbusPec::Auto, SmbusPec::On}) {
        decode(bus, mode);
        TEST_ASSERT_EQUAL_UINT(3, result.count());
        contains("Host Notify from 2C", message(0));
        contains("Quick Command", message(1));
        contains("Send Byte", message(2));
        for (unsigned i = 0; i < 3; ++i) TEST_ASSERT_FALSE(I2cDecoder::hasPec(result.event(i)));
        TEST_ASSERT_FALSE(result.event(0).flags & (NotChecked | CheckFailed));
        TEST_ASSERT_FALSE(result.event(1).flags & (NotChecked | CheckFailed));
    }
}

void test_timeout_at_record_end() {
    Bus bus;
    bus.start(); bus.byte(0x16 << 1);
    decode(bus, SmbusPec::On, true, 100); // Exactly the threshold.
    TEST_ASSERT_FALSE(result.event(0).flags & SyncError);
    ++bus.t;
    decode(bus, SmbusPec::On, true, 100);
    TEST_ASSERT_TRUE(result.event(0).flags & SyncError);
    TEST_ASSERT_TRUE(result.event(0).flags & NotChecked);
    contains("Incomplete", message(0));
    decode(bus, SmbusPec::On, false, 100);
    TEST_ASSERT_FALSE(result.event(0).flags & SyncError);
}

void test_bad_segment_cannot_certify_the_final_pec() {
    Bus bus;
    bus.start(); bus.byte(0x16 << 1); bus.bit(0); bus.bit(1);
    bus.repeatedStart(); bus.bytes({0x2D, 0x42}); bus.sendPec(); bus.stop();
    decode(bus, SmbusPec::On);
    TEST_ASSERT_TRUE(result.event(0).flags & Framing);
    TEST_ASSERT_TRUE(result.event(1).flags & NotChecked);
    TEST_ASSERT_FALSE(I2cDecoder::hasPec(result.event(1)));
}

void test_block_process_call_checks_both_counts() {
    Bus bus;
    bus.start(); bus.bytes({0x2C, 0x11, 2, 0x11, 0x22});
    bus.repeatedStart(); bus.bytes({0x2D, 2, 0x33, 0x44}); bus.stop();
    bus.start(); bus.bytes({0x2C, 0x11, 5, 0x11, 0x22});
    bus.repeatedStart(); bus.bytes({0x2D, 2, 0x33, 0x44}); bus.stop();
    decode(bus, SmbusPec::Off);
    contains("Block Process Call cmd 11 2 B", message(1));
    contains("Read after Sr", message(3));
}

void test_protocol_entry() {
    TEST_ASSERT_EQUAL_STRING("SMBus", Protocols::name(Protocol::Smbus));
    TEST_ASSERT_EQUAL_STRING("smbus", Protocols::key(Protocol::Smbus));
    TEST_ASSERT_EQUAL_UINT(Protocols::family(Protocol::I2c), Protocols::family(Protocol::Smbus));
    Settings s;
    s.protocol = Protocol::Smbus; s.enabled = 1;
    TEST_ASSERT_TRUE(s.valid());
    TEST_ASSERT_EQUAL_UINT(3, s.sources());
    s.smbusPec = 3;
    TEST_ASSERT_FALSE(s.valid());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_crc8_is_the_smbus_pec);
    RUN_TEST(test_write_word_with_pec_on);
    RUN_TEST(test_wrong_pec_is_flagged);
    RUN_TEST(test_block_write_continuation_checks_wrong_pec_even_at_host_address);
    RUN_TEST(test_valid_block_write_pec_at_host_address);
    RUN_TEST(test_block_write_at_segment_boundary);
    RUN_TEST(test_segmented_block_read_and_next_transaction);
    RUN_TEST(test_segmented_write_ending_in_repeated_start);
    RUN_TEST(test_segmented_write_without_stop_is_incomplete);
    RUN_TEST(test_csv_keeps_pec_on_the_continuation_only);
    RUN_TEST(test_read_word_pec_spans_the_repeated_start);
    RUN_TEST(test_auto_without_pec_takes_every_byte_as_data);
    RUN_TEST(test_pec_off_never_takes_a_pec);
    RUN_TEST(test_plain_i2c_is_unchanged);
    RUN_TEST(test_block_read_by_its_byte_count);
    RUN_TEST(test_send_and_receive_byte_and_quick_command);
    RUN_TEST(test_alert_response_names_the_device);
    RUN_TEST(test_clock_held_low_past_ttimeout);
    RUN_TEST(test_cut_message_with_pec_on_is_not_checked);
    RUN_TEST(test_pec_exceptions_and_short_transfers);
    RUN_TEST(test_timeout_at_record_end);
    RUN_TEST(test_bad_segment_cannot_certify_the_final_pec);
    RUN_TEST(test_block_process_call_checks_both_counts);
    RUN_TEST(test_protocol_entry);
    return UNITY_END();
}
