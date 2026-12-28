#include "openosc/decode/protocols/midi.hpp"

#include <algorithm>
#include <cstdio>

namespace openosc::decoding::protocols {
int MidiDecoder::dataBytes(uint8_t s) {
    if (s < 0x80) return -1;
    switch (s & 0xF0u) {
    case 0xC0: case 0xD0: return 1;
    case 0xF0: break;
    default: return 2;
    }
    switch (s) {
    case 0xF1: case 0xF3: return 1;
    case 0xF2: return 2;
    default: return 0; // F0 (its bytes run to the EOX), F4..F7, the real-time bytes.
    }
}
int MidiDecoder::data(const ResultSet &set, const DecodeEvent &e, unsigned i) {
    const unsigned at = i + (runningStatus(e) ? 0u : 1u);
    if (e.payload == 0xFFFF || at >= e.count) return -1;
    return set.pool(uint16_t(e.payload + at))[0];
}
void MidiDecoder::noteName(unsigned note, char *out, unsigned capacity) {
    static constexpr const char *names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    std::snprintf(out, capacity, "%s%d", names[note % 12], int(note / 12) - 1);
}
const char *MidiDecoder::statusName(uint8_t s) {
    switch (s & 0xF0u) {
    case 0x80: return "Note Off"; case 0x90: return "Note On"; case 0xA0: return "Poly Pressure";
    case 0xB0: return "Control Change"; case 0xC0: return "Program Change"; case 0xD0: return "Channel Pressure";
    case 0xE0: return "Pitch Bend";
    case 0xF0: break;
    default: return nullptr;
    }
    switch (s) {
    case 0xF0: return "SysEx"; case 0xF1: return "MTC Quarter Frame"; case 0xF2: return "Song Position";
    case 0xF3: return "Song Select"; case 0xF6: return "Tune Request"; case 0xF7: return "EOX";
    case 0xF8: return "Clock"; case 0xFA: return "Start"; case 0xFB: return "Continue"; case 0xFC: return "Stop";
    case 0xFE: return "Active Sensing"; case 0xFF: return "Reset";
    default: return "Undefined";
    }
}
const char *MidiDecoder::shortName(uint8_t s) {
    switch (s & 0xF0u) {
    case 0x80: return "Off"; case 0x90: return "On"; case 0xA0: return "PAT"; case 0xB0: return "CC";
    case 0xC0: return "PC"; case 0xD0: return "CAT"; case 0xE0: return "PB";
    case 0xF0: break;
    default: return "";
    }
    switch (s) {
    case 0xF0: return "SysEx"; case 0xF1: return "MTC"; case 0xF2: return "SPP"; case 0xF3: return "Song";
    case 0xF6: return "Tune"; case 0xF7: return "EOX"; case 0xF8: return "Clock"; case 0xFA: return "Start";
    case 0xFB: return "Cont"; case 0xFC: return "Stop"; case 0xFE: return "ASens"; case 0xFF: return "Reset";
    default: return "Undef";
    }
}
const char *MidiDecoder::controllerName(unsigned cc) {
    switch (cc) {
    case 0: return "Bank Select"; case 1: return "Modulation"; case 2: return "Breath"; case 4: return "Foot";
    case 5: return "Portamento Time"; case 6: return "Data Entry"; case 7: return "Volume"; case 8: return "Balance";
    case 10: return "Pan"; case 11: return "Expression"; case 32: return "Bank Select LSB";
    case 64: return "Sustain"; case 65: return "Portamento"; case 66: return "Sostenuto"; case 67: return "Soft Pedal";
    case 71: return "Resonance"; case 72: return "Release"; case 73: return "Attack"; case 74: return "Cutoff";
    case 91: return "Reverb"; case 93: return "Chorus";
    case 98: return "NRPN LSB"; case 99: return "NRPN MSB"; case 100: return "RPN LSB"; case 101: return "RPN MSB";
    case 120: return "All Sound Off"; case 121: return "Reset Controllers"; case 122: return "Local Control";
    case 123: return "All Notes Off"; case 124: return "Omni Off"; case 125: return "Omni On";
    case 126: return "Mono On"; case 127: return "Poly On";
    default: return nullptr;
    }
}
bool MidiDecoder::configure(const MidiOptions &options, const Rational &fs) {
    inverted_ = options.inverted;
    format_ = CharacterFormat{}; // 8N1, LSB first.
    configured_ = BitClock::of(fs, Baud, clock_);
    frame_ = configured_ ? clock_.points(format_.milliBits()) : 0;
    return configured_;
}
void MidiDecoder::start(ResultSet &result, int initialLevel) {
    writer_.reset(); rx_.cancel();
    first_ = last_ = fragmentLast_ = sysexLast_ = idleFrom_ = 0;
    lostRealtime_ = pendingCount_ = 0;
    flags_ = 0;
    status_ = running_ = count_ = need_ = 0;
    message_ = statusRan_ = sysex_ = fragment_ = false;
    level_ = int8_t(initialLevel < 0 ? -1 : (initialLevel ? 1 : 0) ^ int(inverted_));
    synced_ = false; // The first START counts once the line was idle a whole character before it.
    result.initialLevel = int8_t(initialLevel);
}
void MidiDecoder::feed(const Transition *transitions, unsigned count, ResultSet &result) {
    if (!configured_) return;
    for (unsigned i = 0; i < count; ++i) edge(transitions[i].index, (transitions[i].level ? 1 : 0) ^ int(inverted_), result);
}
void MidiDecoder::edge(uint32_t index, int level, ResultSet &result) {
    if (level_ < 0) level_ = int8_t(level ^ 1);
    if (level == level_) return;
    if (rx_.active() && rx_.advance(index, level_)) character(result, index);
    level_ = int8_t(level);
    if (level) { idleFrom_ = index; return; } // At mark since this edge.
    if (rx_.active()) return;
    // At mark since idleFrom_ (the record's start counts as idle when it began at mark).
    if (!synced_ && index - idleFrom_ >= frame_) {
        flushFragment(result);
        synced_ = true;
    }
    rx_.begin(format_, clock_, index);
}
void MidiDecoder::character(ResultSet &result, uint32_t limit) {
    if (rx_.falseStart()) return;
    const uint8_t value = uint8_t(rx_.value());
    const uint16_t err = rx_.stopOk() ? 0 : uint16_t(Framing);
    const uint32_t last = std::min(rx_.end(), limit);
    if (err) {
        // A bad stop loses byte alignment. Neither this byte nor later data can establish a status.
        if (message_) closeMessage(result, DecodeEvent::Cut | Framing);
        if (sysex_) closeSysex(result, sysexLast_, DecodeEvent::Cut | Framing);
        running_ = 0;
        synced_ = false;
    }
    if (!synced_) { fragmentByte(value, rx_.start(), last, uint16_t(err | Ambiguous), result); return; }
    onByte(value, rx_.start(), last, result);
}
void MidiDecoder::onByte(uint8_t value, uint32_t first, uint32_t last, ResultSet &result) {
    if (value >= 0xF8) { // Real-time: alone, now or once the open message is stored.
        if (value == 0xFF) running_ = 0; // System Reset clears running status.
        const uint16_t flags = uint16_t(base() | (value == 0xF9 || value == 0xFD ? Note : 0));
        if (message_ || sysex_) {
            // Keep the writer's segments contiguous. Queue from the far end so a new
            // SysEx segment can only displace the newest pending event when the table fills.
            if (pendingCount_ < ResultSet::Events - result.count()) {
                auto &e = result.event(ResultSet::Events - 1 - pendingCount_);
                e.first = first; e.last = last; e.flags = flags; e.field = value;
            }
            ++pendingCount_;
        } else {
            flushFragment(result);
            realtime(result, value, first, last, flags);
        }
        return;
    }
    if (value >= 0x80) { // A status: ends whatever is open.
        if (value == 0xF7 && sysex_) {
            writer_.push(result, value, first, last);
            sysexLast_ = last;
            closeSysex(result, last, 0);
            return;
        }
        if (message_) closeMessage(result, DecodeEvent::Cut);
        if (sysex_) closeSysex(result, sysexLast_, Note);
        flushFragment(result);
        if (value == 0xF0) {
            running_ = 0;
            DecodeEvent h;
            h.kind = MidiSysex; h.first = h.last = first;
            h.format = makeFormat(DecodeEvent::Bytes, 8);
            h.flags = base();
            h.field = value;
            h.aux = uint32_t(writer_.nextGroup()) << GroupShift;
            writer_.begin(result, h);
            writer_.push(result, value, first, last);
            sysex_ = true; sysexLast_ = last;
            return;
        }
        if (value >= 0xF0) running_ = 0; // System Common cancels running status.
        else running_ = value;
        startMessage(value, false, first);
        addByte(value, last);
        if (value == 0xF7 || value == 0xF4 || value == 0xF5) flags_ |= Note; // EOX without SysEx, undefined.
        if (!need_) closeMessage(result, 0);
        return;
    }
    if (sysex_) { writer_.push(result, value, first, last); sysexLast_ = last; return; }
    if (message_) {
        addByte(value, last);
        if (!need_) closeMessage(result, 0);
        return;
    }
    if (running_) { // Running status: the status of the last channel message.
        flushFragment(result);
        startMessage(running_, true, first);
        addByte(value, last);
        if (!need_) closeMessage(result, 0);
        return;
    }
    fragmentByte(value, first, last, 0, result);
}
void MidiDecoder::startMessage(uint8_t status, bool running, uint32_t first) {
    status_ = status; statusRan_ = running; first_ = first; count_ = 0; flags_ = base();
    need_ = uint8_t(dataBytes(status) + 1); // The status byte too: addByte counts it off.
    if (running) --need_;
    message_ = true;
}
void MidiDecoder::addByte(uint8_t value, uint32_t last) {
    if (count_ < 3) bytes_[count_++] = value;
    last_ = last;
    if (need_) --need_;
}
void MidiDecoder::closeMessage(ResultSet &result, uint16_t flags) {
    DecodeEvent h;
    h.kind = MidiMessage; h.first = first_; h.last = last_;
    h.format = makeFormat(DecodeEvent::Bytes, 8);
    h.flags = uint16_t(flags_ | flags);
    h.field = status_ | (statusRan_ ? RunningStatus : 0u);
    h.aux = uint32_t(writer_.nextGroup()) << GroupShift;
    writer_.block(result, h, bytes_, count_, nullptr, 0);
    message_ = false;
    flushPending(result);
}
void MidiDecoder::closeSysex(ResultSet &result, uint32_t last, uint16_t flags) {
    if (!flags && !writer_.exhausted()) writer_.edit(result).field |= Eox;
    writer_.end(result, last, flags);
    sysex_ = false;
    flushPending(result);
}
// Fragment bytes go straight to the writer: no other unit is open while they come (a status or a
// real-time byte stores the fragment first).
void MidiDecoder::fragmentByte(uint8_t value, uint32_t first, uint32_t last, uint16_t err, ResultSet &result) {
    if (!fragment_) {
        DecodeEvent h;
        h.kind = MidiFragment; h.first = h.last = first;
        h.format = makeFormat(DecodeEvent::Bytes, 8);
        h.flags = base();
        h.aux = uint32_t(writer_.nextGroup()) << GroupShift;
        writer_.begin(result, h);
        fragment_ = true;
    }
    writer_.push(result, value, first, last);
    // Mark each segment while it is still writable, including when the pool fills before end().
    if (!writer_.exhausted()) writer_.edit(result).flags |= uint16_t(err | DecodeEvent::Cut);
    fragmentLast_ = last;
}
void MidiDecoder::flushFragment(ResultSet &result) {
    if (!fragment_) return;
    writer_.end(result, fragmentLast_);
    fragment_ = false;
}
void MidiDecoder::realtime(ResultSet &result, uint8_t value, uint32_t first, uint32_t last, uint16_t flags) {
    DecodeEvent h;
    h.kind = MidiRealtime; h.first = first; h.last = last;
    h.format = makeFormat(DecodeEvent::Bytes, 8);
    h.flags = flags;
    h.field = value;
    h.aux = uint32_t(writer_.nextGroup()) << GroupShift;
    writer_.block(result, h, &value, 1, nullptr, 0);
}
void MidiDecoder::flushPending(ResultSet &result) {
    if (!pendingCount_) return;
    const unsigned kept = std::min(pendingCount_, ResultSet::Events - result.count());
    // Only unused descriptors may be read. Reverse these in place so appending each
    // real-time event cannot overwrite any later one, even if the table fills exactly.
    auto *end = &result.event(ResultSet::Events - 1) + 1;
    std::reverse(end - kept, end);
    for (auto *e = end - kept; e != end; ++e)
        realtime(result, uint8_t(e->field), e->first, e->last, e->flags);
    if (pendingCount_ > kept) {
        lostRealtime_ += pendingCount_ - kept;
        result.lastEvent()->flags |= Truncated;
    }
    pendingCount_ = 0;
}
void MidiDecoder::finish(uint32_t samples, ResultSet &result) {
    if (!configured_) return;
    if (rx_.active() && rx_.advance(samples, level_)) character(result, samples);
    rx_.cancel();
    if (message_) closeMessage(result, DecodeEvent::Cut);
    if (sysex_) closeSysex(result, sysexLast_, DecodeEvent::Cut);
    flushFragment(result);
}
} // namespace openosc::decoding::protocols
