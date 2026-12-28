#pragma once
#include "openosc/companion/signal_levels.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace openosc::companion {
inline constexpr unsigned Baud = 500000;
inline constexpr unsigned StopBits = 2, CharacterBits = 1 + 8 + StopBits;
inline constexpr unsigned Payload = 112, Stream = Payload - 3, Networks = 8;
inline constexpr unsigned SsidBytes = 32, PasswordBytes = 63;
inline constexpr unsigned ApNameBytes = sizeof("OpenOSC-XXXXXX") - 1;
inline constexpr char DefaultApPassword[] = "12345678";
inline constexpr unsigned LegacyApPasswordBytes = 12, LegacyApPasswordOffset = 13;
inline constexpr unsigned NetworkNameOffset = LegacyApPasswordOffset + LegacyApPasswordBytes;
inline constexpr uint8_t Version = 0xC2;
enum class Command : uint8_t {
    Hello = 1, Sleep, Status, Mode, Scan, Network, Join, Bluetooth, Tcp, Idle, Clock, Exchange, PrepareSwd, EnterSwd,
    FetchReply, WifiPower, FileExchange, DevelopmentMode, ReleaseLink, Link, Stream, Buzzer, BuzzerHold, BuzzerSetup
};
// BuzzerSetup (GitHub #730): request {duty percent, Beeper::Duties}, reply {result}. The module plays every
// later tone (and the one playing) with it until it restarts (Beeper::DefaultDuty); the instrument sends it
// each time the link starts. A module that does not know it answers Failed: the instrument shows the
// setting as needing a module update, and the tones keep the module's own duty.
// Link: request {LinkVersion, speed index}, reply {result, LinkVersion, speed index}, at the speed the
// link runs at. A module that does not know it, or the index, answers Failed (the instrument then asks
// for a lower one). After its Ok reply the module runs at the agreed speed. It returns to Baud by
// itself, as it always starts there (wake, SWD handoff): with no valid frame for SpeedRevertMs, or
// asked RepeatedFetches times (at least FetchSpacingMs apart) for a reply it has sent already.
// Indices 0 to 2 are those of the first modules with Link.
inline constexpr uint8_t LinkVersion = 1;
inline constexpr unsigned Speeds[] = {Baud, 1000000, 1250000, 2000000, 4000000};
inline constexpr unsigned SpeedCount = sizeof Speeds / sizeof *Speeds;
inline constexpr unsigned SpeedRevertMs = 1200, RepeatedFetches = 8, FetchSpacingMs = 2;
// FetchReply for a sequence the module holds no reply for: {Invalid} under FetchReply's own command
// (from modules with the faster speeds; earlier ones stay silent). The request did not arrive, so
// sending it again cannot repeat it.
// Stream (agreed by Link only): the Exchange of a long frame, the instrument's output to the module.
// Request {session, receive allowance, flags, output}; reply (an ordinary frame) {result, session,
// credit (16 bits), input}.
inline constexpr uint8_t LongVersion = 0xC3;
inline constexpr unsigned LongPayload = 1024, StreamHead = 3, StreamReplyHead = 4;
inline constexpr unsigned StreamInput = Payload - StreamReplyHead; // The most input a Stream reply carries.
enum class Result : uint8_t { Ok, Invalid, Failed, Sleeping, NoSavedNetwork, DevelopmentActive };
enum class Mode : uint8_t { Off, Station, AccessPoint };
enum Flag : uint8_t { Connected = 1, Ble = 2, Tcp = 4, Scanning = 8, TimeValid = 16, Joining = 32, WifiSettings = 64, FileRequest = 128 };
enum StatusRequest : uint8_t { UserActivity = 1, IncludeDevelopment = 2, ReadoutUnprotected = 4, IncludeScpiSession = 8,
                               IncludeSignalLevels = 0x10, IncludeBuzzer = 0x20, IncludeBuzzerHold = 0x40, IncludeWifiSettings = 128 };
// Each buzzer flag is sent only when the corresponding capability is requested.
enum StatusModeFlags : uint8_t { BuzzerHoldAvailable = 0x20, BuzzerPlaying = 0x40, BuzzerAvailable = 0x80 };
// The upper bits of the network count are only sent to instruments that request them.
// ScpiSession asks the instrument to exchange SCPI data with the module.
enum StatusDetails : uint8_t { NetworkCountMask = 0x0f, HasSignalLevels = 0x10, ScpiSession = 0x20,
                               DevelopmentEnabled = 0x40, DevelopmentAvailable = 0x80 };
