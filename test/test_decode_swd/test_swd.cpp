// SWD decoder (src/decode/protocols/swd.cpp) on synthetic SWCLK/SWDIO lines.
// SWD transmits every field least-significant bit first. The request has an even parity bit, ACK is
// three bits, and an ACK-OK transfer has a 32-bit data word followed by its even parity bit.
#include "openosc/decode/protocols/swd.hpp"
#include "openosc/decode/table_text.hpp"
#include <cstring>
#include <unity.h>
#include <vector>

using namespace openosc;
using namespace openosc::decoding;
using namespace openosc::decoding::protocols;

namespace {
ResultSet result;

struct Bus {
    std::vector<Transition> edges;
    uint32_t t = 1000, half = 10;
    int clock = 0, data = 1;

    void set(uint8_t channel, int level, uint32_t at) {
        int &line = channel == 0 ? clock : data;
        if (line == level) return;
        line = level;
        edges.push_back({at, uint8_t(level), channel});
    }
    void bit(unsigned value) {
        set(1, int(value), t + 2);
        set(0, 1, t + half);
        set(0, 0, t + 2 * half);
        t += 2 * half;
    }
    void bits(uint32_t value, unsigned count) {
        for (unsigned i = 0; i < count; ++i) bit((value >> i) & 1u);
    }
    void repeat(unsigned value, unsigned count) { for (unsigned i = 0; i < count; ++i) bit(value); }
    void idle(unsigned count) { repeat(0, count); }
};

uint8_t request(bool ap, bool read, unsigned address) {
    uint8_t value = uint8_t(0x81u | (ap ? 2u : 0u) | (read ? 4u : 0u) | ((address / 4u) & 3u) << 3);
    unsigned parity = 0;
    for (unsigned bit = 1; bit <= 4; ++bit) parity ^= (value >> bit) & 1u;
    return uint8_t(value | parity << 5);
}
void transfer(Bus &bus, bool ap, bool read, unsigned address, unsigned ack, uint32_t data = 0,
              unsigned turns = 1, unsigned level = 1, bool dummy = false, bool badParity = false) {
    bus.bits(request(ap, read, address), 8);
    bus.repeat(level, turns);
    bus.bits(ack, 3);
    if (ack != SwdDecoder::AckOk && !dummy) { bus.repeat(level, turns); return; }
    if (!read) bus.repeat(level, turns);
    bus.bits(data, 32);
    unsigned parity = 0;
    for (unsigned i = 0; i < 32; ++i) parity ^= (data >> i) & 1u;
    bus.bit(parity ^ badParity);
    if (read) bus.repeat(level, turns);
}
void decode(const Bus &bus, unsigned turns = 1, bool dummy = false) {
    SwdDecoder decoder;
    SwdOptions options; options.turnaroundCycles = uint8_t(turns); options.dataPhase = dummy;
    TEST_ASSERT_TRUE(decoder.configure(options));
    result.reset(RecordKey{}, 0, Protocol::Swd);
    result.samplesPerSecond = Rational{100000000, 1};
    decoder.start(result, 0);
    decoder.initialLevel(1, 1);
    // Feed one edge at a time, including boundaries between SWDIO and SWCLK.
    for (const auto &edge : bus.edges) decoder.feed(&edge, 1, result);
    decoder.finish(bus.t + 100, result);
}
} // namespace

void setUp() {}
void tearDown() {}

void test_read_ok_is_decoded_lsb_first() {
    Bus bus;
    bus.idle(8);
    transfer(bus, true, true, 0x0C, SwdDecoder::AckOk, 0xA5C3F00D);
    decode(bus);
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    const auto &event = result.event(0);
    TEST_ASSERT_EQUAL_HEX8(SwdFrame, event.kind);
    TEST_ASSERT_TRUE(SwdDecoder::apnDP(event));
    TEST_ASSERT_TRUE(SwdDecoder::read(event));
    TEST_ASSERT_EQUAL_UINT(0x0C, SwdDecoder::address(event));
    TEST_ASSERT_EQUAL_UINT(SwdDecoder::AckOk, SwdDecoder::ack(event));
    TEST_ASSERT_EQUAL_UINT(44, SwdDecoder::bits(event));
    TEST_ASSERT_EQUAL_UINT8(2, event.count);
    const auto *payload = result.pool(event.payload);
    TEST_ASSERT_EQUAL_HEX16(0xF00D, uint16_t(payload[0] | payload[1] << 8));
    TEST_ASSERT_EQUAL_HEX16(0xA5C3, uint16_t(payload[2] | payload[3] << 8));
    TEST_ASSERT_BITS_LOW(uint16_t(ErrorFlags | Ambiguous | FsLow | DecodeEvent::Cut), event.flags);
}

