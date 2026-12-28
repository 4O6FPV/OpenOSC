#pragma once
#include "openosc/decode/protocols/uart.hpp"

namespace openosc::decoding::protocols {
struct SbusOptions {
    uint32_t baud = 100000; // Futaba S.BUS is fixed at 100 kBd.
    bool inverted = true;   // The line idles low: standard S.BUS is an inverted UART.
    bool valid() const { return baud != 0; }
};
// Futaba S.BUS on one line (plan §8.1, modelled on the Modbus decoder): 100 kBd, 8E2, LSB first, and
// inverted (the line idles low), so by default the capture is inverted before the UART layer decodes it.
// A frame is 25 bytes, or 36 with 24 channels (FrSky), sent back to back:
//   layout  0x0F, 22 or 33 channel bytes (16 or 24 channels of 11 bits, LSB first, packed), a flags byte,
//           0x00 end
//   flags   bit 0 digital channel 17, bit 1 channel 18, bit 2 frame lost, bit 3 failsafe
// Nothing in a frame names its length, and any of its data may look like a start, flags or end byte. The
// idle after the frame tells it (IdleGapBits), so a frame is known once that idle or the record ends.
// One SbusFrame event from the start byte to the end byte:
//   field  bits 0-3 the flags byte's low nibble (ch17, ch18, frame lost, failsafe); 0 while !flagsKnown()
//   payload 16 or 24 channels, 0..2047 each, as little-endian 16-bit elements; a Cut frame those received whole
// Flags: ParityError, Framing (a stop bit at space, or the end byte's low nibble not 0x0/0x4), Note
// (failsafe), Cut (the frame runs past the record, or an idle gap ended it early), LengthUnknown (the record
// ends right after 25 bytes and holds no whole frame to tell the length by), FsLow. Bytes before the first
// start byte are one Cut SbusFragment, with a 0x0F among them that begins no whole frame: a record that begins
// inside a frame has no start byte before its first idle gap.
class SbusDecoder final : public ProtocolDecoder {
public:
    static constexpr uint8_t Header = 0x0F;
    static constexpr unsigned Channels = 16, LongChannels = 24, ChannelBits = 11;
    static constexpr unsigned FrameBytes = 25, LongFrameBytes = 36, Overhead = 3; // Overhead: start, flags, end.
    // The bytes of a frame are sent back to back; a gap of this many bit times between characters means
    // the frame is over. Any value well under the multi-millisecond inter-frame idle works; 24 bits
    // tolerates per-byte jitter.
    static constexpr uint32_t IdleGapBits = 24;
    static constexpr uint8_t Ch17 = 0x01, Ch18 = 0x02, FrameLost = 0x04, Failsafe = 0x08;
    bool configure(const SbusOptions &options, const Rational &samplesPerSecond);
    void start(ResultSet &result, int initialLevel) override;
    void feed(const Transition *transitions, unsigned count, ResultSet &result) override;
    void finish(uint32_t samples, ResultSet &result) override;
    uint32_t dropped() const { return writer_.dropped(); }
    // Unpack `count` channels of 11 bits, LSB first, from the channel bytes.
    static void unpack(const uint8_t *channelBytes, uint16_t *channels, unsigned count = Channels);
    // Event field readers.
    static unsigned flags(const DecodeEvent &e) { return e.field & 0x0Fu; }
    static bool flagsKnown(const DecodeEvent &e) { return !(e.flags & (DecodeEvent::Cut | LengthUnknown)); }
    static bool ch17(const DecodeEvent &e) { return e.field & Ch17; }
    static bool ch18(const DecodeEvent &e) { return e.field & Ch18; }
    static bool frameLost(const DecodeEvent &e) { return e.field & FrameLost; }
    static bool failsafe(const DecodeEvent &e) { return e.field & Failsafe; }
private:
    enum class State : uint8_t { Hunt, Collect };
    // What follows the bytes collected: an idle gap, a start byte or another one sent back to back, or the
    // record's end before either is seen.
    enum class After : uint8_t { Idle, Start, Data, Record };
    void edge(uint32_t index, int level, ResultSet &result);
    void character(ResultSet &result);
    void onByte(uint8_t value, uint32_t first, uint32_t last, uint16_t err, ResultSet &result);
    bool idleBefore(uint32_t first) const { return first > lastByteEnd_ && clock_.bits(first - lastByteEnd_) >= IdleGapBits; }
    void collect(uint8_t value, uint32_t first, uint32_t last, uint16_t err);
    void close(After after, ResultSet &result);
    unsigned wholeFrame(After after) const;
    void emitFrame(unsigned size, uint16_t flags, ResultSet &result);
    void flushFragment(ResultSet &result);
    uint16_t base() const { return clock_.low() ? uint16_t(FsLow) : uint16_t(0); }
    BitClock clock_;
    CharacterFormat format_;
    CharacterReceiver rx_;
    EventWriter writer_;
    uint8_t raw_[LongFrameBytes]{};
    uint32_t frameFirst_ = 0, fragmentFirst_ = 0, fragmentLast_ = 0, lastByteEnd_ = 0;
    uint32_t headEnd_ = 0, tailFirst_ = 0;   // The end of the 25th byte collected, the start of the 26th.
    uint16_t headFlags_ = 0, tailFlags_ = 0; // The errors of the first 25 bytes, and of those after them.
    uint8_t count_ = 0;
    uint8_t known_ = 0;                      // Bytes in the last frame an idle gap ended; 0: none yet.
    State state_ = State::Hunt;
    int8_t level_ = -1;
    bool configured_ = false, inverted_ = true, fragment_ = false;
    bool idleSeen_ = false;                  // An idle gap came before the bytes collected.
    bool loose_ = false;                     // The start byte follows other bytes without a gap: it may be data.
};
} // namespace openosc::decoding::protocols