static_assert(Networks <= NetworkCountMask);
// An extended status starts its variable part with power. In AP mode a length-prefixed
// password follows it. A requested signal extension comes next, before the network name.
inline constexpr unsigned SignalLevelsBytes = 3;
static_assert(NetworkNameOffset + 2 + PasswordBytes + SignalLevelsBytes + ApNameBytes <= Payload);
inline constexpr uint8_t IdleMinutes[] = {0, 1, 5, 15, 30};
inline constexpr uint8_t DefaultIdleMinutes = 15;
inline bool idleValid(uint8_t value) {
    for (auto minutes : IdleMinutes) if (value == minutes) return true;
    return false;
}

struct Frame {
    uint8_t sequence = 0;
    Command command = Command::Hello;
    uint8_t size = 0;
    uint8_t data[Payload]{};
};
inline void writeStatusSignals(Frame &frame, unsigned &offset, SignalLevels levels) {
    frame.data[4] |= HasSignalLevels;
    frame.data[offset] = uint8_t(levels.wifi);
    frame.data[offset + 1] = uint8_t(levels.ble);
    frame.data[offset + 2] = levels.apClients;
    offset += SignalLevelsBytes;
}
// Ordinary and legacy status replies have no extension, even when the request asked for it.
inline bool readStatusSignals(const Frame &frame, unsigned &offset, SignalLevels &levels) {
    levels = {};
    if (frame.command != Command::Status || !(frame.data[4] & HasSignalLevels)) return true;
    if (offset > frame.size || frame.size - offset < SignalLevelsBytes) return false;
    const auto read = [](uint8_t wire) {
        const auto dbm = int8_t(wire);
        return signalValid(dbm) ? dbm : SignalUnavailable;
    };
    levels = {read(frame.data[offset]), read(frame.data[offset + 1]), frame.data[offset + 2]};
    offset += SignalLevelsBytes;
    return true;
}
// CRC-16/CCITT-FALSE, a byte at a time.
class Crc16 {
public:
    void add(uint8_t byte) {
        crc_ ^= uint16_t(byte) << 8;
        for (unsigned bit = 0; bit < 8; ++bit) crc_ = uint16_t((crc_ << 1) ^ (crc_ & 0x8000 ? 0x1021 : 0));
    }
    void add(const uint8_t *data, size_t bytes) { for (size_t i = 0; i < bytes; ++i) add(data[i]); }
    uint16_t value() const { return crc_; }
private:
    uint16_t crc_ = 0xffff;
};
inline uint16_t checksum(const uint8_t *data, size_t bytes) {
    Crc16 crc;
    crc.add(data, bytes);
    return crc.value();
}
inline void put32(uint8_t *out, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) out[i] = uint8_t(value >> (8 * i));
}
inline uint32_t get32(const uint8_t *in) {
    return uint32_t(in[0]) | uint32_t(in[1]) << 8 | uint32_t(in[2]) << 16 | uint32_t(in[3]) << 24;
}

// Zero-delimited COBS, with a CRC covering the protocol version, sequence, command and payload.
class Wire {
public:
    static constexpr unsigned Overhead = 9, Bytes = Payload + Overhead;
    static size_t encode(const Frame &frame, uint8_t (&out)[Bytes]) {
        if (frame.size > Payload) return 0;
        uint8_t raw[Payload + 6]{Version, frame.sequence, uint8_t(frame.command), frame.size};
        std::memcpy(raw + 4, frame.data, frame.size);
        const auto crc = checksum(raw, 4 + frame.size);
        raw[4 + frame.size] = uint8_t(crc);
        raw[5 + frame.size] = uint8_t(crc >> 8);
        out[0] = 0; // Clear any truncated frame left at the receiver.
        size_t code = 1, used = 2;
        for (size_t i = 0; i < size_t(frame.size) + 6; ++i) {
            if (raw[i]) out[used++] = raw[i];
            else { out[code] = uint8_t(used - code); code = used++; }
        }
        out[code] = uint8_t(used - code);
        out[used++] = 0;
        return used;
    }