void test_write_ok_is_decoded_without_data_direction_assumption() {
    Bus bus;
    bus.idle(8);
    transfer(bus, false, false, 0x04, SwdDecoder::AckOk, 0x12345678);
    decode(bus);
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    const auto &event = result.event(0);
    TEST_ASSERT_FALSE(SwdDecoder::apnDP(event));
    TEST_ASSERT_FALSE(SwdDecoder::read(event));
    TEST_ASSERT_EQUAL_UINT(0x04, SwdDecoder::address(event));
    TEST_ASSERT_EQUAL_UINT(44, SwdDecoder::bits(event));
    TEST_ASSERT_EQUAL_HEX16(0x5678, uint16_t(result.pool(event.payload)[0] | result.pool(event.payload)[1] << 8));
    TEST_ASSERT_BITS_LOW(ErrorFlags, event.flags);
}

void test_wait_and_fault_have_no_data_payload() {
    for (unsigned ack : {unsigned(SwdDecoder::AckWait), unsigned(SwdDecoder::AckFault), unsigned(SwdDecoder::AckProtocol)}) {
        Bus bus;
        bus.idle(8);
        transfer(bus, false, true, 0x00, ack);
        decode(bus);
        TEST_ASSERT_EQUAL_UINT(1, result.count());
        TEST_ASSERT_EQUAL_UINT(ack, SwdDecoder::ack(result.event(0)));
        TEST_ASSERT_EQUAL_UINT(11, SwdDecoder::bits(result.event(0)));
        TEST_ASSERT_EQUAL_UINT8(0, result.event(0).count);
        TEST_ASSERT_BITS_HIGH(NoAck, result.event(0).flags);
    }
}

void test_back_to_back_transfers_resynchronise_after_turnaround() {
    Bus bus;
    bus.idle(8);
    transfer(bus, true, true, 0x00, SwdDecoder::AckOk, 0x11223344);
    transfer(bus, false, false, 0x0C, SwdDecoder::AckOk, 0x55667788);
    decode(bus);
    TEST_ASSERT_EQUAL_UINT(2, result.count());
    TEST_ASSERT_EQUAL_UINT(0x00, SwdDecoder::address(result.event(0)));
    TEST_ASSERT_EQUAL_UINT(0x0C, SwdDecoder::address(result.event(1)));
    TEST_ASSERT_TRUE(SwdDecoder::read(result.event(0)));
    TEST_ASSERT_FALSE(SwdDecoder::read(result.event(1)));
}

void test_cut_request_is_not_reported_as_a_complete_frame() {
    Bus tail;
    tail.idle(8);
    tail.bits(request(true, true, 0x00), 5);
    decode(tail);
    TEST_ASSERT_EQUAL_UINT(0, result.count()); // Unsynchronized data alone cannot identify a partial request.
    Bus bus;
    bus.repeat(1, 50); bus.idle(2);
    bus.bits(request(true, true, 0x00), 5); // Known boundary after the line reset.
    decode(bus);
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    TEST_ASSERT_EQUAL_UINT(SwdFragment, result.event(0).kind);
    TEST_ASSERT_TRUE(result.event(0).flags & DecodeEvent::Cut);
    TEST_ASSERT_EQUAL_UINT(5, SwdDecoder::bits(result.event(0)));
}

