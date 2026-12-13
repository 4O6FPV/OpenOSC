#include "openosc/decode/table_history.hpp"
#include "openosc/decode/protocols/uart.hpp"
#include <cstdio>
#include <cstring>

namespace openosc::decoding {
namespace {
// One character frame in points at the result's rate (0: unknown).
uint32_t framePoints(const ResultSet &set, const UartSettings &uart) {
    protocols::BitClock clock;
    if (!protocols::BitClock::of(set.samplesPerSecond, uart.baud, clock)) return 0;
    protocols::CharacterFormat format;
    format.dataBits = uart.dataBits; format.parity = protocols::Parity(uart.parity); format.stopHalfBits = uart.stopHalfBits;
    return clock.points(format.milliBits());
}
// Calls `f(index)` for each event of the whole messages of `set` (see TableHistory), oldest first. A
// message with a frame of idle on both sides inside the record began and ended in it: an unsure phase
// within it (after a framing error) is its rows' own status, shown as such.
template <typename F> void wholeMessages(const ResultSet &set, uint32_t frame, F &&f) {
    const unsigned count = set.count();
    const uint32_t end = set.processed < set.samples ? set.processed : set.samples;
    if (!frame) return;
    uint32_t idleFrom = 0; // The end of the previous message: the record's start for the first.
    for (unsigned i = 0; i < count;) {
        unsigned next = i + 1;
        while (next < count && set.event(next).first < set.event(next - 1).last + frame) ++next;
        const uint32_t last = set.event(next - 1).last, idleTo = next < count ? set.event(next).first : end;
        bool whole = set.event(i).first >= idleFrom + frame && idleTo >= last + frame;
        for (unsigned k = i; whole && k < next; ++k) whole = !(set.event(k).flags & (DecodeEvent::Cut | DecodeEvent::Open));
        if (whole) for (unsigned k = i; k < next; ++k) f(k);
        idleFrom = last; i = next;
    }
}
} // namespace
void TableHistory::empty() {
    if (!count_ && !cut_) return;
    head_ = count_ = latestRows_ = 0; cut_ = false;
    ++version_;
}
void TableHistory::clear() {
    empty();
    primed_ = false;
}
void TableHistory::observe(const ResultSet *shown, uint32_t revision, const UartSettings &uart) {
    if (!shown) { // Cleared: other settings or a new source. The next result is new.
        empty();
        primed_ = true; revision_ = revision;
        return;
    }
    const bool ascii = uart.ascii;
    if (shown->settingsHash() != settingsHash_ || shown->key().generation != generation_ || ascii != ascii_) {
        empty();
        settingsHash_ = shown->settingsHash(); generation_ = shown->key().generation; ascii_ = ascii;
    }
    if (!primed_) { primed_ = true; revision_ = revision; return; }
    if (revision == revision_) return;
    revision_ = revision;
    if (shown->status != DecodeStatus::Done || !shown->count()) return;
    const uint32_t frame = framePoints(*shown, uart);
    unsigned whole = 0, pushed = 0;
    wholeMessages(*shown, frame, [&](unsigned) { ++whole; });
    unsigned skip = whole > Rows ? whole - Rows : 0; // The newest Rows rows.
    wholeMessages(*shown, frame, [&](unsigned index) {
        if (skip) --skip;
        else { push(*shown, index); ++pushed; }
    });
    latest_ = revision; latestRows_ = uint8_t(pushed);
    const bool cut = whole != shown->count();
    if (pushed || cut_ != cut) ++version_;
    cut_ = cut;
}
void TableHistory::push(const ResultSet &set, unsigned index) {
    TableText::Line line;
    TableText::row(set, index, TableText::unit(set), false, line, ascii_);
    std::memcpy(text_[(head_ + count_) % Rows], line + From, Width);
    if (count_ < Rows) ++count_;
    else head_ = uint8_t((head_ + 1) % Rows);
}
void TableHistory::row(unsigned index, TableText::Line &out) const {
    std::snprintf(out, sizeof out, " %*s ", int(TableText::Time), "hist");
    std::memcpy(out + From, text_[(head_ + index) % Rows], Width);
    out[TableText::Columns] = 0;
}
} // namespace openosc::decoding