    void reset() { count_ = 0; invalid_ = false; }
    bool feed(uint8_t byte, Frame &frame) {
        if (byte) {
            if (count_ < sizeof input_) input_[count_++] = byte;
            else invalid_ = true;
            return false;
        }
        const bool valid = !invalid_ && decode(frame);
        reset();
        return valid;
    }

private:
    bool decode(Frame &frame) const {
        uint8_t raw[Payload + 6];
        unsigned read = 0, used = 0;
        while (read < count_) {
            const unsigned copy = unsigned(input_[read++]) - 1;
            if (copy > count_ - read || copy > sizeof raw - used) return false;
            std::memcpy(raw + used, input_ + read, copy);
            used += copy;
            read += copy;
            if (read < count_) {
                if (used == sizeof raw) return false;
                raw[used++] = 0;
            }
        }
        if (used < 6 || raw[0] != Version || raw[3] != used - 6 ||
            checksum(raw, used - 2) != (uint16_t(raw[used - 1]) << 8 | raw[used - 2])) return false;
        frame.sequence = raw[1];
        frame.command = Command(raw[2]);
        frame.size = raw[3];
        std::memcpy(frame.data, raw + 4, frame.size);
        return true;
    }
    uint8_t input_[Bytes - 2]{};
    unsigned count_ = 0;
    bool invalid_ = false;
};
// Standard COBS for frames longer than a code byte reaches (a 0xFF code: 254 bytes, no zero
// after them), written with a leading and a trailing delimiter. The ordinary Wire never needs it.
class CobsWriter {
public:
    // Encoded bytes for `raw` bytes, both delimiters included.
    static constexpr size_t bound(size_t raw) { return raw + raw / 254 + 3; }
    explicit CobsWriter(uint8_t *out) : out_(out) { out_[0] = 0; }
    void put(uint8_t byte) {
        if (!byte) { close(); return; }
        out_[used_++] = byte;
        if (used_ - code_ == 0xFF) { out_[code_] = 0xFF; code_ = used_++; }
    }
    void put(const uint8_t *data, size_t bytes) { for (size_t i = 0; i < bytes; ++i) put(data[i]); }
    size_t finish() { out_[code_] = uint8_t(used_ - code_); out_[used_++] = 0; return used_; }
private:
    void close() { out_[code_] = uint8_t(used_ - code_); code_ = used_++; }
    uint8_t *out_;
    size_t code_ = 1, used_ = 2;
};
// A long frame: version, sequence, command, size (16 bits), payload, CRC of all of them.
class LongWire {
public:
    static constexpr unsigned Head = 5, Overhead = Head + 2, Bytes = CobsWriter::bound(LongPayload + Overhead);
    // `payload` of `size` <= LongPayload; `out`: Bytes at least. Returns the encoded length.
    static size_t encode(uint8_t sequence, Command command, const uint8_t *payload, size_t size, uint8_t *out) {
        if (size > LongPayload) return 0;
        const uint8_t head[Head] = {LongVersion, sequence, uint8_t(command), uint8_t(size), uint8_t(size >> 8)};
        Crc16 crc;
        crc.add(head, Head);
        crc.add(payload, size);
        CobsWriter writer(out);
        writer.put(head, Head);
        writer.put(payload, size);
        writer.put(uint8_t(crc.value()));
        writer.put(uint8_t(crc.value() >> 8));
        return writer.finish();
    }
};
// The module's receiver: ordinary frames and long ones from one byte stream. A long frame arrives
// only once Link agreed on it; anything else of that version is dropped as noise.
struct LongFrame {
    uint8_t sequence = 0;
    Command command = Command::Stream;
    uint16_t size = 0;
    uint8_t data[LongPayload]{};
};
class Receiver {
public:
    enum class Kind { None, Frame, Long };
    void reset() { count_ = 0; invalid_ = false; }
    Kind feed(uint8_t byte, Frame &frame, LongFrame &longFrame) {
        if (byte) {
            if (count_ < sizeof input_) input_[count_++] = byte;
            else invalid_ = true;
            return Kind::None;
        }
        const Kind kind = invalid_ ? Kind::None : decode(frame, longFrame);
        reset();
        return kind;
    }
private:
    Kind decode(Frame &frame, LongFrame &longFrame) {
        // In place: every decoded byte lands at or before the code byte that announced it.
        unsigned read = 0, used = 0;
        while (read < count_) {
            const unsigned code = input_[read++], copy = code - 1;
            if (copy > count_ - read) return Kind::None;
            std::memmove(input_ + used, input_ + read, copy);
            used += copy;
            read += copy;
            if (read < count_ && code != 0xFF) input_[used++] = 0;
        }
        const uint8_t *raw = input_;
        if (used >= 6 && raw[0] == Version && raw[3] <= Payload && raw[3] == used - 6 &&
            checksum(raw, used - 2) == (uint16_t(raw[used - 1]) << 8 | raw[used - 2])) {
            frame.sequence = raw[1];
            frame.command = Command(raw[2]);
            frame.size = raw[3];
            std::memcpy(frame.data, raw + 4, frame.size);
            return Kind::Frame;
        }
        const unsigned size = used >= LongWire::Overhead ? unsigned(raw[3] | raw[4] << 8) : 0;
        if (used >= LongWire::Overhead && raw[0] == LongVersion && size <= LongPayload && size == used - LongWire::Overhead &&
            checksum(raw, used - 2) == (uint16_t(raw[used - 1]) << 8 | raw[used - 2])) {
            longFrame.sequence = raw[1];
            longFrame.command = Command(raw[2]);
            longFrame.size = uint16_t(size);
            std::memcpy(longFrame.data, raw + LongWire::Head, size);
            return Kind::Long;
        }
        return Kind::None;
    }
    uint8_t input_[LongWire::Bytes]{};
    unsigned count_ = 0;
    bool invalid_ = false;
};
} // namespace openosc::companion