void test_all_requests_turnarounds_and_consecutive_writes() {
    for (unsigned turns = 1; turns <= 4; ++turns) {
        Bus bus;
        bus.repeat(1, 56); bus.idle(2);
        for (unsigned i = 0; i < 16; ++i)
            transfer(bus, i & 1, i & 2, i & 12, SwdDecoder::AckOk, 0xABCD0000u + i, turns, i & 1);
        decode(bus, turns);
        TEST_ASSERT_EQUAL_UINT(16, result.count());
        for (unsigned i = 0; i < 16; ++i) {
            const auto &e = result.event(i);
            TEST_ASSERT_EQUAL_UINT(0, e.flags);
            TEST_ASSERT_EQUAL_UINT(i, groupOf(e));
            TEST_ASSERT_EQUAL_UINT(turns, SwdDecoder::turnaround(e));
            TEST_ASSERT_EQUAL_UINT(i & 12, SwdDecoder::address(e));
            TEST_ASSERT_EQUAL_UINT(i & 1, SwdDecoder::apnDP(e));
            TEST_ASSERT_EQUAL_UINT((i >> 1) & 1, SwdDecoder::read(e));
            TEST_ASSERT_EQUAL_UINT(i, result.pool(e.payload)[0]);
            TEST_ASSERT_EQUAL_UINT(1000 + (58 + i * (44 + 2 * turns)) * 20 + 10, e.first);
            TEST_ASSERT_EQUAL_UINT(e.first + (43 + (SwdDecoder::read(e) ? 1 : 2) * turns) * 20, e.last);
        }
    }
}
void test_every_capture_end_and_no_fabricated_data() {
    for (unsigned n = 1; n <= 46; ++n) {
        Bus bus;
        bus.repeat(1, 50); bus.idle(2);
        const uint32_t data = 0x13579BDF;
        bus.bits(0xA5, n < 8 ? n : 8);
        if (n > 8) bus.bit(0);
        if (n > 9) bus.bits(1, n < 12 ? n - 9 : 3);
        if (n > 12) bus.bits(data, n < 44 ? n - 12 : 32);
        if (n > 44) bus.bit(0);
        if (n > 45) bus.bit(0);
        decode(bus);
        if (n == 1) { TEST_ASSERT_EQUAL_UINT(0, result.count()); continue; }
        TEST_ASSERT_EQUAL_UINT(1, result.count());
        const auto &e = result.event(0);
        TEST_ASSERT_EQUAL_UINT(n < 8 ? SwdFragment : SwdFrame, e.kind);
        TEST_ASSERT_EQUAL_UINT(n < 9 ? n : n <= 45 ? n - 1 : 44, SwdDecoder::bits(e));
        TEST_ASSERT_EQUAL_UINT(n < 45 ? 0 : 2, e.count);
        TEST_ASSERT_EQUAL_UINT(n < 45, bool(e.flags & DecodeEvent::Cut));
        TEST_ASSERT_EQUAL_UINT(n >= 12, SwdDecoder::hasAck(e));
    }
}
void test_error_response_overrun_discards_dummy_data() {
    for (bool dummy : {false, true}) {
        Bus bus;
        transfer(bus, false, true, 0, SwdDecoder::AckWait, 0x000003A5, 3, 0, dummy);
        transfer(bus, true, false, 4, SwdDecoder::AckFault, 0x000003A5, 3, 1, dummy);
        transfer(bus, true, true, 8, SwdDecoder::AckOk, 0xFFFFFFFF, 3, 0);
        decode(bus, 3, dummy);
        TEST_ASSERT_EQUAL_UINT(3, result.count());
        TEST_ASSERT_EQUAL_STRING("WAIT", TableText::code(result.event(0)));
        TEST_ASSERT_EQUAL_STRING("FLT", TableText::code(result.event(1)));
        TEST_ASSERT_EQUAL_UINT(0, result.event(0).count);
        TEST_ASSERT_EQUAL_UINT(0, result.event(1).count);
        TEST_ASSERT_TRUE(SwdDecoder::complete(result.event(2)));
    }
}
void test_invalid_request_and_data_parity() {
    for (unsigned invalid : {0x20u, 0x40u, 0x80u}) {
        Bus bus;
        bus.repeat(1, 52); bus.idle(2);
        bus.bits(0xA5 ^ invalid, 8);
        bus.idle(8);
        transfer(bus, true, false, 4, SwdDecoder::AckOk, 0xDEADBEEF, 1, 0, false, true);
        decode(bus);
        TEST_ASSERT_EQUAL_UINT(2, result.count());
        TEST_ASSERT_TRUE(result.event(0).flags & (invalid == 0x20 ? ParityError : Framing));
        TEST_ASSERT_FALSE(SwdDecoder::hasAck(result.event(0)));
        TEST_ASSERT_EQUAL_UINT(0, result.event(0).count);
        TEST_ASSERT_TRUE(result.event(1).flags & ParityError);
        TEST_ASSERT_TRUE(SwdDecoder::complete(result.event(1)));
    }
}
void test_reset_and_unsynchronised_prefix() {
    Bus bus;
    bus.repeat(1, 72); bus.idle(3);
    decode(bus);
    TEST_ASSERT_EQUAL_UINT(0, result.count());
    Bus partial;
    partial.repeat(1, 8);
    transfer(partial, false, false, 4, SwdDecoder::AckOk, 0x12345678);
    decode(partial);
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    TEST_ASSERT_EQUAL_UINT(4, SwdDecoder::address(result.event(0)));
    TEST_ASSERT_TRUE(SwdDecoder::complete(result.event(0)));
}
void test_mid_word_prefix_does_not_discard_the_next_request() {
    for (unsigned padding : {0u, 1u, 5u}) {
        Bus bus;
        // Last data bit and parity of an incomplete write. The first eight samples
        // overlap the next request and look like a request with bad parity (0x97).
        bus.idle(padding);
        bus.bits(3, 2);
        transfer(bus, false, true, 0, SwdDecoder::AckOk, 0x01020304, 1, 0);
        transfer(bus, true, false, 8, SwdDecoder::AckOk, 0x12345678);
        decode(bus);
        TEST_ASSERT_EQUAL_UINT(2, result.count());
        TEST_ASSERT_EQUAL_UINT(1000 + (padding + 2) * 20 + 10, result.event(0).first);
        TEST_ASSERT_EQUAL_HEX8(0xA5, SwdDecoder::request(result.event(0)));
        TEST_ASSERT_EQUAL_UINT(0, result.event(0).flags);
        TEST_ASSERT_TRUE(SwdDecoder::complete(result.event(0)));
        TEST_ASSERT_TRUE(SwdDecoder::complete(result.event(1)));
    }
}

