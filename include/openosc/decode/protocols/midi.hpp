#pragma once
#include "openosc/decode/protocols/uart.hpp"

namespace openosc::decoding::protocols {
struct MidiOptions {
    bool inverted = false; // The receiver's optocoupler output and a sender's DIN pin 5 idle high.
};
// MIDI 1.0 (MIDI 1.0 Detailed Specification 4.2, MMA) on one line: 31250 Bd 8N1, LSB first, idle high
// (the current loop's "no current"). A status byte (bit 7 set) starts a message and its data bytes (bit 7
// clear) follow; a channel message's status may be left out while it repeats (running status), so a
// message can be data bytes alone. System Common and System Exclusive cancel running status. The
// System Real-Time bytes (0xF8..0xFF) are single bytes that may come anywhere, even inside another
// message (spec p. 30): they are their own events, stored after the message they interrupted.
//   channel  0x8n Note Off, 0x9n Note On, 0xAn Poly Pressure, 0xBn Control Change (CC 120..127 the
//            Channel Mode messages), 0xCn Program Change, 0xDn Channel Pressure, 0xEn Pitch Bend
//   common   0xF1 MTC quarter frame, 0xF2 Song Position, 0xF3 Song Select, 0xF6 Tune Request (0xF4, 0xF5
//            undefined)
//   SysEx    0xF0 .. 0xF7 (EOX); any other status but real-time also ends it
// Events (family 1, kinds Midi*): a MidiMessage per channel or common message, its bytes as received
// (the status first unless it ran on); MidiRealtime one byte; MidiSysex from 0xF0 to the EOX (CONT
// segments past 255 bytes); MidiFragment data bytes with no status known (before the record's first status
// byte, or after a common message), or characters before the line was first idle a whole character.
//   field  bits 0-7 the message's status (also the one a running status message took over); bit 8 the
//          status ran on (not in the payload); bit 9 a SysEx with its EOX
// Flags: Framing (a stop bit at space), Cut (the record ends inside the message, or the next status came
// before its data were complete), Note (an undefined status 0xF4, 0xF5, 0xF9, 0xFD, a SysEx ended by
// another status, or an EOX with no SysEx), FsLow.
class MidiDecoder final : public ProtocolDecoder {
public:
    static constexpr uint32_t Baud = 31250;
    static constexpr uint32_t RunningStatus = 1u << 8, Eox = 1u << 9;
    static constexpr unsigned MaxPending = 16; // Real-time bytes held while a message is open.
    bool configure(const MidiOptions &options, const Rational &samplesPerSecond);
    void start(ResultSet &result, int initialLevel) override;
    void feed(const Transition *transitions, unsigned count, ResultSet &result) override;
    void finish(uint32_t samples, ResultSet &result) override;
    uint32_t dropped() const { return writer_.dropped() + lostRealtime_; }
    // Data bytes a status takes (0xF0 and the real-time bytes: 0); -1 for a data byte.
    static int dataBytes(uint8_t status);
    static uint8_t status(const DecodeEvent &e) { return uint8_t(e.field & 0xFFu); }
    static bool runningStatus(const DecodeEvent &e) { return e.field & RunningStatus; }
    static bool eox(const DecodeEvent &e) { return e.field & Eox; }
    // A message's data byte `i` (0, 1): its payload after the status, when the status is in it.
    static int data(const ResultSet &set, const DecodeEvent &e, unsigned i);
    static unsigned channel(const DecodeEvent &e) { return (status(e) & 0x0Fu) + 1u; } // 1..16.
    static bool channelMessage(const DecodeEvent &e) { return status(e) >= 0x80 && status(e) < 0xF0; }
    // "C4" for 60 (C4 = middle C = 60), up to "G9" for 127.
    static void noteName(unsigned note, char *out, unsigned capacity);
    static const char *statusName(uint8_t status); // "Note On", "Clock", ... nullptr for a data byte.
    static const char *shortName(uint8_t status);  // "On", "Clk", ...
    static const char *controllerName(unsigned cc); // The common controllers; nullptr otherwise.
private:
    struct Pending { uint32_t first; uint16_t flags; uint8_t value; }; // Its end: first + one character.
    void edge(uint32_t index, int level, ResultSet &result);
    void character(ResultSet &result);
    void onByte(uint8_t value, uint32_t first, uint32_t last, uint16_t err, ResultSet &result);
    void startMessage(uint8_t status, bool running, uint32_t first);
    void addByte(uint8_t value, uint32_t first, uint32_t last, uint16_t err);
    void closeMessage(ResultSet &result, uint16_t flags);
    void closeSysex(ResultSet &result, uint32_t last, uint16_t flags);
    void closeOpen(ResultSet &result, uint16_t flags); // Whatever is open: Cut message, SysEx without EOX.
    void fragmentByte(uint8_t value, uint32_t first, uint32_t last, uint16_t err, ResultSet &result);
    void flushFragment(ResultSet &result);
    void single(ResultSet &result, uint8_t kind, uint8_t value, uint32_t first, uint32_t last, uint16_t flags);
    void flushPending(ResultSet &result);
    uint16_t base() const { return clock_.low() ? uint16_t(FsLow) : uint16_t(0); }
    BitClock clock_;
    CharacterFormat format_;
    CharacterReceiver rx_;
    EventWriter writer_;
    Pending pending_[MaxPending]{};
    uint8_t bytes_[3]{};
    uint32_t first_ = 0, last_ = 0, fragmentFirst_ = 0, fragmentLast_ = 0, sysexLast_ = 0, idleFrom_ = 0, frame_ = 0;
    uint32_t lostRealtime_ = 0;
    uint16_t flags_ = 0, fragmentFlags_ = 0, sysexFlags_ = 0;
    uint8_t status_ = 0, running_ = 0, count_ = 0, need_ = 0, pendingCount_ = 0;
    int8_t level_ = -1;
    bool configured_ = false, inverted_ = false, message_ = false, statusRan_ = false, sysex_ = false, synced_ = false, fragment_ = false;
};
} // namespace openosc::decoding::protocols
