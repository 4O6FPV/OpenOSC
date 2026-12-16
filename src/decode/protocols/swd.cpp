#include "openosc/decode/protocols/swd.hpp"

namespace openosc::decoding::protocols {
namespace {
constexpr uint32_t MinHalfPeriod = (MinPointsPerBit + 1) / 2;
}

bool SwdDecoder::configure(const SwdOptions &options) {
    options_ = options;
    configured_ = options.valid();
    return configured_;
}

void SwdDecoder::start(ResultSet &result, int level) {
    writer_.reset();
    queue_.reset(options_.windowPoints, options_.clockChannel);
    lastEdge_ = lastBit_ = word_ = 0;
    prefix_ = ambiguous_ = slow_ = dataFlags_ = 0;
    clocks_ = dataBits_ = skip_ = highRun_ = 0;
    clock_ = data_ = -1;
    seenEdge_ = low_ = false;
    aligned_ = false; // The capture can start anywhere in a word.
    initialLevel(0, level);
    result.initialLevel = int8_t(level);
}

void SwdDecoder::initialLevel(uint8_t channel, int level) {
    const int8_t value = int8_t(level < 0 ? -1 : level ? 1 : 0);
    if (channel == options_.clockChannel) clock_ = value;
    if (channel == options_.dataChannel) data_ = value;
}

void SwdDecoder::feed(const Transition *transitions, unsigned count, ResultSet &result) {
    if (!configured_) return;
    CoincidenceQueue::Item item;
    for (unsigned i = 0; i < count; ++i) {
        if (queue_.full() && queue_.pop(item, CoincidenceQueue::Pop::Full)) process(item, result);
        queue_.push(transitions[i]);
        while (queue_.pop(item, CoincidenceQueue::Pop::Ready)) process(item, result);
    }
}

void SwdDecoder::process(const CoincidenceQueue::Item &item, ResultSet &result) {
    const auto &t = item.t;
    const int8_t level = int8_t(t.level != 0);
    if (t.channel == options_.dataChannel) { data_ = level; return; }
    if (t.channel != options_.clockChannel || level == clock_) return;
    clock_ = level;
    if (seenEdge_ && t.index - lastEdge_ < MinHalfPeriod) low_ = true;
    lastEdge_ = t.index;
    seenEdge_ = true;
    if (!level) return;
    // The line is released during turnaround. Neither its level nor a transition there is a bit.
    if (skip_) --skip_;
    else sample(data_ > 0, t.index, uint16_t((item.ambiguous || data_ < 0 ? Ambiguous : 0) | (low_ ? FsLow : 0)), result);
    low_ = false;
}

void SwdDecoder::sample(unsigned value, uint32_t index, uint16_t flags, ResultSet &result) {
    lastBit_ = index;
    if (clocks_ < ackStart() + AckBits) { prefixBit(value, index, flags, result); return; }
    dataFlags_ |= flags;
    const unsigned bit = dataBits_++;
    if (bit < 32) { word_ |= uint32_t(value) << bit; return; }
    // Only a read leaves the target driving the line. A write may be followed immediately by a request.
    if (reading()) skip_ = options_.turnaroundCycles;
    emit(result, value != unsigned(__builtin_parity(word_)) ? ParityError : 0);
}

void SwdDecoder::slide() {
    // Keep overlapping candidates when the capture starts in the middle of a transfer.
    aligned_ = false;
    unsigned n = 1;
    while (n < clocks_ && !(prefix_ & (1u << n))) ++n;
    prefix_ >>= n; ambiguous_ >>= n; slow_ >>= n;
    clocks_ -= n;
    for (unsigned i = 0; i < clocks_; ++i) indices_[i] = indices_[i + n];
}

void SwdDecoder::prefixBit(unsigned value, uint32_t index, uint16_t flags, ResultSet &result) {
    // Line reset: ignore a run of at least 50 ones through the first idle zero.
    if (highRun_ >= 50) {
        if (!value) { highRun_ = 0; aligned_ = true; }
        return;
    }
    highRun_ = value ? uint8_t(highRun_ + 1) : 0;
    if (highRun_ == 50) { clocks_ = 0; prefix_ = ambiguous_ = slow_ = 0; return; }
    if (!clocks_ && !value) return; // An idle-looking bit is not proof of alignment.
    indices_[clocks_] = index;
    prefix_ |= uint16_t(value << clocks_);
    if (flags & Ambiguous) ambiguous_ |= uint16_t(1u << clocks_);
    if (flags & FsLow) slow_ |= uint16_t(1u << clocks_);
    ++clocks_;
    while (clocks_ >= RequestBits) {
        const bool framed = (prefix_ & 0xC1u) == 0x81u;
        const bool parity = __builtin_parity(prefix_ & 0x3Eu) == 0;
        if (!framed || !parity) {
            if (aligned_ && (framed || parity) && uint8_t(prefix_) != 0xFFu) {
                emit(result, framed ? ParityError : Framing);
                return;
            }
            slide();
            continue;
        }
        if (clocks_ < ackStart() + AckBits) return;
        const unsigned ack = response();
        if (ack == AckOk) {
            if (!reading()) skip_ = options_.turnaroundCycles;
        } else {
            const bool retry = ack == AckWait || ack == AckFault;
            // A constant response can be an undriven line. A mixed reserved code
            // during initial synchronization is more likely a shifted request.
            if (!aligned_ && !retry && ack != 0 && ack != AckProtocol) { slide(); continue; }
            skip_ = options_.turnaroundCycles;
            if (retry && options_.dataPhase) skip_ += DataBits;
            emit(result, NoAck);
        }
        return;
    }
}

void SwdDecoder::emit(ResultSet &result, uint16_t flags) {
    const unsigned bits = (clocks_ < RequestBits ? clocks_ : RequestBits) +
                          (clocks_ > ackStart() ? clocks_ - ackStart() : 0) + dataBits_;
    // Only request and ACK edges in the prefix carry information. Ignore SWDIO during turnaround.
    const unsigned mask = 0xFFu | (7u << ackStart());
    if (ambiguous_ & mask) flags |= Ambiguous;
    if (slow_) flags |= FsLow;
    DecodeEvent e;
    e.kind = bits < RequestBits ? SwdFragment : SwdFrame;
    e.first = indices_[0]; e.last = lastBit_;
    e.field = uint8_t(prefix_);
    e.flags = uint16_t(dataFlags_ | flags);
    e.aux = (uint32_t(writer_.nextGroup()) << GroupShift) | (e.field << 16) |
            (bits << 8) | (uint32_t(options_.turnaroundCycles - 1) << 3) | response();
    e.format = makeFormat(DecodeEvent::Words16, 16);
    writer_.begin(result, e);
    if (complete(e)) {
        writer_.push(result, uint16_t(word_), e.first, e.last);
        writer_.push(result, uint16_t(word_ >> 16), e.first, e.last);
    }
    writer_.end(result, e.last);
    prefix_ = ambiguous_ = slow_ = dataFlags_ = 0;
    clocks_ = dataBits_ = highRun_ = 0;
    word_ = 0;
    // Only diagnose malformed headers at a known boundary. While hunting, a bad
    // eight-bit window may overlap the first valid request in the record.
    aligned_ = (complete(e) && !(e.flags & ParityError)) ||
               (hasAck(e) && (ack(e) == AckWait || ack(e) == AckFault));
}

void SwdDecoder::finish(uint32_t samples, ResultSet &result) {
    if (!configured_) return;
    CoincidenceQueue::Item item;
    while (queue_.pop(item, CoincidenceQueue::Pop::End)) process(item, result);
    // Without a known boundary, a short tail may just be the end of an unrelated data word.
    if (clocks_ >= RequestBits || (aligned_ && clocks_ && highRun_ != clocks_)) emit(result, DecodeEvent::Cut);
    clampToRecord(result, samples);
}
} // namespace openosc::decoding::protocols
