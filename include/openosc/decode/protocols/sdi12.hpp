#pragma once
#include "openosc/decode/protocols/uart.hpp"

namespace openosc::decoding::protocols {
struct Sdi12Options {
    bool inverted = true; // The SDI-12 data line idles low (marking below 1 V, spacing above 3.5 V).
};
// SDI-12 (v1.4) on its one data line: 1200 Bd 7E1, LSB first, idle low. The data recorder wakes the
// sensors with a break (spacing for 12 ms or more), then sends a command; one sensor answers on the same
// line. Every character is printable ASCII, so a message is framed by its terminator, never by its length
// (spec v1.4, 2/20/2023, sections 4.4 and 4.4.12; a sensor's service request is a bare a<CR><LF>):
//   command   a<command>!       a: the address (0-9, a-z, A-Z, or '?' for the address query)
//   response  a<values><CR><LF> (aDn!, aRn! replies; aM!, aC!, aV!, aH! replies give the time and count)
// After aMC!, aCC! or a high-volume aHA! (and on aRCn! and aIMC_nnn! replies) the response ends in a CRC:
// CRC-16 (polynomial 0xA001 reflected, from 0) over every character from the address to the last value,
// sent as three characters 0x40 | bits 15-12, 0x40 | bits 11-6, 0x40 | bits 5-0.
// Events (family 1, kinds Sdi12*): a Sdi12Command from the address to the '!', a Sdi12Response from the
// address to the LF (its payload without the CR LF), a Sdi12Break, Sdi12Fragment for characters before
// the line was idle a whole character (their bit phase is not known). Each message's characters are its
// payload: Bytes, 7 bits.
//   field  bits 0-7 the address; bits 8-15 and 16-23 the first two command characters (a response: the
//          command it answers, when the command to its address came just before it in the record);
//          bit 24 that command is known; bit 25 the last three characters are a CRC; bit 26 it matched.
// Flags: ParityError, Framing (a stop bit at spacing, or a message that ends without its terminator: a
// gap of a whole character, a break or MaxMessage characters), CheckFailed (an expected CRC does not
// match), NotChecked (a reply whose command is not in the record, ending in three CRC characters that do
// not match: a CRC or data, unknown),
// Ambiguous (a character START whose bit phase is not known), Cut (the record ends inside the message),
// SyncError on a break shorter than 12 ms. The v1.4 binary high-volume replies (aDBn!) are not decoded.
class Sdi12Decoder final : public ProtocolDecoder {
public:
    static constexpr uint32_t Baud = 1200;
    static constexpr uint32_t BreakNs = 12000000; // The recorder holds spacing at least 12 ms.
    static constexpr unsigned MaxMessage = 120;   // Longer than any SDI-12 message: a runaway line.
    static constexpr uint32_t CommandKnown = 1u << 24, HasCrc = 1u << 25, CrcOk = 1u << 26;
    bool configure(const Sdi12Options &options, const Rational &samplesPerSecond);
    void start(ResultSet &result, int initialLevel) override;
    void feed(const Transition *transitions, unsigned count, ResultSet &result) override;
    void finish(uint32_t samples, ResultSet &result) override;
    uint32_t dropped() const { return writer_.dropped(); }
    static uint16_t crc16(uint16_t crc, uint8_t c);
    // The three CRC characters of a 16-bit CRC, and the CRC they carry (false: not CRC characters).
    static void encodeCrc(uint16_t crc, char out[3]);
    static bool decodeCrc(const char in[3], uint16_t &crc);
    static char address(const DecodeEvent &e) { return char(e.field & 0xFFu); }
    static char command(const DecodeEvent &e) { return char((e.field >> 8) & 0xFFu); }
    static char modifier(const DecodeEvent &e) { return char((e.field >> 16) & 0xFFu); }
    static bool commandKnown(const DecodeEvent &e) { return e.field & CommandKnown; }
    static bool hasCrc(const DecodeEvent &e) { return e.field & HasCrc; }
    static bool crcOk(const DecodeEvent &e) { return e.field & CrcOk; }
    // A response's CRC as received (its last three characters) and as calculated over the characters
    // before them, read from the result pool. False when its last three characters are not a CRC.
    static bool crcValues(const ResultSet &set, const DecodeEvent &e, uint16_t &received, uint16_t &calculated);
    // The command's short name ("start measurement"), from its first two command characters.
    static const char *commandName(char command, char modifier);
    // 0-9, a-z, A-Z: 0..61; anything else (the '?' query): -1.
    static int addressIndex(char c);
private:
    enum class Crc : uint8_t { None, Expected, Unknown }; // A reply's CRC, as its command asked for.
    void edge(uint32_t index, int level, ResultSet &result);
    void character(ResultSet &result);
    void single(ResultSet &result, uint8_t kind, uint32_t first, uint32_t last, uint16_t flags);
    void openMessage(ResultSet &result, uint32_t first, bool unsure);
    void add(ResultSet &result, uint8_t c, uint32_t first, uint32_t last);
    // Closes the open message at `last` as `kind`: Sdi12Command (at '!'), Sdi12Response (at CR LF), or 0
    // (no terminator: a gap, a break, the record's end or MaxMessage) with `flags` (Framing, Cut).
    void closeMessage(ResultSet &result, uint32_t last, uint8_t kind, uint16_t flags);
    void command(DecodeEvent &e, bool terminated);
    uint16_t response(DecodeEvent &e, bool terminated); // Its flags: CheckFailed, NotChecked.
    uint16_t base() const { return clock_.low() ? uint16_t(FsLow) : uint16_t(0); }
    BitClock clock_;
    CharacterFormat format_;
    CharacterReceiver rx_;
    EventWriter writer_;
    uint32_t frame_ = 0, breakPoints_ = 0;
    uint32_t idleSince_ = 0, breakStart_ = 0, lastEnd_ = 0, crFirst_ = 0, crLast_ = 0;
    // The CRC mode of each address after its last measurement command (aMC!, aCC!, aH: with CRC).
    uint64_t crcKnown_ = 0, crcMode_ = 0;
    uint8_t text_[MaxMessage]{};
    uint8_t length_ = 0;
    uint16_t messageFlags_ = 0;
    // The last command, for the response after it: its address, two command characters and CRC.
    char pendingAddress_ = 0, pendingCommand_ = 0, pendingModifier_ = 0;
    Crc pendingCrc_ = Crc::Unknown;
    int8_t level_ = -1;
    bool configured_ = false, inverted_ = true, synced_ = false, unsure_ = false, inBreak_ = false;
    bool spaceAtStart_ = false, open_ = false, fragment_ = false, cr_ = false, pending_ = false;
};
} // namespace openosc::decoding::protocols
