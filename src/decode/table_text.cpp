#include "openosc/decode/table_text.hpp"
#include "openosc/decode/protocols/can_fd_view.hpp"
#include "openosc/decode/protocols/dmx.hpp"
#include "openosc/decode/protocols/i2c.hpp"
#include "openosc/decode/protocols/i3c.hpp"
#include "openosc/decode/protocols/mavlink.hpp"
#include "openosc/decode/protocols/onewire.hpp"
#include "openosc/decode/protocols/modbus.hpp"
#include "openosc/decode/protocols/sbus.hpp"
#include "openosc/decode/protocols/sdi12.hpp"
#include "openosc/decode/protocols/midi.hpp"
#include "openosc/decode/protocols/crsf.hpp"
#include "openosc/decode/protocols/dcf77.hpp"
#include "openosc/decode/protocols/dshot.hpp"
#include "openosc/decode/protocols/ws2812.hpp"
#include "openosc/decode/protocols/ir.hpp"
#include "openosc/decode/protocols/mdio.hpp"
#include "openosc/decode/protocols/swd.hpp"
#include "openosc/decode/protocols/cjtag.hpp"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

// Integers only in the formats: the firmware's nano printf has no %f or %g.
namespace openosc::decoding {
namespace {
using namespace protocols;
constexpr long TimeLimit = 9999999; // "-99999.99": Time characters in hundredths.
constexpr struct { const char *name; int exponent; } Units[] = {{"ns", -9}, {"us", -6}, {"ms", -3}, {"s", 0}};
double scale(int exponent) { return std::pow(10.0, -exponent); }
// Text cut to `width` characters ('~' marks the cut) or padded with spaces to it.
void cell(char *out, const char *text, unsigned width) {
    const size_t length = std::strlen(text);
    if (length > width) { std::memcpy(out, text, width - 1); out[width - 1] = '~'; }
    else { std::memcpy(out, text, length); std::memset(out + length, ' ', width - length); }
}
void hundredths(long value, char *out, unsigned capacity) {
    const long magnitude = value < 0 ? -value : value;
    std::snprintf(out, capacity, "%s%ld.%02ld", value < 0 ? "-" : "", magnitude / 100, magnitude % 100);
}
// Appends to a fixed line; false (nothing added) when the text would pass the line's width.
struct Writer {
    char *out;
    unsigned used = 0, width;
    Writer(char *o, unsigned w) : out(o), width(w) { out[0] = 0; }
    bool add(const char *format, ...) __attribute__((format(printf, 2, 3))) {
        char text[64];
        va_list args;
        va_start(args, format);
        std::vsnprintf(text, sizeof text, format, args);
        va_end(args);
        const size_t n = std::strlen(text);
        if (used + n > width) return false;
        std::memcpy(out + used, text, n + 1);
        used += unsigned(n);
        return true;
    }
};
bool wideId(const ResultSet &set) { // A 29-bit CAN ID or a plugin's value past 16 bits in the set: the wide ID column.
    const bool plugin = set.protocol() == Protocol::Plugin;
    if (!plugin && set.protocol() != Protocol::Can) return false;
    for (unsigned i = 0; i < set.count(); ++i)
        if (plugin ? set.event(i).field > 0xFFFF : set.event(i).kind == CanFrame && (set.event(i).field >> 29 & 1)) return true;
    return false;
}
unsigned idWidth(const ResultSet *set) { return set && wideId(*set) ? 8 : 4; }
// Hex digits of one element: UART and SPI carry their bits in the format meta.
unsigned digits(const DecodeEvent &e) {
    const unsigned kind = protocolOf(e.kind);
    const unsigned bits = (kind == 1 || kind == 3) && formatMeta(e.format) ? formatMeta(e.format) : 8 * elementBytes(e.format);
    return bits ? (bits + 3) / 4 : 2;
}
unsigned element(const ResultSet &set, const DecodeEvent &e, unsigned i) {
    const unsigned size = elementBytes(e.format);
    const uint8_t *p = set.pool(uint16_t(e.payload + i * size));
    return size == 2 ? unsigned(p[0] | p[1] << 8) : p[0];
}
bool payload(const DecodeEvent &e) { return e.payload != 0xFFFF && e.count && elementBytes(e.format); }
bool smbus(const ResultSet &set, const DecodeEvent &e) { return e.kind == I2cTransaction && set.protocol() == Protocol::Smbus; }
// The first DMX512, MIDI SysEx or SMBus row describes the entire group. Each CONT row still shows its own segment.
struct DetailSpan {
    unsigned last, count;
    uint16_t flags;
};
DetailSpan detailSpan(const ResultSet &set, unsigned index) {
    const auto &e = set.event(index);
    DetailSpan span{index, e.count, e.flags};
    if ((e.flags & DecodeEvent::Continued) || (e.kind != DmxPacket && e.kind != MidiSysex && !smbus(set, e))) return span;
    while (span.last + 1 < set.count() && continuesGroup(e, set.event(span.last + 1))) {
        const auto &next = set.event(++span.last);
        span.count += next.count;
        span.flags |= next.flags & ~DecodeEvent::Continued;
    }
    return span;
}
unsigned detailElement(const ResultSet &set, unsigned index, unsigned last, unsigned k) {
    while (k >= set.event(index).count && index < last) { k -= set.event(index).count; ++index; }
    return element(set, set.event(index), k);
}
// A plugin packet's own text, as much as the writer holds (a '~' when cut).
void packetText(const ResultSet &set, const DecodeEvent &e, Writer &w) {
    if (!payload(e)) return;
    const auto *text = reinterpret_cast<const char *>(set.pool(e.payload));
    const unsigned room = w.width - w.used;
    if (e.count <= room) w.add("%.*s", int(e.count), text);
    else if (room) w.add("%.*s~", int(room - 1), text);
}
// The characters formatUartAscii writes for `value`.
unsigned uartAsciiWidth(unsigned value, unsigned hexDigits) {
    if (value >= 0x20 && value <= 0x7E) return 1;
    return value == 0x00 || value == 0x09 || value == 0x0A || value == 0x0D ? 2 : 2 + hexDigits;
}
// Formats a single UART data word as printable ASCII, a C escape (\0, \t, \n, \r), or \xHH.
void formatUartAscii(unsigned value, unsigned hexDigits, char *out, unsigned capacity) {
    if (!capacity) return;
    if (value >= 0x20 && value <= 0x7E) { std::snprintf(out, capacity, "%c", char(value)); return; }
    switch (value) {
    case 0x00: std::snprintf(out, capacity, "\\0"); return;
    case 0x09: std::snprintf(out, capacity, "\\t"); return;
    case 0x0A: std::snprintf(out, capacity, "\\n"); return;
    case 0x0D: std::snprintf(out, capacity, "\\r"); return;
    default: std::snprintf(out, capacity, "\\x%0*X", int(hexDigits), value); return;
    }
}
// The UART elements in ASCII/escaped form, as many as the writer holds (a '~' when cut).
void uartAsciiElements(const ResultSet &set, const DecodeEvent &e, Writer &w) {
    if (!payload(e)) return;
    const unsigned d = digits(e);
    for (unsigned i = 0; i < e.count; ++i) {
        char token[12];
        formatUartAscii(element(set, e, i), d, token, sizeof token);
        const unsigned len = unsigned(std::strlen(token));
        const bool more = i + 1 < e.count;
        if (w.used + len + (more ? 1u : 0u) > w.width) { w.add("~"); return; }
        w.add("%s", token);
    }
}
// The elements in HEX, space separated, as many as the writer holds (a '~' when cut).
void elements(const ResultSet &set, const DecodeEvent &e, Writer &w, unsigned from = 0) {
    if (!payload(e)) return;
    const unsigned d = digits(e);
    for (unsigned i = from; i < e.count; ++i) {
        const bool more = i + 1 < e.count;
        if (w.used + d + (more ? 2 : 0) > w.width) { w.add("~"); return; }
        w.add("%0*X%s", int(d), element(set, e, i), more ? " " : "");
    }
}
bool sdi12(uint8_t kind) { return kind >= Sdi12Command && kind <= Sdi12Fragment; }
// An SDI-12 message's characters after its address, as text (a CRC left out, '.' for a control
// character, '~' when cut).
void sdi12Text(const ResultSet &set, const DecodeEvent &e, Writer &w) {
    if (!payload(e)) return;
    const unsigned end = e.count - (Sdi12Decoder::hasCrc(e) && e.count >= 4 ? 3u : 0u);
    for (unsigned i = 1; i < end; ++i) {
        const unsigned c = element(set, e, i);
        if (w.used + 1 + (i + 1 < end ? 1 : 0) > w.width) { w.add("~"); return; }
        w.add("%c", c >= 32 && c < 127 ? char(c) : '.');
    }
}
bool midi(uint8_t kind) { return kind >= MidiMessage && kind <= MidiFragment; }
// Zero velocity releases the note. Keep the wire status in the event for running status and CSV.
bool midiNoteOff(const ResultSet &set, const DecodeEvent &e) {
    return (MidiDecoder::status(e) & 0xF0u) == 0x90 && MidiDecoder::data(set, e, 1) == 0;
}
// A MIDI message's DATA: "On C4 100", "CC7 64", "PB +512", "Clock", "SysEx 7E 7F ~" (bytes after F0).
void midiDescribe(const ResultSet &set, const DecodeEvent &e, char *id, unsigned idSize, Writer &w) {
    using M = MidiDecoder;
    const uint8_t s = M::status(e);
    if (e.kind == MidiSysex) {
        if (!(e.flags & DecodeEvent::Continued)) { w.add(e.count > 1 ? "SysEx " : "SysEx"); elements(set, e, w, 1); }
        else elements(set, e, w);
        return;
    }
    if (e.kind == MidiRealtime || s >= 0xF0) {
        w.add("%s", M::shortName(s));
        if (s == 0xF4 || s == 0xF5 || s == 0xF9 || s == 0xFD) w.add(" %02X", unsigned(s));
        const int a = M::data(set, e, 0), b = M::data(set, e, 1);
        if (s == 0xF1 && a >= 0) w.add(" %u:%X", unsigned(a) >> 4 & 7u, unsigned(a) & 15u);
        else if (s == 0xF2 && b >= 0) w.add(" %u", unsigned(a) | unsigned(b) << 7);
        else if (s == 0xF3 && a >= 0) w.add(" %u", unsigned(a));
        return;
    }
    std::snprintf(id, idSize, "%u", M::channel(e));
    const int a = M::data(set, e, 0), b = M::data(set, e, 1);
    char note[8];
    switch (s & 0xF0u) {
    case 0x80: case 0x90: case 0xA0:
        w.add("%s", midiNoteOff(set, e) ? "Off" : M::shortName(s));
        if (a >= 0) { M::noteName(unsigned(a), note, sizeof note); w.add(" %s", note); }
        if (b >= 0) w.add(" %u", unsigned(b));
        return;
    case 0xB0: w.add("CC"); if (a >= 0) w.add("%u", unsigned(a)); if (b >= 0) w.add(" %u", unsigned(b)); return;
    case 0xE0:
        w.add("PB");
        if (b >= 0) w.add(" %+d", int(unsigned(a) | unsigned(b) << 7) - 8192);
        return;
    default: w.add("%s", M::shortName(s)); if (a >= 0) w.add(" %u", unsigned(a)); return; // PC, CAT.
    }
}
// A MIDI event's label on the trace: "On C4", "CC7", "PC5", "Clock", "SysEx".
void midiLabel(const ResultSet &set, const DecodeEvent &e, char *out, unsigned capacity) {
    using M = MidiDecoder;
    const uint8_t s = M::status(e);
    if (e.kind == MidiFragment) { std::snprintf(out, capacity, ".."); return; }
    if (e.kind == MidiSysex) { std::snprintf(out, capacity, (e.flags & DecodeEvent::Continued) ? "+SysEx" : "SysEx"); return; }
    const int a = M::data(set, e, 0);
    char note[8] = "";
    switch (s & 0xF0u) {
    case 0x80: case 0x90: case 0xA0:
        if (a >= 0) M::noteName(unsigned(a), note, sizeof note);
        std::snprintf(out, capacity, "%s %s", midiNoteOff(set, e) ? "Off" : M::shortName(s), note);
        return;
    case 0xB0: case 0xC0:
        if (a >= 0) std::snprintf(out, capacity, "%s%u", M::shortName(s), unsigned(a));
        else std::snprintf(out, capacity, "%s", M::shortName(s));
        return;
    default: std::snprintf(out, capacity, "%s", M::shortName(s)); return;
    }
}
// MIDI Detail: what the message says in full, then the line settings.
void midiLine(const ResultSet &set, unsigned index, const DetailSpan &span, const Settings &s, unsigned n, Writer &w) {
    using M = MidiDecoder;
    const auto &e = set.event(index);
    if (n) {
        w.add("31250 bd 8N1%s MIDI CH%u", s.uart.inverted ? " inv" : "", set.channel + 1u);
        if (e.kind == MidiMessage && M::runningStatus(e)) w.add("  running status");
        return;
    }
    if (e.kind == MidiFragment) {
        w.add(e.flags & Ambiguous ? "waiting for one idle character" : "data bytes with no status known");
        return;
    }
    const uint8_t st = M::status(e);
    if (e.kind == MidiSysex) {
        const bool continued = e.flags & DecodeEvent::Continued;
        const bool eox = M::eox(set.event(span.last));
        const unsigned end = span.count - unsigned(eox && span.count);
        const int id = !continued && end > 1 ? int(element(set, e, 1)) : -1;
        w.add(continued ? "SysEx segment" : "SysEx");
        if (id == 0x7E) w.add(" universal non-real-time");
        else if (id == 0x7F) w.add(" universal real-time");
        else if (id == 0x7D) w.add(" non-commercial");
        else if (id == 0 && end >= 4) w.add(" ID 00 %02X %02X", element(set, e, 2), element(set, e, 3));
        else if (id > 0) w.add(" ID %02X", unsigned(id));
        w.add("  %u bytes", span.count);
        if (span.flags & DecodeEvent::Cut) w.add("  cut");
        else if (!eox && (span.flags & Note)) w.add("  no EOX");
        return;
    }
    const char *name = M::statusName(st);
    const int a = M::data(set, e, 0), b = M::data(set, e, 1);
    if (!M::channelMessage(e)) {
        w.add("%s", name ? name : "?");
        if (st == 0xF4 || st == 0xF5 || st == 0xF9 || st == 0xFD) w.add(" %02X", unsigned(st));
        if (st == 0xF1 && a >= 0) w.add("  piece %u value %X", unsigned(a) >> 4 & 7u, unsigned(a) & 15u);
        else if (st == 0xF2 && b >= 0) w.add("  %u sixteenths", unsigned(a) | unsigned(b) << 7);
        else if (st == 0xF3 && a >= 0) w.add("  song %u", unsigned(a));
        return;
    }
    w.add("ch%u ", M::channel(e));
    char note[8];
    switch (st & 0xF0u) {
    case 0x80: case 0x90: case 0xA0:
        if (a >= 0) { M::noteName(unsigned(a), note, sizeof note); w.add("%s %s (%u)", midiNoteOff(set, e) ? "Note Off (On 0)" : name, note, unsigned(a)); }
        else w.add("%s", name);
        if (b >= 0) w.add(" %s %u", (st & 0xF0u) == 0xA0 ? "pressure" : "vel", unsigned(b));
        return;
    case 0xB0:
        w.add("CC");
        if (a >= 0) {
            w.add(" %d", a);
            if (const char *c = M::controllerName(unsigned(a))) w.add(" %s", c);
        }
        if (b >= 0) w.add(" = %u", unsigned(b));
        return;
    case 0xC0: w.add("Program"); if (a >= 0) w.add(" %d (%d)", a, a + 1); return;
    case 0xD0: w.add("Channel Pressure"); if (a >= 0) w.add(" %d", a); return;
    default:
        if (b >= 0) w.add("Pitch Bend %+d", int(unsigned(a) | unsigned(b) << 7) - 8192);
        else w.add("Pitch Bend");
        return;
    }
}
// An ISO CAN FD frame's mark before its data: FD (no BRS) / FB (BRS), 'e' when ESI is recessive.
const char *fdMark(const CanFdView &v) { return v.brs ? (v.esi ? "FBe" : "FB") : (v.esi ? "FDe" : "FD"); }
void canId(const CanFdView &v, char *id, unsigned idSize) { std::snprintf(id, idSize, v.extended ? "%08X" : "%03X", unsigned(v.id)); }
// An Extended DShot Telemetry reply's label: the type and its value. Voltage is in 0.25 V steps and the
// nano printf has no %f, so it is shown as whole.hundredths. The caller has already checked extended().
void dshotEdtLabel(const DecodeEvent &e, char *out, unsigned cap) {
    const unsigned val = DshotDecoder::edtValue(e);
    switch (DshotDecoder::edtType(e)) {
    case DshotDecoder::EdtTemperature: std::snprintf(out, cap, "%u C", val); return;
    case DshotDecoder::EdtVoltage: { const unsigned q = val * 25u; std::snprintf(out, cap, "%u.%02u V", q / 100u, q % 100u); return; }
    case DshotDecoder::EdtCurrent: std::snprintf(out, cap, "%u A", val); return;
    case DshotDecoder::EdtDebug1: std::snprintf(out, cap, "dbg1 %02X", val); return;
    case DshotDecoder::EdtDebug2: std::snprintf(out, cap, "dbg2 %02X", val); return;
    case DshotDecoder::EdtStress: std::snprintf(out, cap, "stress %u", val); return;
    default: std::snprintf(out, cap, "status %02X", val); return; // EdtStatus (0xE).
    }
}
const char *swdAck(const DecodeEvent &e) {
    if (!SwdDecoder::hasAck(e)) return "--";
    switch (SwdDecoder::ack(e)) {
    case SwdDecoder::AckOk: return "OK";
    case SwdDecoder::AckWait: return "WAIT";
    case SwdDecoder::AckFault: return "FAULT";
    case SwdDecoder::AckProtocol: return "NO ACK";
    default: return "INVALID";
    }
}
void swdData(const ResultSet &set, const DecodeEvent &e, Writer &w) {
    w.add("%c %s", SwdDecoder::read(e) ? 'R' : 'W', swdAck(e));
    if (payload(e) && e.count == 2)
        w.add(" %04X%04X", element(set, e, 1), element(set, e, 0));
    else if (e.flags & DecodeEvent::Cut)
        w.add(" %ub", SwdDecoder::bits(e));
}
bool cjtag(uint8_t kind) { return kind == CjtagScan || kind == CjtagLink; }
// A cJTAG scan's TDI (the low byte of each element) or TDO (the high byte) as one hex number, the last
// shifted bit first (JTAG shifts LSB first); '~' when the line is too short. "..." first when the row
// holds only part of the scan: a segment of a long one, or one the pool cut short.
void cjtagValue(const ResultSet &set, const DecodeEvent &e, bool tdo, Writer &w) {
    if (!payload(e)) { w.add("-"); return; }
    const unsigned stored = 8u * e.count;
    const bool part = (e.flags & DecodeEvent::Continued) || CjtagDecoder::bits(e) > stored;
    const unsigned n = (e.flags & DecodeEvent::Continued) ? stored : std::min(CjtagDecoder::bits(e), stored);
    if (part) w.add("...");
    for (unsigned d = (n + 3) / 4; d-- > 0;) {
        const unsigned p = 4 * d;
        unsigned nibble = ((element(set, e, p / 8) >> (tdo ? 8 : 0)) >> (p % 8)) & 15u;
        if (p + 4 > n) nibble &= (1u << (n - p)) - 1u;
        if (w.used + 1 + (d ? 1 : 0) > w.width) { w.add("~"); return; }
        w.add("%X", nibble);
    }
}
const char *cjtagType(const DecodeEvent &e) {
    static constexpr const char *types[] = {"TAP", "IR", "DR", "ZBS", "LOCK", "CMD"};
    const unsigned t = CjtagDecoder::type(e);
    return t < sizeof types / sizeof *types ? types[t] : "?";
}
// A TAP.7 command part: "op 3 STFMT", "STFMT 9 OScan1", "op 7 arg 0".
void cjtagCommand(const DecodeEvent &e, Writer &w) {
    const unsigned value = CjtagDecoder::bits(e);
    if (CjtagDecoder::part(e) == 1) { w.add(value == CjtagDecoder::StoreFormat ? "op %u STFMT" : "op %u", value); return; }
    if (CjtagDecoder::opcode(e) != CjtagDecoder::StoreFormat) { w.add("op %u arg %u", CjtagDecoder::opcode(e), value); return; }
    const char *name = CjtagDecoder::formatName(value);
    if (name) w.add("STFMT %u %s", value, name); else w.add("STFMT %u", value);
}
void cjtagRegion(const DecodeEvent &e, Writer &w) {
    const unsigned long clocks = CjtagDecoder::clocks(e);
    switch (CjtagDecoder::reason(e)) {
    case CjtagDecoder::BeforeEscape: w.add("no escape %luclk", clocks); return;
    case CjtagDecoder::Offline: w.add("offline %luclk", clocks); return;
    case CjtagDecoder::UnknownActivation: w.add("not decoded %luclk", clocks); return;
    case CjtagDecoder::Unsynced: w.add("TAP sync %luclk", clocks); return;
    default:
        if (const char *name = CjtagDecoder::formatName(CjtagDecoder::format(e))) w.add("%s not decoded", name);
        else w.add("format %u not dec.", CjtagDecoder::format(e));
        return;
    }
}
void cjtagDescribe(const ResultSet &set, const DecodeEvent &e, char *id, unsigned idSize, Writer &w) {
    if (e.kind == CjtagScan) {
        std::snprintf(id, idSize, "%s", cjtagType(e));
        switch (CjtagDecoder::type(e)) {
        case CjtagDecoder::Ir: case CjtagDecoder::Dr:
            w.add("%ub ", CjtagDecoder::bits(e));
            if (!CjtagDecoder::values(e)) {
                w.add("%s>%s", CjtagDecoder::stateName(CjtagDecoder::startState(e)), CjtagDecoder::stateName(CjtagDecoder::endState(e)));
                return;
            }
            cjtagValue(set, e, false, w);
            if (w.add("/")) cjtagValue(set, e, true, w);
            return;
        case CjtagDecoder::Zbs: w.add("level %u", CjtagDecoder::level(e)); return;
        case CjtagDecoder::Lock: w.add("level %u %ub", CjtagDecoder::level(e), CjtagDecoder::bits(e)); return;
        case CjtagDecoder::Command: cjtagCommand(e, w); return;
        default:
            w.add("%s>%s", CjtagDecoder::stateName(CjtagDecoder::startState(e)), CjtagDecoder::stateName(CjtagDecoder::endState(e)));
            return;
        }
    }
    switch (CjtagDecoder::link(e)) {
    case CjtagDecoder::Escape:
        std::snprintf(id, idSize, "ESC");
        w.add("%s %u", CjtagDecoder::escapeName(CjtagDecoder::escapeClass(e)), CjtagDecoder::edges(e));
        return;
    case CjtagDecoder::Activation: {
        std::snprintf(id, idSize, "OAC");
        const unsigned bits = CjtagDecoder::activationBits(e);
        if (bits < 8) { w.add("%u bits", bits); return; }
        w.add("%X EC %X", CjtagDecoder::oac(e), CjtagDecoder::ec(e));
        const unsigned whole = CjtagDecoder::longForm(e) ? CjtagDecoder::LongActivationBits : CjtagDecoder::ShortActivationBits;
        if (bits == whole) w.add(" CP %X", CjtagDecoder::cp(e));
        else w.add(" %u/%ub", bits, whole);
        return;
    }
    case CjtagDecoder::Format: {
        std::snprintf(id, idSize, "FMT");
        const char *name = CjtagDecoder::formatName(CjtagDecoder::format(e));
        if (name) w.add("%s", name); else w.add("format %u", CjtagDecoder::format(e));
        return;
    }
    default: cjtagRegion(e, w); return;
    }
}
// I3C: what a message is, for Detail's first line.
const char *i3cTypeName(const DecodeEvent &e) {
    static constexpr const char *names[] = {"I3C private", "I3C CCC", "I3C CCC target", "I3C DAA round", "I3C IBI",
                                            "I3C Hot-Join", "I2C on I3C bus"};
    static_assert(sizeof names / sizeof *names == I3cDecoder::TypeCount, "a name per type");
    const unsigned t = I3cDecoder::type(e);
    return t < I3cDecoder::TypeCount ? names[t] : "I3C message";
}
// The CCC of an I3C message (its own, or the direct CCC a target segment answers), by name or code.
void i3cCcc(const DecodeEvent &e, Writer &w) {
    const unsigned c = I3cDecoder::ccc(e);
    if (const char *name = I3cDecoder::cccName(c)) w.add("%s", name); else w.add("CCC%02X", c);
}
// The assigned address byte of a whole DAA round (element 8), or -1.
int i3cAssigned(const ResultSet &set, const DecodeEvent &e) {
    return payload(e) && e.count >= 9 && !(e.flags & DecodeEvent::Continued) ? int(element(set, e, 8)) : -1;
}
void i3cDescribe(const ResultSet &set, const DecodeEvent &e, char *id, unsigned idSize, Writer &w) {
    const unsigned type = I3cDecoder::type(e);
    const bool cont = e.flags & DecodeEvent::Continued;
    if (!(e.aux & I3cDecoder::AuxAddressDone)) std::snprintf(id, idSize, "--"); // Cut or broken before its ACK bit.
    else if (type == I3cDecoder::Daa) std::snprintf(id, idSize, "DAA");
    else if (type == I3cDecoder::Ccc) std::snprintf(id, idSize, "%02X", I3cDecoder::address(e));
    else std::snprintf(id, idSize, "%02X%c", I3cDecoder::address(e), I3cDecoder::read(e) ? 'R' : 'W');
    switch (type) {
    case I3cDecoder::Ccc:
        if (cont) break;
        if (!I3cDecoder::hasCcc(e)) { w.add("header"); return; }
        i3cCcc(e, w);
        if (e.count > 1) w.add(" ");
        elements(set, e, w, 1);
        return;
    case I3cDecoder::CccTarget: if (!cont) { i3cCcc(e, w); if (e.count) w.add(" "); } break;
    case I3cDecoder::Daa: {
        if (cont) break;
        if (e.aux & I3cDecoder::AuxAddressNack) { w.add("end"); return; }
        const int a = i3cAssigned(set, e);
        if (a < 0) { w.add("%u/73 bits", I3cDecoder::daaBits(e)); return; }
        w.add("%02X PID ", unsigned(a) >> 1);
        for (unsigned i = 0; i < 6; ++i) w.add("%02X", element(set, e, i));
        return;
    }
    case I3cDecoder::Ibi: if (!cont) w.add(e.count ? "IBI " : "IBI"); break;
    case I3cDecoder::HotJoin: w.add("Hot-Join"); return;
    case I3cDecoder::Legacy: if (!cont) w.add(e.count ? "I2C " : "I2C"); break;
    default: break;
    }
    elements(set, e, w);
}
// ID and DATA of event `index`, by its protocol and kind. CAN frames are read through CanFdView (the one
// reader of Classical and FD frames the table, Detail and the CSV share); one it refuses shows "bad".
void describe(const ResultSet &set, unsigned index, char *id, unsigned idSize, char *data, unsigned dataWidth, bool ascii = false) {
    const auto &e = set.event(index);
    std::snprintf(id, idSize, "--");
    Writer w(data, dataWidth);
    if (e.flags & DecodeEvent::Continued) w.add("+");
    if (cjtag(e.kind)) { cjtagDescribe(set, e, id, idSize, w); return; }
    if (midi(e.kind) && e.kind != MidiFragment) { midiDescribe(set, e, id, idSize, w); return; }
    switch (e.kind) {
    case UartBreak: case DmxBreak: case Sdi12Break: w.add("BREAK"); return;
    case UartFragment: case I2cFragment: case LinFragment: case CanFragment: case DmxFragment: case OneWireFragment: case ModbusFragment: case Ws2812Fragment: case IrFragment: case MdioFragment: case MavlinkFragment: case SbusFragment: case CrsfFragment: case DshotFragment: case Sdi12Fragment: case I3cFragment: case MidiFragment:
        w.add("fragment");
        return;
    case Dcf77Fragment:
        w.add("fragment (%ub)", Dcf77Decoder::bits(e));
        return;
    case Dcf77Frame: {
        const bool hm = Dcf77Decoder::hasHour(e) && Dcf77Decoder::hasMinute(e);
        if (hm) std::snprintf(id, idSize, "%02u%02u", Dcf77Decoder::hour(e), Dcf77Decoder::minute(e));
        else std::snprintf(id, idSize, "DCF");
        if (Dcf77Decoder::hasDate(e) && hm) {
            w.add("20%02u-%02u-%02u %02u:%02u %s", Dcf77Decoder::year(e), Dcf77Decoder::month(e),
                  Dcf77Decoder::day(e), Dcf77Decoder::hour(e), Dcf77Decoder::minute(e),
                  Dcf77Decoder::dowName(Dcf77Decoder::dow(e)));
        } else if (hm) {
            w.add("%02u:%02u (%u/59b)", Dcf77Decoder::hour(e), Dcf77Decoder::minute(e), Dcf77Decoder::bits(e));
        } else {
            w.add("%u/59 bits", Dcf77Decoder::bits(e));
        }
        return;
    }
    case OneWireTransaction: // The ROM command, then the bytes after it.
        if (OneWireDecoder::hasCommand(e)) std::snprintf(id, idSize, "%02X", OneWireDecoder::command(e));
        break;
    case ModbusFrame: std::snprintf(id, idSize, "%02X", ModbusDecoder::address(e)); break; // The address, then the PDU.
    case MavlinkFrame: { // The message name (or its ID), then the payload bytes.
        const uint32_t msg = MavlinkDecoder::messageId(e);
        std::snprintf(id, idSize, "%lu", static_cast<unsigned long>(msg));
        const char *name = MavlinkDecoder::messageName(msg);
        if (name) w.add(payload(e) ? "%s " : "%s", name);
        else if (payload(e)) w.add("msg%lu ", static_cast<unsigned long>(msg));
        break;
    }
    case SbusFrame: { // The first four channels in decimal, then failsafe / frame-lost markers.
        for (unsigned c = 0; c < 4 && c < e.count; ++c) w.add(c ? " %u" : "%u", element(set, e, c));
        if (SbusDecoder::failsafe(e)) w.add(" FS");
        else if (SbusDecoder::frameLost(e)) w.add(" LOST");
        return;
    }
    case CrsfFrame: { // The type name (or number), then the payload; RC channels decode to channel values.
        const unsigned t = CrsfDecoder::type(e);
        std::snprintf(id, idSize, "%02X", t);
        const char *name = CrsfDecoder::typeName(t);
        if (t == CrsfDecoder::TypeRcChannels && e.count >= 22) {
            uint8_t raw[22];
            for (unsigned i = 0; i < 22; ++i) raw[i] = uint8_t(element(set, e, i));
            uint16_t ch[16];
            SbusDecoder::unpack(raw, ch);
            if (name) w.add("%s ", name);
            for (unsigned c = 0; c < 4; ++c) w.add(c ? " %u" : "%u", ch[c]);
            return;
        }
        if (name) w.add(payload(e) ? "%s " : "%s", name);
        else if (payload(e)) w.add("t%02X ", t);
        break;
    }
    case DshotFrame: { // The throttle (disarm/command/percent) and a telemetry-request marker.
        const unsigned thr = DshotDecoder::throttle(e);
        std::snprintf(id, idSize, "%u", thr);
        if (thr == 0) w.add("disarm");
        else if (thr < 48) w.add("cmd %u", thr);
        else w.add("%u (%u%%)", thr, (thr - 48) * 100u / 1999u);
        if (DshotDecoder::telemetry(e)) w.add(" TLM");
        return;
    }
    case DshotTelemetry: { // The decoded eRPM, an EDT quantity, or a stopped / undecodable reply.
        if (e.flags & CheckFailed) { w.add("bad reply"); return; }
        if (DshotDecoder::stopped(e)) { std::snprintf(id, idSize, "0"); w.add("stopped"); return; }
        if (DshotDecoder::extended(e)) { // Extended DShot Telemetry: temperature / voltage / current / ...
            char lbl[20];
            dshotEdtLabel(e, lbl, sizeof lbl);
            if (DshotDecoder::edtType(e) == DshotDecoder::EdtVoltage) {
                const unsigned q = DshotDecoder::edtValue(e) * 25u;
                std::snprintf(id, idSize, "%u.%02u", q / 100u, q % 100u);
            } else std::snprintf(id, idSize, "%u", DshotDecoder::edtValue(e));
            w.add("%s", lbl);
            return;
        }
        const uint32_t p = DshotDecoder::periodMicros(e);
        const unsigned long erpm = p ? 60000000UL / p : 0;
        std::snprintf(id, idSize, "%lu", erpm);
        w.add("%lu eRPM  %lu us", erpm, static_cast<unsigned long>(p));
        return;
    }
    case Sdi12Command: case Sdi12Response: // The address, then the characters after it as text.
        std::snprintf(id, idSize, "%c", payload(e) ? char(element(set, e, 0)) : '?');
        sdi12Text(set, e, w);
        return;
    case Ws2812Pixel: std::snprintf(id, idSize, "%u", Ws2812Decoder::led(e)); break; // The LED number, then green, red, blue.
    case IrNecRepeat: w.add("repeat"); return;
    case IrRc5Frame: std::snprintf(id, idSize, "%02X", IrDecoder::address(e)); break; // Address, command.
    case IrRc6Frame: // Mode 0: the address, then address and command. Another mode: the mode, then its data.
        if (IrDecoder::rc6Mode(e)) w.add("M%u ", IrDecoder::rc6Mode(e));
        else std::snprintf(id, idSize, "%02X", IrDecoder::address(e));
        break;
    case IrNecFrame:
        if (IrDecoder::bits(e) >= 8) std::snprintf(id, idSize, "%0*X", int(IrDecoder::addressBits(e) / 4), IrDecoder::address(e));
        break;
    case MdioFrame: // The PHY, then R or W, the register and the data word.
        if (MdioDecoder::bits(e) < MdioDecoder::FrameBits) { w.add("%u of 32 bits", MdioDecoder::bits(e)); return; }
        std::snprintf(id, idSize, "%02X", MdioDecoder::phy(e));
        w.add("%c%02X ", MdioDecoder::direction(e) ? MdioDecoder::direction(e) : '?', MdioDecoder::reg(e));
        break;
    case SwdFragment: w.add("%u/8 bits", SwdDecoder::bits(e)); return;
    case I3cMessage: i3cDescribe(set, e, id, idSize, w); return;
    case I3cHdr: {
        std::snprintf(id, idSize, "HDR");
        if (const char *mode = I3cDecoder::hdrModeName(e.field)) w.add("%s not decoded", mode);
        else w.add("mode %u not decoded", unsigned(e.field));
        return;
    }
    case SwdFrame:
        std::snprintf(id, idSize, "%s%02X", SwdDecoder::apnDP(e) ? "AP" : "DP", SwdDecoder::address(e));
        swdData(set, e, w);
        return;
    case DmxPacket: std::snprintf(id, idSize, "%02X", DmxDecoder::startCode(e)); break; // The START code, then the slots.
    case I2cTransaction:
        std::snprintf(id, idSize, (e.aux & 2) ? "%03X%c" : "%02X%c", unsigned(e.field), (e.aux & 1) ? 'R' : 'W');
        break;
    case LinFrame: if (e.field) std::snprintf(id, idSize, "%02X", unsigned(e.field & 0x3F)); break;
    case CanFrame: {
        CanFdView v;
        if (!CanFdView::of(set, index, v)) { w.add("bad frame"); return; }
        canId(v, id, idSize);
        if (v.rtr) { w.add("RTR dlc %u", v.dlc); return; }
        if (v.fd) w.add(e.count ? "%s " : "%s", fdMark(v));
        break;
    }
    case CanErrorFlag: std::snprintf(id, idSize, "ERR"); w.add("error flag %lub", static_cast<unsigned long>(e.aux)); return;
    case CanOverload: std::snprintf(id, idSize, "OVL"); w.add("overload %lub", static_cast<unsigned long>(e.aux)); return;
    case PluginPacket: std::snprintf(id, idSize, "%02lX", static_cast<unsigned long>(e.field)); packetText(set, e, w); return;
    default: break;
    }
    if (e.kind == UartData && ascii) uartAsciiElements(set, e, w);
    else elements(set, e, w);
}
const char *kindName(uint8_t kind) {
    switch (kind) {
    case UartData: return "UART data"; case UartBreak: return "UART break"; case UartFragment: return "UART fragment";
    case I2cTransaction: return "I2C transaction"; case I2cFragment: return "I2C fragment";
    case SpiFrame: return "SPI frame"; case LinFrame: return "LIN frame"; case LinFragment: return "LIN fragment";
    case CanFrame: return "CAN frame"; case CanErrorFlag: return "CAN error flag"; case CanOverload: return "CAN overload";
    case CanFragment: return "CAN fragment"; case DmxPacket: return "DMX512 packet"; case DmxBreak: return "DMX512 break";
    case DmxFragment: return "DMX512 fragment";
    case OneWireTransaction: return "1-Wire transaction";
    case OneWireFragment: return "1-Wire fragment";
    case ModbusFrame: return "Modbus frame";
    case ModbusFragment: return "Modbus fragment";
    case Ws2812Pixel: return "WS2812 LED";
    case Ws2812Fragment: return "WS2812 fragment";
    case IrNecFrame: return "IR NEC frame";
    case IrNecRepeat: return "IR NEC repeat";
    case IrRc5Frame: return "IR RC-5 frame";
    case IrRc6Frame: return "IR RC-6 frame";
    case IrFragment: return "IR fragment";
    case MdioFrame: return "MDIO frame";
    case MdioFragment: return "MDIO fragment";
    case MavlinkFrame: return "MAVLink frame";
    case MavlinkFragment: return "MAVLink fragment";
    case SbusFrame: return "SBUS frame";
    case SbusFragment: return "SBUS fragment";
    case CrsfFrame: return "CRSF frame";
    case CrsfFragment: return "CRSF fragment";
    case DshotFrame: return "DShot frame";
    case DshotFragment: return "DShot fragment";
    case DshotTelemetry: return "DShot telemetry";
    case Dcf77Frame: return "DCF77 minute";
    case Dcf77Fragment: return "DCF77 fragment";
    case Sdi12Command: return "SDI-12 command";
    case Sdi12Response: return "SDI-12 response";
    case Sdi12Break: return "SDI-12 break";
    case Sdi12Fragment: return "SDI-12 fragment";
    case MidiMessage: return "MIDI message";
    case MidiRealtime: return "MIDI real-time";
    case MidiSysex: return "MIDI SysEx";
    case MidiFragment: return "MIDI fragment";
    case SwdFrame: return "SWD frame";
    case CjtagScan: return "cJTAG scan";
    case CjtagLink: return "cJTAG link";
    case SwdFragment: return "SWD fragment";
    case I3cMessage: return "I3C message";
    case I3cHdr: return "I3C HDR";
    case I3cFragment: return "I3C fragment";
    case PluginPacket: return "plugin packet";
    default: return "event";
    }
}
double seconds(const ResultSet &set, int64_t points) { return double(points) / set.samplesPerSecond.value(); }
const char *romCommandName(unsigned command) { // The ROM commands of the DS18B20 datasheet.
    switch (command) {
    case 0x33: return "Read ROM"; case 0x55: return "Match ROM"; case 0xCC: return "Skip ROM";
    case 0xF0: return "Search ROM"; case 0xEC: return "Alarm Search"; default: return "";
    }
}
// The public function codes of the MODBUS Application Protocol Specification (section 6).
const char *modbusFunction(unsigned code) {
    switch (code) {
    case 0x01: return "Read Coils"; case 0x02: return "Read Discrete Inputs"; case 0x03: return "Read Holding Registers";
    case 0x04: return "Read Input Registers"; case 0x05: return "Write Single Coil"; case 0x06: return "Write Single Register";
    case 0x07: return "Read Exception Status"; case 0x08: return "Diagnostics"; case 0x0B: return "Get Comm Event Counter";
    case 0x0C: return "Get Comm Event Log"; case 0x0F: return "Write Multiple Coils"; case 0x10: return "Write Multiple Registers";
    case 0x11: return "Report Slave ID"; case 0x14: return "Read File Record"; case 0x15: return "Write File Record";
    case 0x16: return "Mask Write Register"; case 0x17: return "Read/Write Registers"; case 0x18: return "Read FIFO Queue";
    default: return "";
    }
}
// SMBus 3.2 section 6.5: the SMBus message a transaction is, told by its shape (a write ending in Sr is the
// command of the read after it), then its PEC. Words are sent low byte first.
void smbusLine(const ResultSet &set, unsigned index, const DetailSpan &span, Writer &w) {
    const auto &e = set.event(index);
    if (e.aux & I2cDecoder::AuxAddressNack) { w.add("no device answers"); return; }
    // STOP, repeated START and PEC are recorded only when the final segment closes.
    const auto &tail = set.event(span.last);
    const bool read = e.aux & I2cDecoder::AuxRead, pec = I2cDecoder::hasPec(tail) && payload(tail);
    const unsigned n = payload(e) ? span.count - unsigned(pec) : 0u;
    const auto b = [&](unsigned i) { return detailElement(set, index, span.last, i); };
    // The message's name, then its command, a value of `digits` hex digits and a byte count where it has them.
    const char *name = nullptr;
    int cmd = -1;
    unsigned value = 0, digits = 0, bytes = 0;
    const auto word = [&](unsigned i) { value = b(i) | b(i + 1) << 8; digits = 4; };
    if (e.flags & DecodeEvent::Continued) { name = "Continuation"; bytes = n; }
    else if (!(tail.aux & (I2cDecoder::AuxEndedSr | I2cDecoder::AuxEndedStop)) || (span.flags & (Framing | DecodeEvent::Cut))) {
        name = "Incomplete"; bytes = n;
    }
    else if (e.field == 0x0C && read && n >= 1) { name = "Alert Response from"; value = b(0) >> 1; digits = 2; }
    else if (I2cDecoder::hostNotify(e)) { name = "Host Notify from"; value = b(0) >> 1; digits = 2; }
    else if (!read) {
        const bool sr = tail.aux & I2cDecoder::AuxEndedSr;
        if (n) cmd = int(b(0));
        if (n == 0) name = sr ? "Read setup" : "Quick Command (write)";
        else if (sr) { name = "Read setup"; bytes = n - 1; }
        else if (n == 1) { name = "Send Byte"; cmd = -1; value = b(0); digits = 2; }
        else if (n == 2) { name = "Write Byte"; value = b(1); digits = 2; }
        else if (n == 3) { name = "Write Word"; word(1); }
        else { name = b(1) == n - 2 ? "Block Write" : "Write"; bytes = b(1) == n - 2 ? n - 2 : n - 1; }
    } else if (!(e.aux & I2cDecoder::AuxBeganSr)) {
        if (n == 0) name = "Quick Command (read)";
        else if (n == 1) { name = "Receive Byte"; value = b(0); digits = 2; }
        else { name = "Receive"; bytes = n; }
    } else {
        const unsigned j = index ? groupStart(set, index - 1) : 0;
        const DecodeEvent *c = index ? &set.event(j) : nullptr;
        if (c && (c->kind != I2cTransaction || (c->aux & I2cDecoder::AuxRead) || !(set.event(index - 1).aux & I2cDecoder::AuxEndedSr) ||
                  c->field != e.field || !payload(*c)))
            c = nullptr;
        const unsigned written = c ? detailSpan(set, j).count - 1u : 0u;
        if (c) cmd = int(element(set, *c, 0));
        if (!c) { name = "Read after Sr"; bytes = n; }
        else if (written == 0 && n == 1) { name = "Read Byte"; value = b(0); digits = 2; }
        else if (written == 0 && n == 2) { name = "Read Word"; word(0); }
        else if (written == 0 && n >= 1 && b(0) == n - 1) { name = "Block Read"; bytes = n - 1; }
        else if (written == 0) { name = "Read"; bytes = n; }
        else if (written == 2 && n == 2) { name = "Process Call"; word(0); }
        else if (written >= 2 && n >= 2 && element(set, *c, 1) == written - 1 && b(0) == n - 1) {
            name = "Block Process Call"; bytes = n - 1;
        } else { name = "Read after Sr"; bytes = n; }
    }
    w.add("%s", name);
    if (cmd >= 0) w.add(" cmd %02X", unsigned(cmd));
    if (digits) w.add(" %0*X", int(digits), value);
    if (bytes) w.add(" %u B", bytes);
    if (pec) w.add((span.flags & CheckFailed) ? "  PEC %02X bad" : "  PEC %02X ok", b(span.count - 1));
    else if (span.flags & NotChecked) w.add("  PEC n/c");
}
// Detail: the lines of an event's own protocol fields (two, SMBus transactions and plugin packets three, CAN frames more),
// then its thresholds.
unsigned protocolLines(const ResultSet &set, unsigned index) {
    const auto &e = set.event(index);
    if (smbus(set, e) || cjtag(e.kind) || e.kind == PluginPacket) return 3;
    if (e.kind != CanFrame) return 2;
    return (e.field & canfd::Fdf) ? 6 : 3;
}
void rateAt(uint32_t bitrate, uint16_t permille, char *out, unsigned capacity) { // "500kbit/s@75.0%"
    char rate[16];
    TableText::quantity(bitrate, "bit/s", rate, sizeof rate);
    std::snprintf(out, capacity, "%s@%u.%u%%", rate, permille / 10u, permille % 10u);
}
const char *stopName(canfd::Stop stop) {
    static constexpr const char *names[] = {"EOF ok", "arbitration", "control", "data", "stuff count", "CRC",
                                            "CRC delimiter", "ACK slot", "ACK delimiter", "EOF", "data clock"};
    static_assert(sizeof names / sizeof *names == unsigned(canfd::Stop::Count), "a name per stop");
    return unsigned(stop) < unsigned(canfd::Stop::Count) ? names[unsigned(stop)] : "?";
}
// A CAN frame's fields, all from CanFdView: format and ID, FD control bits, both rates, the CRC whole
// (CanFdView::hexDigits: 4, 5 or 6 digits), the FD stuff count and where the frame's reception stopped.
void canLine(const ResultSet &set, unsigned index, const Settings &s, unsigned n, Writer &w) {
    CanFdView v;
    if (!CanFdView::of(set, index, v)) { if (!n) w.add("descriptor refused: not shown"); return; }
    char a[24], b[24];
    if (!v.fd) n = n == 0 ? 0 : n == 1 ? 2 : 3; // Classical: ID, rate, CRC.
    switch (n) {
    case 0:
        w.add("%sID 0x%X %s %s DLC ", v.fd ? "FD " : "", unsigned(v.id), v.extended ? "ext" : "std",
              v.fd ? "data" : v.rtr ? "remote" : "data");
        if (v.dlcKnown) w.add("%u = %uB", v.dlc, v.length); else w.add("?");
        return;
    case 1:
        w.add("BRS %u ESI %u RRS %c res %c%s", v.brs, v.esi, v.rrsRecessive ? 'r' : 'd', v.resRecessive ? 'r' : 'd',
              v.dataPhase ? " data phase" : "");
        return;
    case 2:
        rateAt(s.can.bitrate, s.can.samplePointPermille, a, sizeof a);
        if (v.fd && v.brs) { rateAt(s.can.dataBitrate, s.can.dataSamplePointPermille, b, sizeof b); w.add("nom %s data %s", a, b); }
        else w.add("nom %s%s", a, v.fd ? " (no BRS)" : "");
        return;
    case 3:
        if (v.crcBits) {
            const int digits = int(CanFdView::hexDigits(v.crcBits));
            w.add("CRC%u rx %0*lX calc %0*lX", v.crcBits, digits, static_cast<unsigned long>(v.crcReceived), digits,
                  static_cast<unsigned long>(v.crcCalculated));
        } else w.add("CRC not received");
        w.add(" ACK %s", (set.event(index).flags & NoAck) ? "missing" : "ok");
        return;
    case 4:
        if (!v.sbcReceived) { w.add("SBC not received"); return; }
        w.add("SBC %u%u%u P%u = %u own %u %s", v.sbcRaw >> 3 & 1u, v.sbcRaw >> 2 & 1u, v.sbcRaw >> 1 & 1u, v.sbcRaw & 1u,
              v.sbcValue, v.sbcCalculated, !v.sbcParityOk ? "parity" : v.sbcValue != v.sbcCalculated ? "mismatch" : "ok");
        return;
    default:
        w.add("stop %s  CRC del %ub ACK %ub", stopName(v.stop), v.crcDelimiter2 ? 2u : 1u, v.ack2 ? 2u : 1u);
        return;
    }
}
// Detail: the levels this record was decoded with (ResultSet, never the settings now), a line each:
// threshold and the hysteresis used, Auto with its percentage (each line its own swing).
unsigned levelLines(const ResultSet &set) {
    if (set.protocol() == Protocol::Plugin) return 0; // It reads the samples: no threshold of ours.
    const unsigned n = set.difference ? 1u : unsigned(set.lines & 1) + unsigned(set.lines >> 1 & 1);
    return n ? n : 1;
}
void levelLine(const ResultSet &set, unsigned n, Writer &w) {
    if (!set.levelsKnown) { w.add("levels: not measured"); return; }
    unsigned c = 0;
    if (!set.difference) for (unsigned k = 0; c < 2; ++c) if ((set.lines >> c & 1) && k++ == n) break;
    char a[24], b[24];
    const char *unit = scope::ProbeAttenuation::unit(set.probeKind[c & 1]); // The difference: CH1's.
    TableText::millivolts(set.thresholdMv[c & 1], a, sizeof a, unit);
    TableText::millivolts(set.hysteresisMv[c & 1], b, sizeof b, unit);
    if (set.difference) w.add("%s thr %s hyst %s", set.protocol() == Protocol::Can ? "CANH-CANL" : "CH1-CH2", a, b);
    else w.add("CH%u thr %s hyst %s", (c & 1) + 1, a, b);
    // RS-232: the band may be its floor (Protocols::autoHysteresisFloorMv), wider than the swing's share.
    const uint32_t floor = Protocols::autoHysteresisFloorMv(set.protocol(), set.thresholdMv[c & 1]);
    if (set.hysteresisAuto) {
        if (floor && set.hysteresisMv[c & 1] == floor) w.add(" auto min");
        else w.add(" auto%u%%", Protocols::AutoHysteresisPercent);
    }
}
// Detail: the result's quality in full (the info line may cap or drop the counts): EVT> (lost
// descriptors + dropped units), OVR, CLIP points, Fs LOW seen, glitches.
void qualityLine(const ResultSet &set, Writer &w) {
    w.add("result");
    const unsigned before = w.used;
    if (set.lost() + set.dropped) w.add(" EVT>%lu", static_cast<unsigned long>(set.lost() + set.dropped));
    if (set.overflows) w.add(" OVR%lu", static_cast<unsigned long>(set.overflows));
    if (set.clipped) w.add(" CLIP%lu", static_cast<unsigned long>(set.clipped));
    if (set.flagsSeen & FsLow) w.add(" FsLOW");
    if (set.glitches) w.add(" glitch%lu", static_cast<unsigned long>(set.glitches));
    if (w.used == before) w.add(" quality ok");
}
// SDI-12: what the message is (the command, what a reply answers), then the CRC and the line.
void sdi12Line(const ResultSet &set, unsigned index, const Settings &s, unsigned n, Writer &w) {
    const auto &e = set.event(index);
    if (n == 0) {
        if (e.kind == Sdi12Fragment) { w.add("before the line was idle a whole character"); return; }
        if (e.kind == Sdi12Break) {
            char a[24] = "?";
            if (set.samplesPerSecond.valid()) TableText::quantity(seconds(set, int64_t(e.last) - int64_t(e.first)), "s", a, sizeof a);
            w.add("break %s%s%s", (e.flags & DecodeEvent::Open) ? ">=" : "", a, (e.flags & SyncError) ? " (< 12 ms)" : "");
            return;
        }
        const char a = Sdi12Decoder::address(e), c = Sdi12Decoder::command(e), m = Sdi12Decoder::modifier(e);
        const char *name = a == '?' && !c ? "address query" : Sdi12Decoder::commandName(c, m);
        if (e.kind == Sdi12Command) {
            w.add("addr %c  %s", a ? a : '?', name ? name : "command");
            if (m) w.add(" (%c%c)", c, m); else if (c) w.add(" (%c)", c);
            return;
        }
        w.add("addr %c ", a ? a : '?');
        if (!Sdi12Decoder::commandKnown(e) && e.count == 1) { w.add("service request"); return; } // a<CR><LF>.
        if (!Sdi12Decoder::commandKnown(e)) { w.add("reply (command not in record)"); return; }
        // aM!, aC!, aV!, aH: atttn (M, V), atttnn (C), atttnnn (H, v1.4 M with more values): seconds, count.
        bool digits = (c == 'M' || c == 'C' || c == 'V' || c == 'H') && e.count >= 5 && e.count <= 7;
        for (unsigned i = 1; digits && i < e.count; ++i) digits = element(set, e, i) >= '0' && element(set, e, i) <= '9';
        if (digits) {
            unsigned t = 0, v = 0;
            for (unsigned i = 1; i < 4; ++i) t = t * 10 + (element(set, e, i) - '0');
            for (unsigned i = 4; i < e.count; ++i) v = v * 10 + (element(set, e, i) - '0');
            w.add("ready in %u s, %u values", t, v);
            return;
        }
        if (m) w.add("reply to %c%c", c, m); else if (c) w.add("reply to %c", c); else w.add("reply");
        return;
    }
    uint16_t rx = 0, calc = 0;
    char r[4] = {}, k[4] = {};
    if (e.kind == Sdi12Response && Sdi12Decoder::crcValues(set, e, rx, calc) && Sdi12Decoder::hasCrc(e)) {
        Sdi12Decoder::encodeCrc(rx, r); Sdi12Decoder::encodeCrc(calc, k);
        if (rx == calc) w.add("CRC %s ok  ", r); else w.add("CRC rx %s calc %s  ", r, k);
    } else if (e.flags & NotChecked) w.add("CRC n/c  ");
    w.add("1200 7E1%s DATA CH%u", s.sdi12Normal ? "" : " inv", set.channel + 1u);
}
// Detail of a cJTAG event: what it is, then the scan's TDI and TDO (or what the link did), then the lines.
void cjtagLine(const ResultSet &set, const DecodeEvent &e, unsigned n, Writer &w) {
    const unsigned clock = set.channel + 1u, data = (set.channel ^ 1u) + 1u;
    if (n == 2) {
        if (e.kind == CjtagScan && CjtagDecoder::values(e) && payload(e)) { w.add("TDO "); cjtagValue(set, e, true, w); }
        else w.add("TCKC CH%u TMSC CH%u", clock, data);
        return;
    }
    if (e.kind == CjtagScan) {
        if (n == 0) {
            w.add("%s %s>%s", cjtagType(e), CjtagDecoder::stateName(CjtagDecoder::startState(e)),
                  CjtagDecoder::stateName(CjtagDecoder::endState(e)));
            switch (CjtagDecoder::type(e)) {
            case CjtagDecoder::Ir: case CjtagDecoder::Dr: w.add("  %u bits", CjtagDecoder::bits(e)); break;
            case CjtagDecoder::Zbs: w.add("  control level %u", CjtagDecoder::level(e)); break;
            case CjtagDecoder::Lock: w.add("  locks level %u", CjtagDecoder::level(e)); break;
            case CjtagDecoder::Command:
                w.add("  part %u  ", CjtagDecoder::part(e));
                cjtagCommand(e, w);
                break;
            default: break;
            }
            return;
        }
        if (!CjtagDecoder::values(e)) { w.add("JScan0: TDI and TDO not on TMSC"); return; }
        if (!payload(e)) { w.add("OScan1: no bits shifted"); return; }
        w.add("TDI ");
        cjtagValue(set, e, false, w);
        return;
    }
    switch (CjtagDecoder::link(e)) {
    case CjtagDecoder::Escape:
        if (n == 0) w.add("escape: %s", CjtagDecoder::escapeName(CjtagDecoder::escapeClass(e)));
        else w.add("%u TMSC edges while TCKC high", CjtagDecoder::edges(e));
        return;
    case CjtagDecoder::Activation: {
        const unsigned bits = CjtagDecoder::activationBits(e);
        if (n == 0) {
            w.add("OAC %X EC %X CP %X  %u bits", CjtagDecoder::oac(e), CjtagDecoder::ec(e), CjtagDecoder::cp(e), bits);
            return;
        }
        if (e.flags & DecodeEvent::Cut) w.add("activation packet cut short");
        else if (CjtagDecoder::longForm(e)) w.add("long form, registers %06lX", static_cast<unsigned long>(CjtagDecoder::registers(e)));
        else if (CjtagDecoder::oac(e) == CjtagDecoder::OacOscan1 && CjtagDecoder::ec(e) == CjtagDecoder::EcOscan1) w.add("OScan1 from here");
        else w.add("code not decoded");
        return;
    }
    case CjtagDecoder::Format:
        if (n == 0) w.add("STFMT check packet");
        else w.add("scan format %u from here", CjtagDecoder::format(e));
        return;
    default:
        if (n == 1) { w.add("%lu TCKC clocks", static_cast<unsigned long>(CjtagDecoder::clocks(e))); return; }
        switch (CjtagDecoder::reason(e)) {
        case CjtagDecoder::BeforeEscape: w.add("before a reset or selection escape"); return;
        case CjtagDecoder::Offline: w.add("offline after a deselection escape"); return;
        case CjtagDecoder::UnknownActivation: w.add("after an activation not decoded"); return;
        case CjtagDecoder::Unsynced: w.add("TAP state unknown: until 5 TMS 1"); return;
        default: w.add("scan format %u not decoded", CjtagDecoder::format(e)); return;
        }
    }
}
// I3C: what the message is and its address, then how its bits and its end were read.
void i3cLine(const ResultSet &set, const DecodeEvent &e, const Settings &s, unsigned n, Writer &w) {
    if (e.kind == I3cFragment) {
        if (!n) w.add((e.flags & DecodeEvent::Cut) ? "before the first START" : "clocks without a START");
        else w.add("SDA CH%u", s.i2c.sdaChannel + 1u);
        return;
    }
    if (e.kind == I3cHdr) {
        const char *mode = I3cDecoder::hdrModeName(e.field);
        if (!n) w.add("HDR-%s (mode %u) not decoded", mode ? mode : "?", unsigned(e.field));
        else w.add((e.flags & DecodeEvent::Cut) ? "the record ends in HDR" : "up to the HDR exit");
        return;
    }
    const unsigned type = I3cDecoder::type(e), address = I3cDecoder::address(e);
    const bool read = I3cDecoder::read(e), nack = e.aux & I3cDecoder::AuxAddressNack;
    const char *rw = read ? "read" : "write";
    if (!(e.aux & I3cDecoder::AuxAddressDone)) { // Cut or broken before the address's ACK bit.
        if (!n) w.add("address incomplete");
        else w.add("SDA CH%u", s.i2c.sdaChannel + 1u);
        return;
    }
    if (!n) {
        switch (type) {
        case I3cDecoder::Ccc:
            if (!I3cDecoder::hasCcc(e)) { w.add("7E header alone"); return; }
            w.add("CCC %02X ", I3cDecoder::ccc(e));
            i3cCcc(e, w);
            w.add(I3cDecoder::ccc(e) < 0x80 ? " broadcast" : " direct");
            return;
        case I3cDecoder::CccTarget:
            i3cCcc(e, w);
            w.add(" to 0x%02X %s", address, rw);
            if ((I3cDecoder::ccc(e) == I3cDecoder::Setdasa || I3cDecoder::ccc(e) == I3cDecoder::Setnewda) && payload(e))
                w.add(" new 0x%02X", element(set, e, 0) >> 1);
            return;
        case I3cDecoder::Daa:
            if (nack) { w.add("ENTDAA ends: no target left"); return; }
            if (!payload(e) || e.count < 8) { w.add("ENTDAA round %u of 73 bits", I3cDecoder::daaBits(e)); return; }
            w.add("PID ");
            for (unsigned i = 0; i < 6; ++i) w.add("%02X", element(set, e, i));
            w.add(" BCR %02X DCR %02X", element(set, e, 6), element(set, e, 7));
            return;
        case I3cDecoder::Ibi: w.add("IBI from 0x%02X (or a read w/o 7E)", address); return;
        case I3cDecoder::HotJoin: w.add("Hot-Join request (7'h02)"); return;
        case I3cDecoder::Legacy: w.add("addr 0x%02X %s  I2C ACK bits", address, rw); return;
        default:
            w.add("addr 0x%02X %s", address, rw);
            if (e.aux & I3cDecoder::AuxStartUnknown) w.add("  S or Sr?"); // The record's first condition.
            else w.add("  SDA CH%u", s.i2c.sdaChannel + 1u);
            return;
        }
    }
    const uint32_t aux = e.aux;
    const char *end = (aux & I3cDecoder::AuxEndedStop) ? "STOP" : (aux & I3cDecoder::AuxEndedSr) ? "Sr" : (aux & I3cDecoder::AuxEndedHdr) ? "HDR" : "-";
    if (type == I3cDecoder::Daa && !nack) {
        const int a = i3cAssigned(set, e);
        if (a < 0) { w.add("no address assigned  end %s", end); return; }
        w.add("addr 0x%02X PAR %s ACK %s", unsigned(a) >> 1, (e.flags & ParityError) ? "bad" : "ok",
              I3cDecoder::daaBits(e) < I3cDecoder::DaaBits ? "-" : (e.flags & NoAck) ? "NACK" : "ok");
        return;
    }
    w.add("addr %s", nack ? "NACK" : "ACK");
    if (payload(e) && !nack) {
        if (type == I3cDecoder::Legacy) w.add(read ? "  NACK end" : (e.flags & NoAck) ? "  data NACK" : "  data ACK");
        else if (!read) w.add((e.flags & ParityError) ? "  T parity bad" : "  T parity ok");
        else w.add((aux & I3cDecoder::AuxAborted) ? "  ended by ctrl" : (aux & I3cDecoder::AuxEndOfData) ? "  T=0 end" : "  no T=0");
    }
    w.add("  end %s", end);
}
void protocolLine(const ResultSet &set, unsigned index, const DetailSpan &span, const Settings &s, unsigned n, Writer &w) {
    const auto &e = set.event(index);
    if (cjtag(e.kind)) { cjtagLine(set, e, n, w); return; }
    if (e.kind == I3cMessage || e.kind == I3cHdr || e.kind == I3cFragment) { i3cLine(set, e, s, n, w); return; }
    if (e.kind == SwdFrame || e.kind == SwdFragment) {
        if (!n) {
            if (e.kind == SwdFragment) w.add("Request cut after %u/8 bits", SwdDecoder::bits(e));
            else {
                w.add("Req %02X  %s %02X  ", unsigned(SwdDecoder::request(e)),
                      SwdDecoder::apnDP(e) ? "AP" : "DP", SwdDecoder::address(e));
                swdData(set, e, w);
            }
        } else {
            w.add("SWCLK CH%u SWDIO CH%u  Trn %u", set.channel + 1u, (set.channel ^ 1u) + 1u, SwdDecoder::turnaround(e));
            if (SwdDecoder::complete(e)) w.add("  Parity %s", e.flags & ParityError ? "bad" : "OK");
        }
        return;
    }
    if (e.kind == CanFrame) { canLine(set, index, s, n, w); return; }
    if (sdi12(e.kind)) { sdi12Line(set, index, s, n, w); return; }
    if (midi(e.kind)) { midiLine(set, index, span, s, n, w); return; }
    if (n == 2 && smbus(set, e)) { smbusLine(set, index, span, w); return; }
    if (e.kind == PluginPacket) {
        const auto value = static_cast<unsigned long>(e.field);
        if (n == 0) { w.add("text "); if (payload(e)) packetText(set, e, w); else w.add("none"); }
        else if (n == 1) w.add("value 0x%08lX = %lu", value, value);
        else w.add("plugin flags 0x%08lX  CH%u", static_cast<unsigned long>(e.aux), set.channel + 1u);
        return;
    }
    if (n == 0) {
        switch (protocolOf(e.kind)) {
        case 1: {
            static constexpr char parity[] = {'N', 'E', 'O', 'M', 'S'};
            static constexpr const char *stops[] = {"1", "1.5", "2"};
            w.add("%lu bd %u%c%s %s%s", static_cast<unsigned long>(s.uart.baud), s.uart.dataBits, parity[s.uart.parity % 5],
                  stops[(s.uart.stopHalfBits - 2) % 3], s.uart.msbFirst ? "MSB" : "LSB", s.uartInverted() ? " inv" : "");
            if (set.difference) w.add(" CH1-CH2"); else w.add(" %s CH%u", set.protocol() == Protocol::Rs485 ? "RO" : "RX", set.channel + 1u);
            return;
        }
        case 2:
            w.add("addr 0x%0*X %s %s SDA CH%u", (e.aux & 2) ? 3 : 2, unsigned(e.field), (e.aux & 1) ? "read" : "write",
                  smbus(set, e) ? "SMBus" : (e.aux & 2) ? "10b" : "7b", s.i2c.sdaChannel + 1u);
            return;
        case 3:
            w.add("mode %u %u bit %s  no CS  SCLK CH%u", s.spi.mode, s.spi.bits, s.spi.msbFirst ? "MSB" : "LSB", s.spi.clockChannel + 1u);
            return;
        case 4: w.add("PID 0x%02X ID 0x%02X  CH%u", unsigned(e.field & 0xFF), unsigned(e.field & 0x3F), set.channel + 1u); return;
        case 5: w.add("dominant run %lu bits", static_cast<unsigned long>(e.aux)); return; // Error flag, overload.
        case 6: {
            if (e.kind == DmxFragment) { w.add("before the first BREAK"); return; }
            if (e.kind != DmxPacket) { w.add("no START code  %s", set.difference ? "CH1-CH2" : "RO"); return; }
            const unsigned startCode = DmxDecoder::startCode(e);
            if (!e.count) { w.add("SC %02X 0 slots", startCode); return; }
            const unsigned first = DmxDecoder::firstSlot(set, index), shown = span.count;
            w.add("SC %02X slots %u-%u of %u", startCode, first, first + shown - 1, DmxDecoder::slots(set, index));
            return;
        }
        case 7:
            if (e.kind == OneWireFragment) { w.add("before the first reset"); return; }
            if (!OneWireDecoder::hasCommand(e)) { w.add("no ROM command  DQ CH%u", set.channel + 1u); return; }
            w.add("ROM %02X %s  DQ CH%u", OneWireDecoder::command(e), romCommandName(OneWireDecoder::command(e)), set.channel + 1u);
            return;
        case 8: {
            if (e.kind == ModbusFragment) { w.add("before the first 3.5 characters of idle"); return; }
            if (ModbusDecoder::address(e)) w.add("addr %u", ModbusDecoder::address(e)); else w.add("broadcast");
            if (!payload(e)) return;
            const unsigned function = element(set, e, 0);
            w.add(" fn %02X", function & 0x7Fu);
            if (!(function & 0x80u)) w.add(" %s", modbusFunction(function));
            else if (e.count > 1) w.add(" exception %02X", element(set, e, 1));
            else w.add(" exception");
            return;
        }
        case 9:
            if (e.kind == Ws2812Fragment) { w.add("before the first reset (50 us low)"); return; }
            w.add("LED %u", Ws2812Decoder::led(e));
            if (e.count == 3) w.add("  G %02X R %02X B %02X", element(set, e, 0), element(set, e, 1), element(set, e, 2));
            else w.add("  %u of 24 bits", Ws2812Decoder::partialBits(e));
            return;
        case 10:
            if (e.kind == IrFragment) { w.add((e.flags & DecodeEvent::Cut) ? "before the first leader" : "bursts between frames"); return; }
            if (e.kind == IrNecRepeat) { w.add("NEC repeat  IR CH%u", set.channel + 1u); return; }
            if (e.kind == IrRc5Frame) {
                w.add("RC-5 addr %02X cmd %02X  IR CH%u", IrDecoder::address(e), IrDecoder::command(e), set.channel + 1u);
                return;
            }
            if (e.kind == IrRc6Frame) {
                if (IrDecoder::rc6Mode(e)) w.add("RC-6 mode %u, %u bits  IR CH%u", IrDecoder::rc6Mode(e), IrDecoder::rc6Bits(e), set.channel + 1u);
                else w.add("RC-6 addr %02X cmd %02X  IR CH%u", IrDecoder::address(e), IrDecoder::command(e), set.channel + 1u);
                return;
            }
            if (IrDecoder::bits(e) < 24) { w.add("NEC %u of 32 bits  IR CH%u", IrDecoder::bits(e), set.channel + 1u); return; }
            w.add("NEC addr %0*X cmd %02X  IR CH%u", int(IrDecoder::addressBits(e) / 4), IrDecoder::address(e),
                  IrDecoder::command(e), set.channel + 1u);
            return;
        case 11: {
            if (e.kind == MdioFragment) { w.add("before the first idle bit"); return; }
            if (MdioDecoder::bits(e) < MdioDecoder::FrameBits) {
                w.add("%u of 32 bits  MDC CH%u", MdioDecoder::bits(e), set.channel + 1u);
                return;
            }
            const char direction = MdioDecoder::direction(e);
            w.add("PHY %02X reg %02X %s  MDC CH%u", MdioDecoder::phy(e), MdioDecoder::reg(e),
                  direction == 'R' ? "read" : direction == 'W' ? "write" : "op?", set.channel + 1u);
            return;
        }
        case 12: {
            if (e.kind == MavlinkFragment) { w.add("before the first frame start"); return; }
            const uint32_t msg = MavlinkDecoder::messageId(e);
            w.add("v%u sys %u comp %u seq %u", MavlinkDecoder::v2(e) ? 2u : 1u, MavlinkDecoder::sysId(e),
                  MavlinkDecoder::compId(e), MavlinkDecoder::sequence(e));
            if (const char *name = MavlinkDecoder::messageName(msg)) w.add(" %s", name);
            else w.add(" msg %lu", static_cast<unsigned long>(msg));
            return;
        }
        case 13: {
            if (e.kind == SbusFragment) { w.add("before the first start byte"); return; }
            for (unsigned c = 0; c < 8 && c < e.count; ++c) w.add(c ? " %u" : "%u", element(set, e, c));
            if (SbusDecoder::failsafe(e)) w.add(" FAILSAFE");
            else if (SbusDecoder::frameLost(e)) w.add(" FRAME LOST");
            return;
        }
        case 14: {
            if (e.kind == CrsfFragment) { w.add("before the first address byte"); return; }
            const unsigned t = CrsfDecoder::type(e);
            if (const char *an = CrsfDecoder::addressName(CrsfDecoder::address(e))) w.add("%s", an);
            else w.add("addr %02X", CrsfDecoder::address(e));
            if (const char *tn = CrsfDecoder::typeName(t)) w.add(" %s", tn);
            else w.add(" type %02X", t);
            if (t == CrsfDecoder::TypeRcChannels && e.count >= 22) {
                uint8_t raw[22];
                for (unsigned i = 0; i < 22; ++i) raw[i] = uint8_t(element(set, e, i));
                uint16_t ch[16];
                SbusDecoder::unpack(raw, ch);
                w.add("  1:%u 2:%u 3:%u 4:%u", ch[0], ch[1], ch[2], ch[3]);
            }
            return;
        }
        case 15: {
            if (e.kind == DshotFragment) { w.add("incomplete frame (fewer than 16 bits)"); return; }
            if (e.kind == DshotTelemetry) { // Bidirectional reply: eRPM, an EDT quantity, or undecodable.
                if (e.flags & CheckFailed) { w.add("reply not decoded  SIG CH%u", set.channel + 1u); return; }
                if (DshotDecoder::stopped(e)) { w.add("motor stopped  SIG CH%u", set.channel + 1u); return; }
                if (DshotDecoder::extended(e)) {
                    char lbl[20];
                    dshotEdtLabel(e, lbl, sizeof lbl);
                    w.add("EDT %s  SIG CH%u", lbl, set.channel + 1u);
                    return;
                }
                const uint32_t p = DshotDecoder::periodMicros(e);
                w.add("eRPM %lu  period %lu us  SIG CH%u", p ? 60000000UL / p : 0UL,
                      static_cast<unsigned long>(p), set.channel + 1u);
                return;
            }
            const unsigned thr = DshotDecoder::throttle(e); // A command frame: the throttle (or disarm/command).
            if (thr == 0) w.add("disarm");
            else if (thr < 48) w.add("cmd %u", thr);
            else w.add("throttle %u (%u%%)", thr, (thr - 48) * 100u / 1999u);
            if (DshotDecoder::telemetry(e)) w.add(" TLM req");
            w.add("  SIG CH%u", set.channel + 1u);
            return;
        }
        case 16: {
            if (e.kind == Dcf77Fragment) {
                w.add("before minute sync (%u bits)  DCF CH%u", Dcf77Decoder::bits(e), set.channel + 1u);
                return;
            }
            const bool hm = Dcf77Decoder::hasHour(e) && Dcf77Decoder::hasMinute(e);
            if (Dcf77Decoder::hasDate(e) && hm) {
                const char *tz = (Dcf77Decoder::cest(e) && !Dcf77Decoder::cet(e)) ? "CEST"
                               : (Dcf77Decoder::cet(e) && !Dcf77Decoder::cest(e)) ? "CET" : "TZ?";
                w.add("20%02u-%02u-%02u %02u:%02u %s %s  DCF CH%u", Dcf77Decoder::year(e), Dcf77Decoder::month(e),
                      Dcf77Decoder::day(e), Dcf77Decoder::hour(e), Dcf77Decoder::minute(e),
                      Dcf77Decoder::dowName(Dcf77Decoder::dow(e)), tz, set.channel + 1u);
            } else if (hm) {
                w.add("%02u:%02u (%u of 59 bits)  DCF CH%u", Dcf77Decoder::hour(e), Dcf77Decoder::minute(e),
                      Dcf77Decoder::bits(e), set.channel + 1u);
            } else {
                w.add("%u of 59 bits  DCF CH%u", Dcf77Decoder::bits(e), set.channel + 1u);
            }
            return;
        }
        default: return;
        }
    }
    switch (protocolOf(e.kind)) {
    case 2: {
        const auto aux = set.event(span.last).aux;
        w.add("addr %s NACKs %u first #%u end %s", (aux & I2cDecoder::AuxAddressNack) ? "NACK" : "ACK", unsigned(aux >> 16 & 0xFF),
              unsigned(aux >> 8 & 0xFF), (aux & I2cDecoder::AuxEndedStop) ? "STOP" : (aux & I2cDecoder::AuxEndedSr) ? "Sr" : "-");
        return;
    }
    case 3: w.add("partial last word %u bits", unsigned(e.aux & 31)); return;
    case 6: { // ANSI E1.11 table 7: BREAK >= 88 us, MAB >= 8 us at the receiver.
        if (e.kind == DmxFragment) return;
        char a[24] = "?", b[24] = "?";
        if (set.samplesPerSecond.valid()) {
            TableText::quantity(seconds(set, DmxDecoder::breakPoints(e)), "s", a, sizeof a);
            TableText::quantity(seconds(set, DmxDecoder::mabPoints(e)), "s", b, sizeof b);
        }
        w.add("BREAK %s%s MAB %s 250k 8N2", (e.flags & Note) ? ">=" : "", a, b);
        return;
    }
    case 7: { // DS18B20 datasheet: reset >= 480 us, the presence pulse within 480 us after it.
        if (e.kind == OneWireFragment) return;
        char a[24] = "?";
        if (set.samplesPerSecond.valid()) TableText::quantity(seconds(set, OneWireDecoder::resetPoints(e)), "s", a, sizeof a);
        w.add("reset %s%s pres %s", (e.flags & Note) ? ">=" : "", a, OneWireDecoder::presence(e) ? "yes" : "no");
        if (OneWireDecoder::romChecked(e)) w.add(" CRC %02X %s", OneWireDecoder::romCrc(e), (e.flags & CheckFailed) ? "bad" : "ok");
        if (OneWireDecoder::spareBits(e)) w.add(" +%ub %02X", OneWireDecoder::spareBits(e), OneWireDecoder::spareValue(e));
        return;
    }
    case 8: {
        if (e.kind == ModbusFragment) return;
        static constexpr char parity[] = {'N', 'E', 'O', 'M', 'S'};
        static constexpr const char *stops[] = {"1", "1.5", "2"};
        if (ModbusDecoder::crcChecked(e)) w.add("CRC rx %04X calc %04X", ModbusDecoder::crcReceived(e), ModbusDecoder::crcCalculated(e));
        else w.add("CRC not received");
        w.add(" %lu bd 8%c%s", static_cast<unsigned long>(s.uart.baud), parity[s.uart.parity % 5], stops[(s.uart.stopHalfBits - 2) % 3]);
        return;
    }
    case 9:
        if (e.kind == Ws2812Pixel && e.count == 3)
            w.add("RGB #%02X%02X%02X  DIN CH%u", element(set, e, 1), element(set, e, 0), element(set, e, 2), set.channel + 1u);
        else w.add("DIN CH%u", set.channel + 1u);
        return;
    case 10:
        if (e.kind == IrRc5Frame) {
            w.add("toggle %u  S2 %u%s", IrDecoder::rc5Toggle(e), IrDecoder::rc5Extended(e) ? 0u : 1u,
                  IrDecoder::rc5Extended(e) ? " (extended)" : "");
            return;
        }
        if (e.kind == IrRc6Frame) { w.add("toggle %u  mode %u", IrDecoder::rc6Toggle(e), IrDecoder::rc6Mode(e)); return; }
        if (e.kind != IrNecFrame || e.count < 2) return;
        w.add("addr %s", (e.flags & Note) ? "16 bit" : "8 bit + inverse");
        if (e.count == 4) w.add("  cmd %s", (e.flags & CheckFailed) ? "inverse BAD" : "+ inverse ok");
        return;
    case 11: {
        if (e.kind != MdioFrame || MdioDecoder::bits(e) < MdioDecoder::FrameBits) return;
        const unsigned st = MdioDecoder::startBits(e), op = MdioDecoder::op(e), ta = MdioDecoder::turnaround(e);
        w.add("ST 0%u OP %u%u TA %u%u pre %u", st, op >> 1, op & 1u, ta >> 1, ta & 1u, MdioDecoder::preamble(e));
        return;
    }
    case 4:
        w.add("chk rx %02X calc %02X %s%s", unsigned(e.aux & 0xFF), unsigned(e.aux >> 8 & 0xFF),
              (e.aux >> 16 & 1) ? "enhanced" : "classic", (e.aux >> 17 & 1) ? " len table" : " len ?");
        return;
    case 12:
        if (e.kind == MavlinkFragment) return;
        if (MavlinkDecoder::crcChecked(e)) w.add("CRC %s", (e.flags & CheckFailed) ? "bad" : "ok");
        else w.add("CRC not checked");
        if (MavlinkDecoder::isSigned(e)) w.add(" signed");
        if (MavlinkDecoder::incompatUnknown(e)) w.add(" incompat!");
        w.add("  %lu bd 8N1 RX CH%u", static_cast<unsigned long>(s.uart.baud), set.channel + 1u);
        return;
    case 13:
        if (e.kind == SbusFragment) return;
        // The digital channels 17 and 18; a 24-channel frame has proportional ones of these numbers.
        if (!SbusDecoder::flagsKnown(e)) w.add("flags unknown");
        else w.add(e.count > SbusDecoder::Channels ? "24 ch dig %u %u" : "ch17 %u ch18 %u", SbusDecoder::ch17(e), SbusDecoder::ch18(e));
        w.add("  100000 8E2 %s RX CH%u", s.sbusNormal ? "norm" : "inv", set.channel + 1u);
        return;
    case 14:
        if (e.kind == CrsfFragment) return;
        w.add("CRC %s  %lu 8N1%s RX CH%u", (e.flags & CheckFailed) ? "bad" : (e.flags & NotChecked) ? "n/c" : "ok",
              static_cast<unsigned long>(s.crsfBaud()), s.uart.inverted ? " inv" : "", set.channel + 1u);
        return;
    case 15: { // Second DShot line: a command frame's CRC verdict and detected bit rate.
        if (e.kind != DshotFrame) return;
        char r[24] = "?";
        if (set.samplesPerSecond.valid() && DshotDecoder::period(e))
            TableText::quantity(set.samplesPerSecond.value() / double(DshotDecoder::period(e)), "bit/s", r, sizeof r);
        w.add("CRC %s  %s%s", (e.flags & CheckFailed) ? "bad" : "ok", r, s.dshotBidirectional ? "  bidir" : "");
        return;
    }
    case 16: {
        const char *mode = s.dcf77Carrier ? (s.dcf77Inverted ? "77.5kHz AM inv" : "77.5kHz AM")
                                          : (s.dcf77Inverted ? "idle low" : "idle high");
        if (e.kind != Dcf77Frame) { w.add("%s", mode); return; }
        const unsigned n = Dcf77Decoder::bits(e);
        const char *p1 = n < 29u ? "-" : Dcf77Decoder::p1Ok(e) ? "ok" : "bad";
        const char *p2 = n < 36u ? "-" : Dcf77Decoder::p2Ok(e) ? "ok" : "bad";
        const char *p3 = n < 59u ? "-" : Dcf77Decoder::p3Ok(e) ? "ok" : "bad";
        w.add("P1:%s P2:%s P3:%s", p1, p2, p3);
        if (Dcf77Decoder::callBit(e)) w.add(" R");
        if (Dcf77Decoder::dstAnnounce(e)) w.add(" A1");
        if (Dcf77Decoder::leapAnnounce(e)) w.add(" A2");
        w.add("  %s", mode);
        return;
    }
    default: return;
    }
}
} // namespace
void TableText::quantity(double value, const char *unit, char *out, unsigned capacity) {
    if (!std::isfinite(value)) { std::snprintf(out, capacity, "?"); return; }
    static constexpr struct { const char *prefix; double factor; } prefixes[] = {
        {"n", 1e-9}, {"u", 1e-6}, {"m", 1e-3}, {"", 1}, {"k", 1e3}, {"M", 1e6}, {"G", 1e9}};
    const double magnitude = std::fabs(value);
    unsigned p = 0;
    while (p + 1 < sizeof prefixes / sizeof *prefixes && magnitude / prefixes[p].factor >= 999.5) ++p;
    const double v = magnitude / prefixes[p].factor;
    const char *sign = value < 0 ? "-" : "";
    // Three significant digits: 850, 12.4, 1.23 (rounded at the precision shown).
    if (v >= 99.95) std::snprintf(out, capacity, "%s%ld%s%s", sign, long(std::lround(v)), prefixes[p].prefix, unit);
    else if (v >= 9.995) {
        const long n = std::lround(v * 10);
        std::snprintf(out, capacity, "%s%ld.%ld%s%s", sign, n / 10, n % 10, prefixes[p].prefix, unit);
    } else {
        const long n = std::lround(v * 100);
        std::snprintf(out, capacity, "%s%ld.%02ld%s%s", sign, n / 100, n % 100, prefixes[p].prefix, unit);
    }
}
void TableText::millivolts(int64_t mv, char *out, unsigned capacity, const char *unit) {
    const uint64_t magnitude = mv < 0 ? uint64_t(-(mv + 1)) + 1 : uint64_t(mv); // Volts below 2^32 for int32/uint32 mV.
    std::snprintf(out, capacity, "%s%lu.%03lu%s", mv < 0 ? "-" : "", static_cast<unsigned long>(magnitude / 1000),
                  static_cast<unsigned long>(magnitude % 1000), unit);
}
TableText::Unit TableText::unit(const ResultSet &set) {
    Unit unit;
    if (!set.samplesPerSecond.valid()) return unit;
    const double rate = set.samplesPerSecond.value();
    const double before = set.timeOrigin() / rate, after = (double(set.samples) - set.timeOrigin()) / rate;
    const double widest = before > after ? before : std::fabs(after);
    for (const auto &u : Units) {
        unit = {u.name, u.exponent};
        if (widest * scale(u.exponent) * 100 <= TimeLimit) break;
    }
    return unit;
}
void TableText::header(const ResultSet *set, const Unit &unit, Line &out) {
    char time[16];
    std::snprintf(time, sizeof time, "%s,%s", set && !set->triggered ? "t0" : "t", unit.name);
    const unsigned id = idWidth(set), data = Columns - 1 - Time - 1 - id - 1 - 1 - Status;
    std::memset(out, ' ', Columns);
    cell(out + 1, time, Time);
    cell(out + 2 + Time, "ID", id);
    cell(out + 3 + Time + id, "DATA", data);
    cell(out + 4 + Time + id + data, "ST", Status);
    out[Columns] = 0;
}
const char *TableText::code(const DecodeEvent &e) {
    const unsigned protocol = protocolOf(e.kind);
    if (e.flags & StuffError) return "STF";
    if (e.flags & CheckFailed) return protocol == 5 || e.kind == OneWireTransaction || e.kind == ModbusFrame || e.kind == MavlinkFrame || e.kind == CrsfFrame || e.kind == DshotFrame || e.kind == DshotTelemetry || e.kind == Sdi12Response ? "CRC" : protocol == 6 ? "LEN" : e.kind == I2cTransaction ? "PEC" : "CHK";
    if (e.flags & ParityError) return "PE";
    if (e.flags & Framing) return protocol == 1 || protocol == 4 || protocol == 6 || protocol == 12 || protocol == 13 || protocol == 14 || e.kind == ModbusFrame ? "FE" : "FRM";
    if (e.flags & SyncError) return protocol == 6 || protocol == 7 || protocol == 8 || protocol == 9 || protocol == 10 || e.kind == Sdi12Break || e.kind == I2cTransaction ? "TIM" : "SYN";
    if (e.kind == SwdFrame && (e.flags & NoAck)) {
        if (SwdDecoder::ack(e) == SwdDecoder::AckWait) return "WAIT";
        if (SwdDecoder::ack(e) == SwdDecoder::AckFault) return "FLT";
    }
    if (e.flags & NoAck) return protocol == 5 ? "ACK" : "NAK";
    if (e.kind == UartBreak || e.kind == DmxBreak || e.kind == Sdi12Break) return "BRK";
    if (e.flags & Truncated) return "EVT>";
    if (e.flags & DecodeEvent::Cut) return "CUT";
    if (e.flags & LengthUnknown) return "LEN?";
    if (e.flags & Ambiguous) return "?";
    if (e.flags & NotChecked) return "N/C";
    if (e.flags & FsLow) return "Fs?";
    if (e.flags & DecodeEvent::Continued) return "CONT";
    if (e.kind == ModbusFrame && (e.flags & Note)) return "EXC"; // An exception response: no error of the line.
    if (e.kind == SbusFrame && (e.flags & Note)) return "FS";    // Failsafe: not an error of the line.
    if (e.kind == MavlinkFrame && (e.flags & Note)) return "INC"; // An unsupported incompatibility flag.
    if (e.kind == MidiSysex && (e.flags & Note)) return "EOX?"; // Ended by another status.
    if (midi(e.kind) && (e.flags & Note)) return "UND";       // An undefined status, a stray EOX.
    if (e.kind == PluginPacket) return "--"; // The plugin gives no verdict: its flags are its own.
    return "ok";
}
const char *TableText::code(const ResultSet &set, unsigned index) {
    const auto &e = set.event(index);
    if (e.kind == MidiSysex && !(e.flags & DecodeEvent::Continued)) {
        DecodeEvent whole = e;
        whole.flags = detailSpan(set, index).flags;
        return code(whole);
    }
    const char *c = code(e);
    CanFdView v; // An FD frame whose CRC matched but whose stuff count did not: SBC, not CRC.
    if (std::strcmp(c, "CRC") || e.kind != CanFrame || !(e.field & canfd::Fdf) || !CanFdView::of(set, index, v)) return c;
    return v.crcBits && v.crcReceived == v.crcCalculated && (e.aux & (canfd::SbcParity | canfd::SbcMismatch)) ? "SBC" : c;
}
bool TableText::error(const DecodeEvent &e) {
    return (e.flags & (ErrorFlags | Truncated | DecodeEvent::Cut)) || e.kind == UartBreak || e.kind == DmxBreak;
}
void TableText::value(const ResultSet &set, unsigned index, unsigned k, char *out, unsigned capacity, bool ascii) {
    const auto &e = set.event(index);
    if (!payload(e) || k >= e.count) { if (capacity) out[0] = 0; return; }
    if (e.kind == UartData && ascii) formatUartAscii(element(set, e, k), digits(e), out, capacity);
    else std::snprintf(out, capacity, "%0*X", int(digits(e)), element(set, e, k));
}
unsigned TableText::valueWidth(const ResultSet &set, unsigned index, unsigned k, bool ascii) {
    const auto &e = set.event(index);
    if (!payload(e) || k >= e.count) return digits(e);
    return e.kind == UartData && ascii ? uartAsciiWidth(element(set, e, k), digits(e)) : digits(e);
}
void TableText::label(const ResultSet &set, unsigned index, char *out, unsigned capacity, unsigned columns, bool ascii) {
    if (!capacity) return;
    const auto &e = set.event(index);
    if (error(e)) { std::snprintf(out, capacity, "%s", code(set, index)); return; }
    if (e.kind == UartData && payload(e)) { // Whole values only: the ones left out are said by '~'.
        Writer w(out, std::min(columns, capacity - 1));
        if (e.flags & DecodeEvent::Continued) w.add("+");
        if (ascii) { uartAsciiElements(set, e, w); return; }
        const unsigned d = digits(e);
        for (unsigned k = 0; k < e.count; ++k) {
            const bool more = k + 1 < e.count;
            if (w.used + (k ? 1 : 0) + d + (more ? 1 : 0) > w.width) { w.add("~"); return; }
            w.add(k ? " %0*X" : "%0*X", int(d), element(set, e, k));
        }
        return;
    }
    if (midi(e.kind)) { midiLabel(set, e, out, capacity); return; }
    if (e.kind == PluginPacket && payload(e)) { // Its text; without one its value, below.
        Writer w(out, std::min(columns, capacity - 1));
        packetText(set, e, w);
        return;
    }
    char id[16], data[16];
    describe(set, index, id, sizeof id, data, 7);
    const bool hasId = std::strcmp(id, "--") != 0;
    CanFdView v;
    if (e.kind == CanFrame && (e.field & canfd::Fdf) && CanFdView::of(set, index, v)) {
        if (v.dlcKnown) std::snprintf(out, capacity, "%s %s %uB", id, fdMark(v), v.length);
        else std::snprintf(out, capacity, "%s %s ?B", id, fdMark(v));
    } else if (e.kind == LinFrame && hasId) std::snprintf(out, capacity, "ID%s", id);
    else if (e.kind == DmxPacket) std::snprintf(out, capacity, "SC%s %u", id, DmxDecoder::slots(set, index));
    else if (e.kind == ModbusFrame && payload(e)) std::snprintf(out, capacity, "%s F%02X", id, element(set, e, 0));
    else if (e.kind == MavlinkFrame) {
        const uint32_t msg = MavlinkDecoder::messageId(e);
        if (const char *name = MavlinkDecoder::messageName(msg)) std::snprintf(out, capacity, "%s", name);
        else std::snprintf(out, capacity, "msg%lu", static_cast<unsigned long>(msg));
    }
    else if (e.kind == SbusFrame) {
        if (SbusDecoder::failsafe(e)) std::snprintf(out, capacity, "FS");
        else if (SbusDecoder::frameLost(e)) std::snprintf(out, capacity, "LOST");
        else if (payload(e)) std::snprintf(out, capacity, "%u", element(set, e, 0)); // Channel 1.
        else std::snprintf(out, capacity, "SBUS");
    }
    else if (e.kind == CrsfFrame) {
        const unsigned t = CrsfDecoder::type(e);
        if (const char *name = CrsfDecoder::typeName(t)) std::snprintf(out, capacity, "%s", name);
        else std::snprintf(out, capacity, "t%02X", t);
    }
    else if (e.kind == Sdi12Command || e.kind == Sdi12Response) std::snprintf(out, capacity, "%s%s", id, data); // "0M!", "0+3.14".
    else if (e.kind == IrNecFrame && e.count >= 3) std::snprintf(out, capacity, "%s:%02X", id, element(set, e, 2)); // Address:command.
    else if (e.kind == IrRc5Frame) std::snprintf(out, capacity, "%s:%02X", id, IrDecoder::command(e));
    else if (e.kind == IrRc6Frame && !IrDecoder::rc6Mode(e)) std::snprintf(out, capacity, "%s:%02X", id, IrDecoder::command(e));
    else if (e.kind == IrNecRepeat) std::snprintf(out, capacity, "RPT");
    else if (e.kind == SwdFrame) std::snprintf(out, capacity, "%s%c", id, SwdDecoder::read(e) ? 'R' : 'W');
    else if (e.kind == SwdFragment) std::snprintf(out, capacity, "..");
    else if (e.kind == CjtagScan) {
        const unsigned t = CjtagDecoder::type(e);
        if (t == CjtagDecoder::Ir || t == CjtagDecoder::Dr) std::snprintf(out, capacity, "%s%u", id, CjtagDecoder::bits(e));
        else if (t == CjtagDecoder::Move) std::snprintf(out, capacity, "%s", CjtagDecoder::stateName(CjtagDecoder::endState(e)));
        else if (t == CjtagDecoder::Command) std::snprintf(out, capacity, "C%u", CjtagDecoder::bits(e));
        else std::snprintf(out, capacity, "%s", id);
    } else if (e.kind == CjtagLink) {
        static constexpr const char *escapes[] = {"ESC", "CUS", "DES", "SEL", "RST"};
        const unsigned l = CjtagDecoder::link(e), c = CjtagDecoder::escapeClass(e);
        std::snprintf(out, capacity, "%s", l == CjtagDecoder::Escape ? escapes[c <= 4 ? c : 0] : l == CjtagDecoder::Region ? ".." : id);
    }
    else if (e.kind == I3cMessage && !(e.flags & DecodeEvent::Continued)) {
        const unsigned type = I3cDecoder::type(e);
        const int a = i3cAssigned(set, e);
        if ((type == I3cDecoder::Ccc && I3cDecoder::hasCcc(e)) || type == I3cDecoder::CccTarget) {
            if (const char *name = I3cDecoder::cccName(I3cDecoder::ccc(e))) std::snprintf(out, capacity, "%s", name);
            else std::snprintf(out, capacity, "CCC%02X", I3cDecoder::ccc(e));
        } else if (type == I3cDecoder::Daa) {
            if (a >= 0) std::snprintf(out, capacity, "DA%02X", unsigned(a) >> 1); else std::snprintf(out, capacity, "DAA");
        } else if (type == I3cDecoder::HotJoin) std::snprintf(out, capacity, "HJ");
        else if (type == I3cDecoder::Ibi) std::snprintf(out, capacity, "IBI%02X", I3cDecoder::address(e));
        else std::snprintf(out, capacity, "%s", id);
    }
    else if (e.kind == I3cFragment) std::snprintf(out, capacity, "..");
    else if (e.kind == MdioFrame && MdioDecoder::bits(e) == MdioDecoder::FrameBits)
        std::snprintf(out, capacity, "%s:%c%02X", id, MdioDecoder::direction(e) ? MdioDecoder::direction(e) : '?', MdioDecoder::reg(e));
    else if (e.kind == Dcf77Frame && Dcf77Decoder::hasHour(e) && Dcf77Decoder::hasMinute(e))
        std::snprintf(out, capacity, "%02u:%02u", Dcf77Decoder::hour(e), Dcf77Decoder::minute(e));
    else if (hasId) std::snprintf(out, capacity, "%s", id);
    else { // The first element, or the whole data word ("fragment" fits as "fragme~": shown as "..").
        if (char *space = std::strchr(data, ' ')) *space = 0;
        std::snprintf(out, capacity, "%s", e.kind == UartFragment || e.kind == I2cFragment || e.kind == LinFragment ||
                                               e.kind == CanFragment || e.kind == DmxFragment || e.kind == OneWireFragment || e.kind == ModbusFragment || e.kind == Ws2812Fragment || e.kind == IrFragment || e.kind == MdioFragment || e.kind == MavlinkFragment || e.kind == SbusFragment || e.kind == CrsfFragment || e.kind == DshotFragment || e.kind == Dcf77Fragment || e.kind == Sdi12Fragment ? ".." : data);
    }
}
void TableText::row(const ResultSet &set, unsigned index, const Unit &unit, bool selected, Line &out, bool ascii) {
    std::memset(out, ' ', Columns);
    out[Columns] = 0;
    if (index >= set.count()) return;
    const auto &e = set.event(index);
    out[0] = selected ? '>' : ' ';
    const unsigned idW = idWidth(&set), dataW = Columns - 1 - Time - 1 - idW - 1 - 1 - Status;
    char time[32] = "?", id[16], data[48];
    if (e.kind == Dcf77Frame && (e.flags & Note) && e.first == 0 && e.last == 0) {
        std::snprintf(time, sizeof time, "hist");
    } else if (set.samplesPerSecond.valid()) {
        const double value = seconds(set, int64_t(e.first) - int64_t(set.timeOrigin())) * scale(unit.exponent) * 100;
        if (std::fabs(value) <= TimeLimit) hundredths(long(std::lround(value)), time, sizeof time);
    }
    describe(set, index, id, sizeof id, data, dataW, ascii);
    char right[40];
    std::snprintf(right, sizeof right, "%9s", time); // Right-aligned: the decimal points line up.
    cell(out + 1, right, Time);
    cell(out + 2 + Time, id, idW);
    cell(out + 3 + Time + idW, data, dataW);
    cell(out + 4 + Time + idW + dataW, code(set, index), Status);
}
bool TableText::detail(const ResultSet &set, unsigned index, const Settings &s, unsigned line, Line &out) {
    out[0] = 0;
    if (index >= set.count()) return false;
    const auto &e = set.event(index);
    const auto span = detailSpan(set, index);
    Writer w(out, Capacity - 1);
    const bool rate = set.samplesPerSecond.valid();
    char a[24] = "?", b[24] = "?";
    switch (line) {
    case 0:
        w.add("#%u of %u  %s", index + 1, set.count(),
              smbus(set, e) ? "SMBus transaction" : e.kind == I3cMessage ? i3cTypeName(e) : kindName(e.kind));
        return true;
    case 1:
        if (e.kind == Dcf77Frame && (e.flags & Note) && e.first == 0 && e.last == 0) {
            w.add("history (scrolled off Roll window)");
            return true;
        }
        if (rate) {
            quantity(seconds(set, int64_t(e.first) - int64_t(set.timeOrigin())), "s", a, sizeof a);
            quantity(seconds(set, int64_t(set.event(span.last).last) - int64_t(e.first)), "s", b, sizeof b);
        }
        w.add("t %s from %s  len %s", a, set.triggered ? "trigger" : "t0 start", b);
        return true;
    case 2:
        if (rate) quantity(set.samplesPerSecond.value(), "S/s", a, sizeof a);
        w.add("points %lu..%lu Fs %s", static_cast<unsigned long>(e.first), static_cast<unsigned long>(set.event(span.last).last), a);
        return true;
    case 3: // The edges' uncertainty (plan §6.2): one point, plus the lanes' read skew in four-lane layouts.
        if (rate) quantity(seconds(set, set.window), "s", a, sizeof a);
        w.add("edge time +-%lu pt (%s)", static_cast<unsigned long>(set.window), a);
        return true;
    case 4: {
        w.add("flags:");
        static constexpr struct { uint16_t flag; const char *name; } names[] = {
            {DecodeEvent::Cut, "CUT"}, {DecodeEvent::Open, "OPEN"}, {DecodeEvent::Continued, "CONT"}, {DecodeEvent::Glitch, "GLITCH"},
            {Ambiguous, "?"}, {FsLow, "FsLOW"}, {Truncated, "EVT>"}, {Framing, "FRAMING"}, {ParityError, "PARITY"},
            {CheckFailed, "CHECK"}, {NotChecked, "NOTCHECKED"}, {NoAck, "NOACK"}, {StuffError, "STUFF"},
            {SyncError, "SYNC"}, {LengthUnknown, "LEN?"}, {Note, "NOTE"}};
        bool any = false;
        const uint16_t flags = span.flags;
        for (const auto &n : names)
            if (flags & n.flag) { if (!w.add(" %s", n.name)) w.add("~"); any = true; }
        if (!any) w.add(" none");
        return true;
    }
    default: break;
    }
    const unsigned own = protocolLines(set, index), levels = levelLines(set);
    if (line < 5 + own) { protocolLine(set, index, span, s, line - 5, w); return true; }
    if (line < 5 + own + levels) {
        if (s.protocol == Protocol::Dcf77 && s.dcf77Carrier)
            w.add("CH%u AM envelope (auto 45/65%%)", set.channel + 1u);
        else
            levelLine(set, line - 5 - own, w);
        return true;
    }
    if (line == 5 + own + levels) { qualityLine(set, w); return true; }
    const unsigned first = 6 + own + levels; // The first data line.
    if (e.kind == PluginPacket) return false; // Its text is a line of its own above.
    // Then every element: HEX, eight a line with their ASCII (bytes), six a line (16-bit words).
    if (!payload(e)) {
        // DShot frames and replies carry no raw-byte payload; their values are in the lines above, so a
        // "no data" row would be misleading rather than informative.
        if (line != first || protocolOf(e.kind) == 15) return false;
        w.add("no data");
        return true;
    }
    const bool words = elementBytes(e.format) == 2;
    const unsigned per = words ? 6 : 8, from = (line - first) * per, count = span.count;
    if (from >= count) return false;
    w.add("%03u", from + (e.kind == DmxPacket ? DmxDecoder::firstSlot(set, index) : 0u)); // DMX512: the slot number.
    for (unsigned i = from; i < from + per && i < count; ++i) w.add(words ? " %04X" : " %02X", detailElement(set, index, span.last, i));
    if (!words) {
        w.add("  ");
        for (unsigned i = from; i < from + per && i < count; ++i) {
            const unsigned c = detailElement(set, index, span.last, i);
            w.add("%c", c >= 32 && c < 127 ? char(c) : '.');
        }
    }
    return true;
}
void TableText::info(const Settings &s, const ResultSet *shown, const ResultSet *building, const Counters &c, Line &out) {
    // Words in their place in the line, each a priority: Must (the state, EXPORT, cov and every quality
    // word) always; Rate, Events, Skip, Age only while they fit InfoWidth. Short of room, step by step:
    // the quality counts capped (99+), then left out, then every Must word in its short form.
    enum : uint8_t { Must = 0, Rate = 1, Events = 2, Skip = 3, Age = 4 };
    struct Word { const char *name, *brief; uint32_t count; uint8_t priority; char text[24]; bool counted, percent; };
    Word words[14];
    unsigned n = 0;
    const auto word = [&](uint8_t priority, const char *name, const char *brief, uint32_t count = 0, bool counted = false, bool percent = false) {
        words[n++] = {name, brief, count, priority, {}, counted, percent};
    };
    const bool done = shown && shown->status == DecodeStatus::Done;
    const auto percentOf = [](const ResultSet &r) { return uint32_t(uint64_t(r.processed) * 100 / r.samples); };
    if (building && building->protocol() == Protocol::Plugin) word(Must, "DEC", "D"); // Its progress is not known.
    else if (building && building->samples)
        word(Must, building->measuring ? "LEVELS " : "DEC ", building->measuring ? "L" : "D", percentOf(*building), true, true);
    else if (!shown) word(Must, "WAIT", "WAIT");
    else if (shown->status != DecodeStatus::Done) // Done: said by cov 100% (a result published whole).
        word(Must, statusWord(shown->status, false), statusWord(shown->status, true));
    if (c.exporting) word(Must, "EXPORT", "EXP");
    if (shown && shown->samples) word(Must, "cov", "cov", percentOf(*shown), true, true);
    const unsigned qualityFirst = n;
    if (s.protocol == Protocol::Spi) word(Must, "noCS", "nCS");
    if (done && shown->lost() + shown->dropped) word(Must, "EVT>", "E>", shown->lost() + shown->dropped, true);
    if (done && shown->overflows) word(Must, "OVR", "OV", shown->overflows, true);
    if (done && shown->clipped) word(Must, "CLIP", "CL");
    if (done && (shown->flagsSeen & FsLow)) word(Must, "FsLOW", "FsL");
    if (done && shown->glitches) word(Must, "GL", "GL", shown->glitches, true);
    const unsigned qualityEnd = n;
    if (c.recordsPerSecondX10) word(Rate, "r/s", "r/s", c.recordsPerSecondX10, true);
    if (done) word(Events, "ev", "ev", shown->count(), true);
    if (c.skipped) word(Skip, "skip", "skip", c.skipped, true);
    if (c.age) word(Age, "age", "age", c.ageMs / 1000, true); // Whole seconds: redrawn once a second.
    const auto render = [&](unsigned level) { // 0 as is, 1 quality counts capped, 2 without them, 3 brief.
        for (unsigned i = 0; i < n; ++i) {
            auto &w = words[i];
            const bool quality = i >= qualityFirst && i < qualityEnd;
            const char *name = level >= 3 && w.priority == Must ? w.brief : w.name;
            const unsigned long k = w.count;
            if (!w.counted || (quality && level >= 2)) std::snprintf(w.text, sizeof w.text, "%s", name);
            else if (w.percent) std::snprintf(w.text, sizeof w.text, "%s%3lu%%", name, k);
            else if (quality && level == 1 && k > 99) std::snprintf(w.text, sizeof w.text, "%s99+", name);
            else if (w.name[0] == 'r') std::snprintf(w.text, sizeof w.text, k < 1000 ? "%2lu.%lur/s" : "%lu.%lur/s", k / 10, k % 10);
            else if (w.name[0] == 'e') std::snprintf(w.text, sizeof w.text, k < 1000 ? "%3luev" : "%luev", k);
            else if (w.name[0] == 'a') std::snprintf(w.text, sizeof w.text, k < 100 ? "age%2lus" : "age%lus", k);
            else std::snprintf(w.text, sizeof w.text, "%s%lu", name, k);
        }
    };
    const auto width = [&](uint8_t upTo) {
        unsigned total = 0, any = 0;
        for (unsigned i = 0; i < n; ++i) if (words[i].priority <= upTo) total += unsigned(std::strlen(words[i].text)) + (any++ ? 1 : 0);
        return total;
    };
    unsigned level = 0;
    for (render(level); level < 3 && width(Must) > InfoWidth;) render(++level);
    uint8_t keep = Must;
    while (keep < Age && width(uint8_t(keep + 1)) <= InfoWidth) ++keep;
    Writer w(out, InfoWidth);
    for (unsigned i = 0; i < n; ++i)
        if (words[i].priority <= keep && !w.add(w.used ? " %s" : "%s", words[i].text)) { // Never silently: the cut says so.
            if (w.used < InfoWidth) w.add("~"); else out[InfoWidth - 1] = '~';
            break;
        }
}
const char *TableText::statusWord(DecodeStatus status, bool brief) {
    switch (status) {
    case DecodeStatus::Done: return "";
    case DecodeStatus::NoScale: return "NO SCALE";
    case DecodeStatus::OutOfRange: return "THR OUT";
    case DecodeStatus::ChannelOff: return brief ? "SRC OFF" : "SOURCE OFF";
    case DecodeStatus::Timing: return "RATE OUT";
    case DecodeStatus::Coupling: return brief ? "AC CPL" : "AC: USE DC";
    case DecodeStatus::ProbeTypes: return brief ? "TYPE MIX" : "V/A MIXED";
    default: return "WAIT";
    }
}
i18n::TextId TableText::empty(const ResultSet *shown, bool decoding) {
    using T = i18n::TextId;
    if (!shown) return decoding ? T::DecodeDecodingRecord : T::DecodeWaitingRecord;
    switch (shown->status) {
    case DecodeStatus::Done: return T::DecodeNoEvents;
    case DecodeStatus::NoScale: return T::DecodeNoScale;
    case DecodeStatus::OutOfRange: return T::DecodeThresholdOutside;
    case DecodeStatus::ChannelOff: return T::DecodeChannelOff;
    case DecodeStatus::Timing: return T::DecodeBitTime;
    case DecodeStatus::Unsupported: return T::DecodeUnsupported;
    case DecodeStatus::Coupling: return T::DecodeCoupling;
    case DecodeStatus::ProbeTypes: return T::DecodeProbeTypes;
    default: return T::DecodeWaitingRecord;
    }
}
} // namespace openosc::decoding
