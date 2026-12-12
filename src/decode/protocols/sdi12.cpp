#include "openosc/decode/protocols/sdi12.hpp"

namespace openosc::decoding::protocols {
uint16_t Sdi12Decoder::crc16(uint16_t crc, uint8_t c) {
    crc = uint16_t(crc ^ c);
    for (unsigned i = 0; i < 8; ++i) crc = uint16_t(crc & 1u ? (crc >> 1) ^ 0xA001u : crc >> 1);
    return crc;
}
void Sdi12Decoder::encodeCrc(uint16_t crc, char out[3]) {
    out[0] = char(0x40 | (crc >> 12));
    out[1] = char(0x40 | ((crc >> 6) & 0x3F));
    out[2] = char(0x40 | (crc & 0x3F));
}
bool Sdi12Decoder::decodeCrc(const char in[3], uint16_t &crc) {
    const auto c0 = uint8_t(in[0]), c1 = uint8_t(in[1]), c2 = uint8_t(in[2]);
    if (c0 < 0x40 || c0 > 0x4F || c1 < 0x40 || c1 > 0x7F || c2 < 0x40 || c2 > 0x7F) return false;
    crc = uint16_t((c0 & 0x0Fu) << 12 | (c1 & 0x3Fu) << 6 | (c2 & 0x3Fu));
    return true;
}
bool Sdi12Decoder::crcValues(const ResultSet &set, const DecodeEvent &e, uint16_t &received, uint16_t &calculated) {
    if (e.kind != Sdi12Response || e.payload == 0xFFFF || e.count < 4) return false;
    char tail[3];
    for (unsigned i = 0; i < 3; ++i) tail[i] = char(set.pool(uint16_t(e.payload + e.count - 3 + i))[0]);
    if (!decodeCrc(tail, received)) return false;
    calculated = 0;
    for (unsigned i = 0; i + 3 < e.count; ++i) calculated = crc16(calculated, set.pool(uint16_t(e.payload + i))[0]);
    return true;
}
int Sdi12Decoder::addressIndex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'Z') return 36 + (c - 'A');
    return -1;
}
const char *Sdi12Decoder::commandName(char command, char modifier) {
    switch (command) {
    case 0: return "acknowledge active";
    case 'I': return modifier ? "identify measurement" : "send identification";
    case 'A': return "change address";
    case 'M': return modifier == 'C' ? "measure with CRC" : "start measurement";
    case 'C': return modifier == 'C' ? "concurrent with CRC" : "start concurrent";
    case 'D': return "send data";
    case 'R': return modifier == 'C' ? "continuous with CRC" : "continuous";
    case 'V': return "start verification";
    case 'H': return "high volume";
    case 'X': return "extended";
    default: return nullptr;
    }
}
bool Sdi12Decoder::configure(const Sdi12Options &options, const Rational &fs) {
    inverted_ = options.inverted;
    format_ = CharacterFormat{};
    format_.dataBits = 7; format_.parity = Parity::Even; format_.stopHalfBits = 2; // 7E1, LSB first.
    configured_ = BitClock::of(fs, Baud, clock_);
    frame_ = configured_ ? clock_.points(format_.milliBits()) : 0;
    breakPoints_ = configured_ ? pointsOfNs(fs, BreakNs) : 0;
    return configured_;
}
void Sdi12Decoder::start(ResultSet &result, int initialLevel) {
    writer_.reset(); rx_.cancel();
    idleSince_ = breakStart_ = lastEnd_ = crFirst_ = crLast_ = 0;
    crcKnown_ = crcMode_ = 0;
    length_ = 0; messageFlags_ = 0;
    pendingAddress_ = pendingCommand_ = pendingModifier_ = 0; pendingCrc_ = Crc::Unknown;
    synced_ = unsure_ = inBreak_ = open_ = fragment_ = cr_ = pending_ = false;
    level_ = int8_t(initialLevel < 0 ? -1 : (initialLevel ? 1 : 0) ^ int(inverted_));
    spaceAtStart_ = level_ == 0;
    result.initialLevel = int8_t(initialLevel);
}
void Sdi12Decoder::feed(const Transition *transitions, unsigned count, ResultSet &result) {
    if (!configured_) return;
    for (unsigned i = 0; i < count; ++i) edge(transitions[i].index, (transitions[i].level ? 1 : 0) ^ int(inverted_), result);
}
void Sdi12Decoder::edge(uint32_t index, int level, ResultSet &result) {
    if (level_ < 0) { level_ = int8_t(level ^ 1); spaceAtStart_ = level_ == 0; }
    if (level == level_) return;
    if (rx_.active() && rx_.advance(index, level_)) character(result);
    else if (level == 0 && rx_.inLaterStop()) { rx_.cutStop(index); character(result); } // START too early.
    if (level == 0) {
        if (!rx_.active() && !inBreak_ && !spaceAtStart_) {
            unsure_ = !synced_ && index - idleSince_ < frame_;
            rx_.begin(format_, clock_, index);
        }
    } else {
        if (inBreak_) {
            inBreak_ = false; synced_ = true;
            single(result, Sdi12Break, breakStart_, index, index - breakStart_ < breakPoints_ ? uint16_t(SyncError) : uint16_t(0));
        } else if (spaceAtStart_) single(result, index >= frame_ ? Sdi12Break : Sdi12Fragment, 0, index, DecodeEvent::Cut);
        spaceAtStart_ = false;
        idleSince_ = index;
    }
    level_ = int8_t(level);
}
void Sdi12Decoder::single(ResultSet &result, uint8_t kind, uint32_t first, uint32_t last, uint16_t flags) {
    DecodeEvent h;
    h.kind = kind; h.first = first;
    h.flags = uint16_t(flags | base());
    h.aux = uint32_t(writer_.nextGroup()) << GroupShift;
    writer_.begin(result, h);
    writer_.end(result, last);
}
void Sdi12Decoder::character(ResultSet &result) {
    if (rx_.falseStart()) return; // A space shorter than half a bit: no START.
    const uint32_t first = rx_.start(), last = rx_.end();
    if (rx_.allSpace() && !rx_.stopOk()) { // Spacing through the stop bit: a break until the line idles.
        if (open_) closeMessage(result, lastEnd_, 0, Framing);
        pending_ = false;
        inBreak_ = true; breakStart_ = first;
        return;
    }
    uint16_t flags = 0;
    if (!rx_.parityOk()) flags |= ParityError;
    if (!rx_.stopOk()) flags |= Framing;
    const bool unsure = unsure_;
    // As UartDecoder: a known phase stays known through a right stop; only a whole frame of idle or a
    // break makes it known.
    synced_ = !unsure_ && (rx_.stopOk() || (rx_.stopCut() && rx_.firstStopOk()));
    if (open_ && first - lastEnd_ > frame_) closeMessage(result, lastEnd_, 0, Framing); // No terminator.
    if (!open_) openMessage(result, first, unsure);
    else if (unsure) messageFlags_ |= Ambiguous;
    messageFlags_ |= flags;
    add(result, uint8_t(rx_.value() & 0x7Fu), first, last);
}
void Sdi12Decoder::openMessage(ResultSet &result, uint32_t first, bool unsure) {
    DecodeEvent h;
    h.kind = unsure ? Sdi12Fragment : Sdi12Command; // Settled when the message closes.
    h.first = h.last = first;
    h.format = makeFormat(DecodeEvent::Bytes, 7);
    h.flags = base();
    h.aux = uint32_t(writer_.nextGroup()) << GroupShift;
    writer_.begin(result, h);
    open_ = true; fragment_ = unsure; cr_ = false; length_ = 0; messageFlags_ = 0;
}
void Sdi12Decoder::add(ResultSet &result, uint8_t c, uint32_t first, uint32_t last) {
    lastEnd_ = last;
    if (cr_) { // A CR is held: an LF after it ends a response, anything else makes it a character.
        cr_ = false;
        if (c == '\n') { closeMessage(result, last, Sdi12Response, 0); return; }
        writer_.push(result, '\r', crFirst_, crLast_);
        if (length_ < MaxMessage) text_[length_++] = '\r';
    }
    if (c == '\r' && length_) { cr_ = true; crFirst_ = first; crLast_ = last; return; }
    writer_.push(result, c, first, last);
    if (length_ < MaxMessage) text_[length_++] = c;
    if (c == '!') closeMessage(result, last, Sdi12Command, 0);
    else if (length_ >= MaxMessage) closeMessage(result, last, 0, Framing);
}
void Sdi12Decoder::closeMessage(ResultSet &result, uint32_t last, uint8_t kind, uint16_t flags) {
    if (!open_) return;
    if (cr_ && kind != Sdi12Response) { // A CR without its LF: one of the message's characters.
        writer_.push(result, '\r', crFirst_, crLast_);
        if (length_ < MaxMessage) text_[length_++] = '\r';
        if (last < crLast_) last = crLast_;
    }
    cr_ = false; open_ = false;
    DecodeEvent &e = writer_.edit(result);
    if (fragment_) {
        e.kind = Sdi12Fragment;
        flags |= DecodeEvent::Cut;
        pending_ = false;
    } else {
        // Unterminated: the answer to a command just sent, else a command.
        e.kind = kind ? kind : uint8_t(pending_ ? Sdi12Response : Sdi12Command);
        if (e.kind == Sdi12Command) command(e, kind != 0);
        else flags |= response(e, kind != 0);
    }
    writer_.end(result, last, uint16_t(flags | messageFlags_));
}
void Sdi12Decoder::command(DecodeEvent &e, bool terminated) {
    const unsigned n = length_ - (terminated ? 1u : 0u); // The characters before the '!'.
    const char a = n ? char(text_[0]) : 0, c1 = n > 1 ? char(text_[1]) : 0, c2 = n > 2 ? char(text_[2]) : 0;
    e.field = uint32_t(uint8_t(a)) | uint32_t(uint8_t(c1)) << 8 | uint32_t(uint8_t(c2)) << 16;
    Crc reply = Crc::None;
    const int i = addressIndex(a);
    if (terminated && i >= 0) {
        const uint64_t bit = uint64_t(1) << i;
        if (c1 == 'M' || c1 == 'C' || c1 == 'V' || c1 == 'H') { // A measurement: its data's CRC from now on.
            crcKnown_ |= bit;
            if (c2 == 'C' || c1 == 'H') crcMode_ |= bit; else crcMode_ &= ~bit;
        }
        if (c1 == 'D') reply = !(crcKnown_ & bit) ? Crc::Unknown : (crcMode_ & bit) ? Crc::Expected : Crc::None;
        else if (c1 == 'R') reply = c2 == 'C' ? Crc::Expected : Crc::None;
        // Identify Measurement (aIM_nnn!, aIMC_nnn!, aICC1_nnn!, ...): a CRC when the command it
        // identifies asks for one; a high-volume aIH one is checked only if it has one.
        else if (c1 == 'I' && (c2 == 'M' || c2 == 'C' || c2 == 'R' || c2 == 'V'))
            reply = n > 3 && text_[3] == 'C' ? Crc::Expected : Crc::None;
        else if (c1 == 'I' && c2 == 'H') reply = Crc::Unknown;
    }
    pending_ = terminated;
    pendingAddress_ = a; pendingCommand_ = c1; pendingModifier_ = c2; pendingCrc_ = reply;
}
uint16_t Sdi12Decoder::response(DecodeEvent &e, bool terminated) {
    const unsigned n = length_; // The CR LF is not stored.
    const char a = n ? char(text_[0]) : 0;
    uint32_t field = uint8_t(a);
    Crc crc = Crc::Unknown;
    // The answer to the command just sent: from its address, the one aAb! changed it to, or any (?!).
    if (pending_ && (pendingAddress_ == a || pendingAddress_ == '?' || (pendingCommand_ == 'A' && pendingModifier_ == a))) {
        field |= uint32_t(uint8_t(pendingCommand_)) << 8 | uint32_t(uint8_t(pendingModifier_)) << 16 | CommandKnown;
        crc = pendingCrc_;
    }
    pending_ = false;
    uint16_t received = 0, calculated = 0;
    const bool tail = n >= 4 && decodeCrc(reinterpret_cast<const char *>(text_) + n - 3, received);
    if (tail) for (unsigned i = 0; i + 3 < n; ++i) calculated = crc16(calculated, text_[i]);
    const bool match = tail && received == calculated;
    uint16_t flags = 0;
    if (!terminated) { if (crc == Crc::Expected || (crc == Crc::Unknown && tail)) flags |= NotChecked; }
    else if (crc == Crc::Expected) { field |= HasCrc; if (match) field |= CrcOk; else flags |= CheckFailed; }
    else if (crc == Crc::Unknown) { if (match) field |= HasCrc | CrcOk; else if (tail) flags |= NotChecked; }
    e.field = field;
    return flags;
}
void Sdi12Decoder::finish(uint32_t samples, ResultSet &result) {
    if (!configured_) return;
    if (rx_.active() && rx_.advance(samples, level_)) character(result);
    if (rx_.inLaterStop()) { rx_.endOfRecord(samples); character(result); } // Data known, stop not seen.
    if (rx_.active()) { // The character goes on past the record.
        const uint32_t start = rx_.start();
        rx_.cancel();
        if (open_) closeMessage(result, samples, 0, DecodeEvent::Cut);
        else single(result, Sdi12Fragment, start, samples, DecodeEvent::Cut);
    }
    if (open_) closeMessage(result, lastEnd_, 0, DecodeEvent::Cut);
    if (inBreak_) { inBreak_ = false; single(result, Sdi12Break, breakStart_, samples, DecodeEvent::Open); }
    if (spaceAtStart_ && level_ == 0) {
        const bool longBreak = samples >= frame_;
        single(result, longBreak ? Sdi12Break : Sdi12Fragment, 0, samples, uint16_t(DecodeEvent::Cut | (longBreak ? DecodeEvent::Open : 0)));
    }
    spaceAtStart_ = false;
    clampToRecord(result, samples);
}
} // namespace openosc::decoding::protocols
