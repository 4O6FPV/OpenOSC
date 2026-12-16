#pragma once
#include "openosc/decode/protocols/types.hpp"

namespace openosc::decoding::protocols {
// Serial Wire Debug (Arm Debug Interface v5): SWCLK on one line and the bidirectional SWDIO on the
// other. A transfer is sampled on SWCLK's rising edge. The decoder infers SWDIO ownership from the
// protocol's turnaround slots; it does not require a separate direction trace.
struct SwdOptions {
    uint8_t clockChannel = 0, dataChannel = 1;
    uint32_t windowPoints = 1;
    uint8_t turnaroundCycles = 1;
    bool dataPhase = false; // WAIT/FAULT clocks a dummy data phase with overrun detection.
    bool valid() const {
        return clockChannel <= 1 && dataChannel <= 1 && clockChannel != dataChannel && windowPoints &&
               turnaroundCycles >= 1 && turnaroundCycles <= 4;
    }
};

// One SwdFrame event covers an SWD request, its ACK and (for an ACK-OK transfer) the data word.
//   field  request byte, in the wire's LSB-first representation (start, APnDP, RnW, A2, A3, parity,
//          stop, park); the accessors below expose its fields.
//   aux    bits 0-2 ACK, bits 3-4 turnaround minus one, bits 8-15 sampled bits excluding turnaround,
//          bits 16-23 raw request for CSV, bits 24-31 group.
//   payload two Words16 elements for an ACK-OK transfer, little endian, or none for an error/incomplete
//          transfer. A SwdFragment is reserved for a record cut before a complete request is found.
// Flags: ParityError for request or data parity, NoAck for WAIT/FAULT/PROTOCOL ACKs, Framing for an
// invalid request, Ambiguous for edges in the two-line uncertainty window, FsLow for a short clock
// half-period and Cut when the record ends inside a transfer.
class SwdDecoder final : public ProtocolDecoder {
public:
    static constexpr unsigned RequestBits = 8, AckBits = 3, DataBits = 33;
    static constexpr uint8_t AckOk = 1, AckWait = 2, AckFault = 4, AckProtocol = 7;
    bool configure(const SwdOptions &options);
    void start(ResultSet &result, int initialLevel) override;
    void initialLevel(uint8_t channel, int level);
    void feed(const Transition *transitions, unsigned count, ResultSet &result) override;
    void finish(uint32_t samples, ResultSet &result) override;
    uint32_t dropped() const { return writer_.dropped(); }
    uint32_t windowOverflows() const { return queue_.overflows(); }
    static uint8_t request(const DecodeEvent &e) { return uint8_t(e.field); }
    static bool apnDP(const DecodeEvent &e) { return request(e) & (1u << 1); }
    static bool read(const DecodeEvent &e) { return request(e) & (1u << 2); }
    static unsigned address(const DecodeEvent &e) { return (request(e) >> 3 & 3u) * 4u; }
    static unsigned ack(const DecodeEvent &e) { return e.aux & 7u; }
    static unsigned bits(const DecodeEvent &e) { return e.aux >> 8 & 0xFFu; }
    static bool hasAck(const DecodeEvent &e) { return bits(e) >= RequestBits + AckBits; }
    static unsigned turnaround(const DecodeEvent &e) { return 1u + ((e.aux >> 3) & 3u); }
    static bool complete(const DecodeEvent &e) { return bits(e) == RequestBits + AckBits + DataBits; }

private:
    static constexpr unsigned MaxPrefix = RequestBits + 4 + AckBits;
    unsigned ackStart() const { return RequestBits + options_.turnaroundCycles; }
    unsigned response() const { return prefix_ >> ackStart(); }
    bool reading() const { return prefix_ & 4u; }
    void process(const CoincidenceQueue::Item &item, ResultSet &result);
    void sample(unsigned value, uint32_t index, uint16_t flags, ResultSet &result);
    void prefixBit(unsigned value, uint32_t index, uint16_t flags, ResultSet &result);
    void slide();
    void emit(ResultSet &result, uint16_t flags = 0);
    SwdOptions options_;
    CoincidenceQueue queue_;
    EventWriter writer_;
    uint32_t lastEdge_ = 0, lastBit_ = 0, word_ = 0;
    uint32_t indices_[MaxPrefix]{};
    uint16_t prefix_ = 0, ambiguous_ = 0, slow_ = 0, dataFlags_ = 0;
    uint8_t clocks_ = 0, dataBits_ = 0, skip_ = 0, highRun_ = 0;
    int8_t clock_ = -1, data_ = -1;
    bool configured_ = false, seenEdge_ = false, low_ = false, aligned_ = false;
};
} // namespace openosc::decoding::protocols