void test_quality_flags_survive_the_request() {
    Bus bus;
    transfer(bus, false, true, 0, SwdDecoder::AckOk);
    for (auto &e : bus.edges)
        if (e.index == 1022) e.index = 1029; // First SWDIO transition one point before SWCLK.
    decode(bus);
    TEST_ASSERT_TRUE(result.event(0).flags & Ambiguous);
    Bus fast;
    fast.half = 2;
    transfer(fast, false, true, 0, SwdDecoder::AckOk);
    for (auto &e : fast.edges)
        if (e.channel) --e.index;
    decode(fast);
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    TEST_ASSERT_TRUE(result.event(0).flags & FsLow);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_read_ok_is_decoded_lsb_first);
    RUN_TEST(test_write_ok_is_decoded_without_data_direction_assumption);
    RUN_TEST(test_wait_and_fault_have_no_data_payload);
    RUN_TEST(test_back_to_back_transfers_resynchronise_after_turnaround);
    RUN_TEST(test_cut_request_is_not_reported_as_a_complete_frame);
    RUN_TEST(test_all_requests_turnarounds_and_consecutive_writes);
    RUN_TEST(test_every_capture_end_and_no_fabricated_data);
    RUN_TEST(test_error_response_overrun_discards_dummy_data);
    RUN_TEST(test_invalid_request_and_data_parity);
    RUN_TEST(test_reset_and_unsynchronised_prefix);
    RUN_TEST(test_mid_word_prefix_does_not_discard_the_next_request);
    RUN_TEST(test_quality_flags_survive_the_request);
    return UNITY_END();
}
