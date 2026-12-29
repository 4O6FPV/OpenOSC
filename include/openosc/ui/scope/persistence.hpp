#pragma once
#include "openosc/ui/scope/options.hpp"
#include <algorithm>
#include <cstddef>

namespace openosc::plot {
// The trails of a finite or infinite persistence and, for a graded channel (GitHub #85), its density
// in the same plane: a 4-bit, log-scale count a pixel of the fresh records that crossed it.
class Persistence {
public:
    void clear();
    void resize(unsigned width,unsigned height);
    bool advance(uint32_t now, uint16_t duration); // True when a trail changed (never a density plane).
    void line(unsigned channel,int x1,int y1,int x2,int y2);
    unsigned pixel(unsigned channel,unsigned x,unsigned y) const; // Remaining intensity, 0..15.
    bool hasPixels() const { return activeChannels_!=0; }
    bool hasPixels(unsigned channel) const { return channel<3 && (activeChannels_&(1U<<channel)); }
    const uint32_t *packedRow(unsigned channel,unsigned y) const; // Null for empty rows. First pixel in the low bits.
    bool infinite() const { return duration_==InfinitePersistence; }
    // One bit a pixel (three planes): an infinite persistence with no graded channel. Otherwise four.
    bool bits() const { return infinite() && !graded_; }
    // The graded channels (bit 0 CH1, bit 1 CH2): a change clears every plane (the layout may change).
    void grade(uint8_t channels, uint8_t phosphor = 0);
    bool graded(unsigned channel) const { return channel<2 && (graded_&(1U<<channel)); }
    // Phosphor uses the same packed plane for a short, trigger-aligned exposure.
    bool phosphor() const { return phosphor_ != 0; }
    bool phosphor(unsigned channel) const { return channel < 2 && (phosphor_ & (1U << channel)); }
    bool accumulates() const { return graded_ != phosphor_; }
    void clearPhosphor(unsigned channel) {
        if (phosphor(channel)) { clearPlane(channel); restartDensityClock(channel); }
    }
    unsigned beginPhosphor(unsigned channel, bool stream, uint32_t now);
    void writePhosphor(unsigned channel, unsigned word, unsigned top, unsigned bottom, uint32_t *strip, unsigned shift);
    // Density levels: 0 never crossed; a first crossing sets 2, and level n counts about 2^(n-2)
    // crossings. Each fresh record draws one gate (3..15, gate g with probability 2^-(g-2)): every
    // pixel it crosses below the gate steps up by one. So a path every record crosses climbs one
    // level each time its count doubles, and a path crossed one record in 64 stays six levels lower.
    // Each half of the history lowers every level by one (halves every count). A single crossing
    // stays for half to all of the history. Infinite: never lowered with
    // time; a plane whose peak reaches 15 has every level above 2 lowered by one at the next record
    // (ratios kept, nothing once seen lost).
    bool advanceDensity(unsigned channel, uint32_t now, uint16_t history);
    void densityRecord(uint32_t now, uint16_t history1, uint16_t history2); // Before a fresh live record's spans.
    void restartDensityClock(unsigned channel) { densityClock_ &= uint8_t(~(1U << channel)); }
    void delayDensity(uint32_t ms) { for (auto &at : densityAt_) at += ms; } // Time in HOLD ages nothing.
    void clearDensity(); // Every graded plane: a new trigger definition.
    unsigned peak(unsigned channel) const { return channel<2 ? peak_[channel] : 0; } // A plane's highest level.
    unsigned gate() const { return gate_; } // The current record's.
    static unsigned step(unsigned level,unsigned gate) { return level<gate ? std::max(level+1,2U) : level; }
    // A graded channel's fresh record: a span a column, the pixels its trace draws in that style.
    void record(unsigned channel,const Trace &trace,unsigned width,Style style);
    // One column's vertical span, its ends in either order; Missing in y1 for a column with none.
    struct Range { int16_t y1=Missing, y2=Missing; };
    void span(unsigned channel,unsigned x,int y1,int y2); // Clipped to the plot; once a column a record.
    // Columns x to x+count-1, a range each: eight columns of a packed word step together, row by row.
    void spans(unsigned channel,unsigned x,const Range *ranges,unsigned count);
    static constexpr unsigned FinitePixelsPerWord=8, InfinitePixelsPerWord=32, FirstLevel=2, TopLevel=15;
    // The bitmap's bytes, lent to a view that draws no trails and no density (the FFT waterfall,
    // GitHub #571). Its model keeps the trails empty there, so nothing else writes them; clear()
    // and resize() zero them, and leaving that view clears them before any trail is drawn.
    static constexpr size_t Capacity = MaximumWidth * MaximumHeight;
    uint8_t *lend(bool enable) {
        if (borrowed_ == enable) return nullptr;
        borrowed_ = false;
        clear();
        borrowed_ = enable;
        return enable ? reinterpret_cast<uint8_t *>(words_) : nullptr;
    }
    bool borrowed() const { return borrowed_; }
    uint8_t *bytes() { return borrowed_ ? nullptr : reinterpret_cast<uint8_t *>(words_); }
    const uint8_t *bytes() const { return borrowed_ ? nullptr : reinterpret_cast<const uint8_t *>(words_); }
    size_t byteCount() const { return borrowed_ ? 0 : sizeof words_; }
private:
    void group(unsigned channel,unsigned x,const Range *ranges,unsigned count); // Within one packed word.
    void mark(unsigned channel, unsigned x, unsigned y);
    void clearPixels();
    void clearPlane(unsigned channel);
    void ageDensity(unsigned channel,unsigned levels); // Every level down by `levels`.
    void halveDensity(unsigned channel); // Every level above FirstLevel down by one.
    template <class Change> void rewrite(unsigned channel,Change change); // Each non-empty word of a plane.
    static constexpr unsigned FiniteStride=MaximumWidth/FinitePixelsPerWord, InfiniteStride=MaximumWidth/InfinitePixelsPerWord;
    static_assert(MaximumWidth%InfinitePixelsPerWord==0, "Packed rows must start on word boundaries");
    unsigned rowOffset(unsigned channel,unsigned y) const {
        return (channel*MaximumHeight+y)*(bits() ? InfiniteStride : FiniteStride);
    }
    // Four-bit expiry never shortens retention. Its upper bound is
    // 15*ceil(duration/14) ms. Infinite persistence uses one bit per pixel in the same storage.
    static_assert(3*InfiniteStride<=2*FiniteStride, "Three infinite channels must fit in the finite bitmap");
    uint32_t words_[2*MaximumHeight*FiniteStride]{};
    static_assert(sizeof words_ == Capacity);
    uint8_t activeRows_[MaximumHeight]{};
    unsigned width_=0,height_=0;
    uint32_t tickAt_=0;
    uint16_t duration_=0;
    uint8_t activeChannels_=0;
    uint8_t graded_=0, phosphor_=0;
    bool borrowed_ = false;
    uint32_t densityAt_[2]{}, random_=0x2545f491U;
    uint8_t densityClock_=0; // A bit per channel whose density clock has started.
    uint8_t gate_=FirstLevel+1, peak_[2]{};
};
} // namespace openosc::plot
