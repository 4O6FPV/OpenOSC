#include "openosc/decode/protocols/sbus.hpp"

namespace openosc::decoding::protocols {
namespace {
// The end byte is 0x00 on most links; Futaba S.BUS2 uses 0x04/0x14/0x24/0x34 (low nibble 4).
bool endByte(uint8_t value) { return !(value & 0x0Bu); }
} // namespace
void SbusDecoder::unpack(const uint8_t *d, uint16_t *channels, unsigned count) {
    unsigned bit = 0;
    for (unsigned c = 0; c < count; ++c) {
        uint16_t value = 0;
        for (unsigned k = 0; k < ChannelBits; ++k, ++bit)
            value = uint16_t(value | (uint16_t((d[bit / 8] >> (bit % 8)) & 1u) << k));
        channels[c] = value;
    }
}
bool SbusDecoder::configure(const SbusOptions &options, const Rational &fs) {
    inverted_ = options.inverted;
    format_ = CharacterFormat{};
    format_.parity = Parity::Even; format_.stopHalfBits = 4; // 8E2, LSB first.
    configured_ = options.valid() && BitClock::of(fs, options.baud, clock_);
    return configured_;
}
void SbusDecoder::start(ResultSet &result, int initialLevel) {
    writer_.reset(); rx_.cancel();
    frameFirst_ = fragmentFirst_ = fragmentLast_ = lastByteEnd_ = headEnd_ = tailFirst_ = 0;
    headFlags_ = tailFlags_ = 0; count_ = known_ = 0; idleSeen_ = loose_ = false;
    state_ = State::Hunt;
    level_ = int8_t(initialLevel < 0 ? -1 : (initialLevel ? 1 : 0) ^ int(inverted_));
    fragment_ = level_ == 0; // At space when the record begins: inside something.
    result.initialLevel = int8_t(initialLevel);
}
void SbusDecoder::feed(const Transition *transitions, unsigned count, ResultSet &result) {
    if (!configured_) return;
    for (unsigned i = 0; i < count; ++i) edge(transitions[i].index, (transitions[i].level ? 1 : 0) ^ int(inverted_), result);
}
void SbusDecoder::edge(uint32_t index, int level, ResultSet &result) {
    if (level_ < 0) { level_ = int8_t(level ^ 1); fragment_ = level_ == 0; }
    if (level == level_) return;
    if (rx_.active() && rx_.advance(index, level_)) character(result);
    else if (level == 0 && rx_.inLaterStop()) { rx_.cutStop(index); character(result); }
    level_ = int8_t(level);
    if (level) return;
    if (rx_.active()) return;
    rx_.begin(format_, clock_, index);
}
void SbusDecoder::character(ResultSet &result) {
    if (rx_.falseStart()) return;
    uint16_t err = 0;
    if (!rx_.parityOk()) err |= ParityError;
    if (!rx_.stopOk()) err |= Framing;
    onByte(uint8_t(rx_.value()), rx_.start(), rx_.end(), err, result);
    lastByteEnd_ = rx_.end();
}
void SbusDecoder::onByte(uint8_t value, uint32_t first, uint32_t last, uint16_t err, ResultSet &result) {
    const bool idle = idleBefore(first);
    if (idle) {
        while (state_ == State::Collect) close(After::Idle, result);
        idleSeen_ = true;
    }
    if (state_ == State::Collect && count_ == LongFrameBytes) close(value == Header ? After::Start : After::Data, result);
    if (state_ == State::Collect) { collect(value, first, last, err); return; }
    const bool among = fragment_ && !idle; // Sent on after bytes of no frame.
    if (value != Header || (among && !idleSeen_)) { // Until the first gap they are the rest of a frame.
        if (!fragment_) { fragment_ = true; fragmentFirst_ = first; }
        fragmentLast_ = last;
        return;
    }
    loose_ = among;
    if (!loose_) flushFragment(result);
    frameFirst_ = first; headFlags_ = tailFlags_ = 0; count_ = 0;
    state_ = State::Collect;
    collect(value, first, last, err);
}
void SbusDecoder::collect(uint8_t value, uint32_t first, uint32_t last, uint16_t err) {
    raw_[count_++] = value;
    if (count_ <= FrameBytes) { headFlags_ |= err; headEnd_ = last; return; }
    if (count_ == FrameBytes + 1) tailFirst_ = first;
    tailFlags_ |= err;
}
// The size of the whole frame at the start of the bytes collected; 0: it was cut. An idle gap after 25 or 36
// bytes is certain. Bytes sent on after 25 belong to a longer frame, unless this line's frames have 25 or
// another frame starts there.
unsigned SbusDecoder::wholeFrame(After after) const {
    if (count_ < FrameBytes) return 0;
    if (count_ == FrameBytes) return after == After::Idle || known_ == FrameBytes || (after == After::Record && !known_) ? FrameBytes : 0;
    const bool follows = known_ == FrameBytes || (!known_ && endByte(raw_[FrameBytes - 1]) && raw_[FrameBytes] == Header);
    if (count_ < LongFrameBytes) return follows ? FrameBytes : 0;
    if (after == After::Idle || !follows) return LongFrameBytes;
    return !known_ && after != After::Data && endByte(raw_[LongFrameBytes - 1]) ? LongFrameBytes : FrameBytes;
}
void SbusDecoder::close(After after, ResultSet &result) {
    const unsigned size = wholeFrame(after);
    state_ = State::Hunt;
    // A start byte among other bytes needs a whole frame after it. So does the record's first byte, with no gap
    // seen before it, once a gap follows: it was data of a frame the record begins in.
    if (loose_ ? !size || !endByte(raw_[size - 1]) : !size && !idleSeen_ && after == After::Idle) {
        if (!fragment_) { fragment_ = true; fragmentFirst_ = frameFirst_; }
        fragmentLast_ = lastByteEnd_;
        return;
    }
    flushFragment(result);
    uint16_t flags = headFlags_;
    if (size != FrameBytes) flags |= tailFlags_;
    if (!size) flags |= DecodeEvent::Cut;
    else if (!endByte(raw_[size - 1])) flags |= Framing;
    if (size == FrameBytes && count_ == FrameBytes && after == After::Record && !known_) flags |= LengthUnknown;
    if (after == After::Idle && count_ == size) known_ = uint8_t(size);
    emitFrame(size, flags, result);
    if (size != FrameBytes || count_ == FrameBytes) return;
    // Bytes sent on after a 16-channel frame: the next one, or a fragment.
    count_ = uint8_t(count_ - FrameBytes);
    for (unsigned i = 0; i < count_; ++i) raw_[i] = raw_[FrameBytes + i];
    if (raw_[0] == Header) {
        frameFirst_ = tailFirst_; headEnd_ = lastByteEnd_; headFlags_ = tailFlags_; tailFlags_ = 0;
        loose_ = false; state_ = State::Collect;
    } else { fragment_ = true; fragmentFirst_ = tailFirst_; fragmentLast_ = lastByteEnd_; }
}
void SbusDecoder::emitFrame(unsigned size, uint16_t flags, ResultSet &result) {
    // A cut frame has only the channels whose 11 bits were all received: raw_ is not cleared between frames.
    const unsigned bytes = size ? size - Overhead : count_ - 1u, most = bytes * 8u / ChannelBits;
    const unsigned received = most < LongChannels ? most : LongChannels;
    const uint32_t last = size == FrameBytes ? headEnd_ : lastByteEnd_;
    uint16_t channels[LongChannels];
    unpack(raw_ + 1, channels, received);
    DecodeEvent h;
    h.kind = SbusFrame; h.first = h.last = frameFirst_;
    h.format = makeFormat(DecodeEvent::Words16, ChannelBits);
    h.flags = uint16_t(flags | base());
    h.aux = uint32_t(writer_.nextGroup()) << GroupShift;
    if (flagsKnown(h)) {
        h.field = raw_[size - 2] & 0x0Fu;
        if (failsafe(h)) h.flags |= Note;
    }
    writer_.begin(result, h);
    for (unsigned c = 0; c < received; ++c) writer_.push(result, channels[c], frameFirst_, last);
    writer_.end(result, last);
}
void SbusDecoder::flushFragment(ResultSet &result) {
    if (fragment_ && fragmentFirst_ <= fragmentLast_ && fragmentLast_) {
        DecodeEvent h;
        h.kind = SbusFragment; h.first = fragmentFirst_;
        h.flags = uint16_t(DecodeEvent::Cut | base());
        h.aux = uint32_t(writer_.nextGroup()) << GroupShift;
        writer_.begin(result, h);
        writer_.end(result, fragmentLast_);
    }
    fragment_ = false;
}
void SbusDecoder::finish(uint32_t samples, ResultSet &result) {
    if (!configured_) return;
    if (rx_.active() && rx_.advance(samples, level_)) character(result);
    if (rx_.inLaterStop()) { rx_.endOfRecord(samples); character(result); }
    // A character that has only started says as much as a whole one: the bytes before it were not the last.
    const bool started = rx_.active();
    const After after = idleBefore(started ? rx_.start() : samples) ? After::Idle : started ? After::Data : After::Record;
    rx_.cancel();
    while (state_ == State::Collect) close(after, result);
    if (fragment_) {
        fragmentLast_ = fragmentLast_ ? fragmentLast_ : samples;
        flushFragment(result);
    }
    clampToRecord(result, samples);
}
} // namespace openosc::decoding::protocols
