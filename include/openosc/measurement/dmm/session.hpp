#pragma once
#if !defined(OPENOSC_LITE)
#include "openosc/measurement/dmm/charge.hpp"
#include "openosc/measurement/dmm/current_loop.hpp"
#endif
#include "openosc/measurement/dmm/display_prefix.hpp"
#include "openosc/measurement/dmm/hold.hpp"
#include "openosc/measurement/dmm/result.hpp"
#include "openosc/measurement/dmm/relative.hpp"
#include "openosc/measurement/dmm/temperature.hpp"
#include <bitset>
#include <optional>
#include <cstddef>
#include <cstring>

namespace openosc::dmm {
enum class Function : unsigned; // function.hpp
// Running statistics over valid readings since the last reset. Values are SI, so a range change
// keeps the period. Overload and other readings without a number pause it (GitHub #218).
// The trend's History is separate.
// Each value also keeps the quantum it is known to (GitHub #168: DisplayPrefix::exponent of the
// readings' Resolution): MIN and MAX their own reading's, AVG the coarsest of the period's (Unknown
// when any reading had none), so the screen never shows them finer than the readings across a range
// change. The sums stay exact.
class Statistics {
public:
    bool push(const NumericValue &value, int8_t exponent = DisplayPrefix::Unknown);
    void reset() {
        count_ = 0;
        min_ = max_ = sum_ = correction_ = 0;
        quantity_ = Quantity::Unknown;
        minimumExponent_ = maximumExponent_ = averageExponent_ = DisplayPrefix::Unknown;
    }
    uint64_t count() const { return count_; }
    double minimum() const { return min_; }
    double maximum() const { return max_; }
    double average() const { return count_ ? sum_ / count_ : 0; }
    Quantity quantity() const { return quantity_; }
    int8_t minimumExponent() const { return minimumExponent_; }
    int8_t maximumExponent() const { return maximumExponent_; }
    int8_t averageExponent() const { return averageExponent_; }

private:
    uint64_t count_ = 0;
    double min_ = 0, max_ = 0, sum_ = 0, correction_ = 0;
    Quantity quantity_ = Quantity::Unknown;
    int8_t minimumExponent_ = DisplayPrefix::Unknown, maximumExponent_ = DisplayPrefix::Unknown,
           averageExponent_ = DisplayPrefix::Unknown;
};
// MIN/MAX/AVG as the DMM screen shows them: the period's values when they are of the shown
// reading's quantity (else none), less the local REL offset (RelativeReading::offset; a controller
// REL is already in the values). One view for the screen and SCPI, no second accumulator.
struct StatisticsView {
    bool valid = false;
    uint64_t count = 0;
    double minimum = 0, maximum = 0, average = 0;
    Quantity quantity = Quantity::Unknown;
    int8_t minimumExponent = DisplayPrefix::Unknown, maximumExponent = DisplayPrefix::Unknown,
           averageExponent = DisplayPrefix::Unknown; // Statistics' quanta.
    static StatisticsView of(const Statistics &statistics, Quantity shown, double offset);
};
#if !defined(OPENOSC_LITE)
// The live trend (ui::MeterTrend): the last span() reduced to Columns time columns, the newest
// at the right. Each keeps the min/max envelope of its readings and whether an overload occurred. The
// columns are slots of absolute time (us * Columns / span), so the plot starts empty and fills from
// the right at a fixed time per column. Two floats and one bit per column keep the DTCM cost low.
// Advancing empties the slots passed, so the array holds the Columns slots ending at the newest.
// A new span (Up/Down on the trend) re-buckets what is kept:
// Preserve each interval's extrema, including when a shorter window expands it into several columns.
class History {
    struct Range {
        float minimum = 1, maximum = 0;
        bool empty() const { return minimum > maximum; }
    };

public:
    static constexpr unsigned Columns = 240;
    static constexpr unsigned SpanCount = 12, DefaultSpan = 2;
    static constexpr uint32_t SpanSeconds[SpanCount] = {10, 30, 60, 120, 300, 600, 1800, 3600, 10800, 21600, 43200, 86400};
    struct Column : Range {
        bool overload = false;
    };
    void push(double value, uint64_t timeUs);
    void overload(uint64_t timeUs);
    bool span(unsigned index); // Clamped to SpanCount; true when it changed (the columns re-bucketed).
    unsigned span() const { return span_; }
    uint64_t spanUs() const { return uint64_t(SpanSeconds[span_]) * 1000000; }
    // Column `index` (0 oldest .. Columns-1 newest) of the window ending at endUs (or at the newest
    // reading, when that is later); false without readings or OL in it.
    bool column(unsigned index, uint64_t endUs, Column &output) const;
    bool empty() const { return !any_; }
    void reset() {
        any_ = false; latestUs_ = 0; for (auto &column : columns_) column = Range{};
        overloads_.reset();
        for (auto &mark : marks_) mark = 0;
    }
    // A HOLD's marks: after one the trend's clock goes on MarkGapColumns later (gapUs) and marks the
    // gap's middle; the trend draws the mark and breaks its curve there. The last MaxMarks are kept.
    static constexpr unsigned MaxMarks = 8, MarkGapColumns = 6;
    uint64_t gapUs() const { return spanUs() * MarkGapColumns / Columns; }
    void mark(uint64_t timeUs) { marks_[nextMark_++ % MaxMarks] = timeUs + 1; }
    // Slots before this window's oldest reading take `older`'s: the same span, fed alike (GitHub #515).
    void fillOlder(const History &older);
    // Mark `index` (0..MaxMarks-1) as a column of the window ending at endUs (as column()); false: none there.
    bool markColumn(unsigned index, uint64_t endUs, unsigned &column) const {
        if (index >= MaxMarks || !marks_[index]) return false;
        const uint32_t end = slotOf(endUs > latestUs_ ? endUs : latestUs_), slot = slotOf(marks_[index] - 1);
        if (slot > end || end - slot >= Columns) return false;
        column = Columns - 1 - (end - slot);
        return true;
    }

private:
    friend class TrendArchive;
    uint32_t slotOf(uint64_t us) const { return uint32_t(us * Columns / spanUs()); }
    unsigned advance(uint64_t timeUs); // Ring index, or Columns for a reading older than the window.
    static void merge(Range &into, const Range &from);
    Range columns_[Columns]; // By slot % Columns.
    std::bitset<Columns> overloads_;
    uint64_t marks_[MaxMarks]{}; // Trend times + 1 (0: none), a ring from nextMark_.
    // The 64-bit member first and a byte-wide span: no padding between these on the device.
    uint64_t latestUs_ = 0;
    unsigned nextMark_ = 0;
    uint8_t span_ = DefaultSpan; // A SpanSeconds index (span() clamps it).
    bool any_ = false;
    static_assert(SpanCount <= 256, "span_ is one byte");
};
// Allocated only when shortening a non-empty trend. The wider ring keeps recording
// while the user looks at a fixed interval. A zero end follows the live window.
class TrendArchive {
public:
    History history;
    bool browsing() const { return endUs_ != 0; }
    bool scroll(bool earlier, uint64_t now, uint64_t span);
    void zoom(uint64_t before, uint64_t after, uint64_t now);
    uint64_t end(uint64_t now, uint64_t span) const;
    bool column(unsigned index, uint64_t end, uint64_t span, History::Column &out) const;
    bool markColumn(unsigned index, uint64_t end, uint64_t span, unsigned &column) const;

private:
    uint64_t earliestEnd(uint64_t now, uint64_t span) const;
    uint64_t endUs_ = 0;
};
#endif
// Resistance settling after an overload, bounded by the factory's (dmm_update_display 703S 0803C514 /
// 706S 0803CDB0, flag 0x20001026 / 0x20001056, counter 0x20001027 / 0x20001057: two readings after
// any OL in an Ohm unit). An overload in resistance arms it. A reading in the range of the packet
// before it is shown at once (GitHub #417): the controller hunts the range on its OL packets, so the
// first number in the range they settled on is final. A reading that arrives on a range change, or
// in no known range, is not shown, at most Skipped in a row. Continuity has no range to settle and a
// manual range does not hunt. Each overload re-arms it in full. Session clears it on a function change
// or selection, forgets the previous range when its readings go stale, and only tracks the range
// under HOLD.
class OverloadSettle {
public:
    static constexpr unsigned Skipped = 2;
    bool skip(const Result &result, bool held); // True: this reading is not shown.
    void clear() { left_ = 0; forget(); }
    void forget() { previous_ = NoRange; }
private:
    static constexpr unsigned NoRange = ~0U;
    unsigned left_ = 0, previous_ = NoRange; // previous_: the last packet's resistance range index.
};
// What the controller sends before it has measured the input of a new function or range (GitHub #181), as
// recorded on a ZT703S and a ZT706S:
// - Up to three readings of exactly 0.
// - After a step to the next range, the old range's digits with the new range's point, ten times off
//   (014.84 mV, 01.481, 00.000, 14.779; 2.2 V, 23.03, 4.5).
// They are ordinary numeric packets, so only their place and their neighbours tell them apart. The screen
// shows them like any reading. This keeps them out of what accumulates: MIN/MAX/AVG, the trend, the
// ampere-hours and the session log. It follows the packets themselves, HOLD or not: a resume, a reset, REL
// or a view of the same input (clamp, thermocouple) starts nothing.
// Range steps of V, mV, A and mA, AUTO or manual (the reading of an AUTO step can come flagged manual):
// - At most Skipped exact zeros in a row are withheld. A zero that lasts counts from the next reading on,
//   and one that agrees with the reading before the step (below a digit of the new range) at once.
// - A reading that can be the old digits (as the reading before the step; at an AUTO step also moved on to
//   the end of the range it leaves) is deferred for the next packet to decide. In the same range a zero
//   drops it, and so does a number back near the old reading when the digits, on their own scale, lie
//   between the two. Anything else makes it a real one, which goes before that packet with its own time.
// Voltage functions: the zeros that open one only stay out of the statistics.
// `rtd`: the resistance is an RTD's temperature (GitHub #641), whose range steps are judged the same way: ten
// times off is still a temperature on most sensors, and one would stay in MIN or MAX. The recordings have no
// resistance steps, and plain resistance is counted as before.
class SwitchSettle {
public:
    static constexpr unsigned Skipped = 3;
    // Count: a reading as any other. Skip: not in the statistics. Withhold: in nothing that accumulates.
    // Defer: the next packet's decision says which it is.
    enum class Verdict : uint8_t { Count, Skip, Withhold, Defer };
    struct Decision {
        Verdict verdict = Verdict::Count;  // This packet's.
        bool release = false, lost = false; // The deferred reading before it is real, or is none of the input.
    };
    Decision observe(const Result &packet, bool rtd = false);
    void forget() { *this = {}; }
private:
    // The digits agree within 1/Tolerance (1.3 % at most in the records) and are enough to compare.
    static constexpr double Tolerance = 50, MinimumCounts = 100;
    // AUTO went up at 2.303 V of 2.5 V in the report; no reading below this part of a range makes it go.
    static constexpr double NearFullScale = .75;
    static constexpr uint8_t None = 255;
    bool shifted(const Result &packet, unsigned from, bool automatic); // After a step from range `from`; fills the two below.
    bool disproved(const Result &packet) const; // The deferred reading, by a number in its range.
    double deferredSi_ = 0, digitsSi_ = 0;    // The deferred reading, as sent and on the old range's scale.
    double before_ = 0;                       // The reading before, when it was a number of this function (known_).
    uint8_t function_ = None, range_ = None;  // The last known Function and its range index.
    uint8_t zeros_ = 0;                       // Kept out in a row.
    bool waiting_ = false, opening_ = false;  // Zeros can still be false; they open a function.
    bool known_ = false, automatic_ = false, deferred_ = false; // automatic_: the last number was in AUTO.
};
class Session {
public:
    bool accept(const uint8_t *packet, size_t bytes, uint64_t timestampUs, bool functionPending = false);
    bool hold(bool enabled);
    bool held() const { return userHold_ || latest_.packetHold; }
    bool userHeld() const { return userHold_; }
    DataStatus status(uint64_t nowUs, uint64_t staleAfterUs) const;
    // Readings before nowUs are stale (an activation, a resume): the charge's run ends there too.
#if defined(OPENOSC_LITE)
    void expire(uint64_t nowUs) { freshFromUs_ = nowUs; settle_.forget(); switchSettle_.forget(); }
#else
    void expire(uint64_t nowUs) { freshFromUs_ = nowUs; interruptCharge(); settle_.forget(); switchSettle_.forget(); }
#endif
    // The last packet as decoded: its function, range, HOLD and REL flags for the commands, and the
    // raw stream (log, serial output). Settling readings (OverloadSettle) are here too.
    const Result &latest() const { return latest_; }
    const Result &live() const { return shown_; }
    // For what accumulates readings outside (the session log): the last packet's is one to take (settled), and
    // so is the one shown before it (released), which SwitchSettle deferred and this packet proved real.
    bool settled() const { return settled_; }
    bool released() const { return proved_; }
#if !defined(OPENOSC_LITE)
    const TemperatureSettings &temperatureSettings() const { return temperatureSettings_; }
    bool thermocouple() const { return thermocouple_; } // The temperature view, whichever sensor the settings name.
    void startupJunction(std::optional<int16_t> reading) { startupJunction_ = reading; }
    bool liveJunction(std::optional<int16_t> reading) {
        if (liveJunction_ == reading) return false;
        liveJunction_ = reading;
        return true;
    }
    std::optional<int16_t> mcuJunction() const {
        switch (temperatureSettings_.source) {
        case JunctionSource::McuStartup: return startupJunction_;
        case JunctionSource::McuLive: return liveJunction_;
        default: return {};
        }
    }
    // A new unit or conversion starts the reading again. A new offset (GitHub #608) shows on the last
    // reading at once, and what was kept with the old one (HOLD, REL, the statistics, the trend) restarts.
    void configureTemperature(TemperatureSettings settings, uint64_t nowUs);
    void thermocouple(bool enabled, uint64_t nowUs);
#endif
    // The selected view of the packet. Hardware commands always use Functions::identify directly.
    Function functionOf(const Result &reading) const;
#if !defined(OPENOSC_LITE)
    bool currentLoop() const { return currentLoop_; }
    void currentLoop(bool enabled, uint64_t nowUs);
    // The 4-20 mA loop's mapping (GitHub #276), for those that record the mapped value (the CSV log).
    const CurrentLoopSettings &currentLoopSettings() const { return currentLoopSettings_; }
    void configureCurrentLoop(const CurrentLoopSettings &settings) { if (settings.valid()) currentLoopSettings_ = settings; }
    // The clamp on the V jack (GitHub #741): readings of the voltage functions are its amperes from here
    // on. In one of them the last reading is converted at once, and what was kept in the old quantity
    // (HOLD, REL, the statistics and the trend) restarts.
    void configureClamp(CurrentClamp::Scale scale);
#endif
    // functionOf(), as the function of the reading's own quantity (Functions::reported).
    Function reported(const Result &reading) const;
    // What the logs record: a temperature or a clamp's current as shown, else the packet as decoded
    // (settling readings too).
#if defined(OPENOSC_LITE)
    const Result &recorded() const { return latest_; }
#else
    const Result &recorded() const {
        return shown_.primary.quantity == Quantity::Temperature || shown_.clamp.active() ? shown_ : latest_;
    }
#endif
    // The newest packet that decoded, as received (SYST:DMM:PACK?); 0 bytes before the first.
    size_t packet(const uint8_t *&data) const { data = raw_; return rawBytes_; }
    // Main digits and SCPI: the manual HOLD's reading, else the Delayed/Stable/
    // Auto snapshot, else the last reading shown (the latest but for settling ones). held() stays the
    // manual and the DMM's own HOLD only: the statistics, the trend and the log go on under a mode's
    // snapshot (docs/DMM_AUTO_HOLD.md).
#if defined(OPENOSC_LITE)
    const Result &displayed() const { return frozen_ ? held_ : shown_; }
#else
    const Result &displayed() const {
        if (frozen_) return held_;
        const Result *snapshot = detector_.captured();
        return snapshot ? *snapshot : shown_;
    }
#endif
    // What the bar, the needle and the range indicator follow (GitHub #341): the live reading while
    // only an Auto snapshot holds the digits, so a new plateau shows as it forms. The manual HOLD and
    // the DMM's own HOLD freeze them with the digits; Delayed and Stable keep their snapshot.
#if defined(OPENOSC_LITE)
    const Result &gaugeReading() const { return displayed(); }
#else
    const Result &gaugeReading() const {
        const bool autoSnapshot = detector_.captured() && detector_.settings().mode == HoldMode::Auto;
        return autoSnapshot && !frozen_ ? shown_ : displayed();
    }
#endif
#if !defined(OPENOSC_LITE)
    // The hold mode's cycle (HoldDetector): configure (cancels it), arm, cancel, service.
    void configureHold(const HoldSettings &settings) { detector_.configure(settings); }
    bool armHold(uint64_t nowUs) { return detector_.arm(nowUs); }
    void cancelHold() { detector_.cancel(); }
    void service(uint64_t nowUs) { detector_.service(nowUs); trendClock(nowUs); }
    // An accepted range command (RANGE, AUTO): a new scale, the mode's window starts again; a
    // snapshot stays (Stable/Delayed keep it, Auto compares it in SI).
    void rangeCommand() { detector_.restartWindow(); }
    const HoldDetector &holdCycle() const { return detector_; }
#endif
#if defined(OPENOSC_LITE)
    bool holding() const { return frozen_; } // Something other than the latest is shown.
#else
    bool holding() const { return frozen_ || detector_.captured(); } // Something other than the latest is shown.
#endif
    bool functionLockedByHold() const { return held() || holding(); }
    const Statistics &statistics() const { return stats_; }
#if !defined(OPENOSC_LITE)
    const History &history() const { return history_; }
#endif
    const RelativeReading &relative() const { return relative_; }
#if !defined(OPENOSC_LITE)
    // The DC current's ampere-hour counter (ChargeCounter): fed by every decoded packet, HOLD or not;
    // reset by a confirmed packet of another function and by entering or leaving the DMM (resetCharge,
    // DataAccess and the controller); interruptCharge: readings were lost (UART, framing), the charge stays.
    const ChargeCounter &charge() const { return charge_; }
    // A reading deferred before either (SwitchSettle) starts no run after it.
    void resetCharge() { charge_.reset(); deferredCut_ = true; }
    void interruptCharge() { charge_.interrupt(); deferredCut_ = true; }
#endif
    // An accepted REL command restarts the statistics, as the factory's, even when REL was already so.
    // A hold mode's cycle ends first, so REL takes the live reading as its reference, never the mode's
    // snapshot: with the live reading not valid (OL, "--.") REL is refused and the cycle, its snapshot
    // and the statistics stay as they were. Under the manual or the DMM's own HOLD, as before, the held
    // reading; REL already on needs no new reference (the statistics restart, as always).
    bool relative(bool enabled) {
#if !defined(OPENOSC_LITE)
        if (enabled && !relative_.active() && !frozen_ && detector_.active() && !shown_.primary.valid()) return false;
        detector_.cancel();
#endif
        if (enabled != relative_.active()) {
            if (enabled) { if (!relative_.capture(displayed())) return false; }
            else relative_.clear();
        }
        resetStatistics(); return true;
    }
#if !defined(OPENOSC_LITE)
    // History::SpanSeconds index. Going shorter, `spare` (lent by the caller) keeps the longer window,
    // fed on, so a longer one again shows it all (GitHub #515); released by releasedTrend.
    bool trendSpan(unsigned index, TrendArchive *spare = nullptr, uint64_t nowUs = 0);
    bool scrollTrend(bool earlier, uint64_t nowUs) {
        return kept_ && kept_->scroll(earlier, trendTime(nowUs), history_.spanUs());
    }
    bool hasKeptTrend() const { return kept_ != nullptr; }
    const TrendArchive *trendArchive() const { return kept_ && kept_->browsing() ? kept_ : nullptr; }
    bool trendKeepWanted(unsigned index) const { return index < history_.span() && !kept_ && !history_.empty(); }
    TrendArchive *releasedTrend() { TrendArchive *released = released_; released_ = nullptr; return released; }
    void dropKeptTrend() { if (kept_) { released_ = kept_; kept_ = nullptr; } } // Its memory is needed elsewhere.
    // The trend's clock: it stops under HOLD (the manual or the DMM's own) and resumes where it
    // stopped, a mark's gap later whatever the HOLD lasted, so the plot neither scrolls while held
    // nor jumps by the held time. Between HOLDs it runs with real time from its anchors (the live and
    // the trend time of the last resume); a time before the anchor (a packet stamped before the
    // resume's pass) reads the anchor, so the clock never goes back.
    uint64_t trendTime(uint64_t nowUs) const {
        if (trendPaused_) return trendAnchorUs_;
        return trendAnchorUs_ + (nowUs > liveAnchorUs_ ? nowUs - liveAnchorUs_ : 0);
    }
#endif
    void resetStatistics() {
        stats_.reset();
        deferredPast_ = true;
#if !defined(OPENOSC_LITE)
        resetTrend();
#endif
    }
    // An accepted function selection: the statistics restart, and only readings of `function`
    // (or any, once the packet time passes `untilUs`, when the selection did not take) seed them;
    // packets of the old function still in flight do not.
    void restart(Function function, uint64_t untilUs);
    // An accepted group key (a physical F1-F4): the statistics, the overload settling and a hold mode's
    // snapshot restart (the ampere-hour counter waits for the packets' function); no function is awaited (the readings of the old one still in flight count until
    // the controller's function change restarts the statistics again, as the factory's).
    void reselect();
    Function awaited() const; // The selection's target while awaited, else Unknown.
    bool awaitingFunction() const { return awaiting_; }

private:
#if !defined(OPENOSC_LITE)
    void resetTemperatureReading(uint64_t nowUs);
    void showAgain();
    Result view(const Result &packet) const; // The packet in the quantity the screen shows.
#endif
    void accumulate(const Result &reading, bool counts); // In the trend, and in the statistics when it counts.
#if !defined(OPENOSC_LITE)
    void trendClock(uint64_t nowUs) {
        // A manual HOLD that ended before this pass (both in one SCPI line) still breaks the trend.
        if (trendHoldSeen_ && !trendPaused_) trendPause(true, nowUs);
        trendHoldSeen_ = false;
        if (held() != trendPaused_) trendPause(held(), nowUs);
    }
    void trendPause(bool paused, uint64_t nowUs) {
        if (paused) trendAnchorUs_ = trendTime(nowUs); // Frozen at the HOLD's trend time.
        else { // Resumed a gap later (whole columns: the slots before and after differ), marked in its middle.
            const uint64_t gap = history_.gapUs();
            if (!history_.empty()) history_.mark(trendAnchorUs_ + gap / 2);
            if (kept_ && !kept_->history.empty()) kept_->history.mark(trendAnchorUs_ + gap / 2);
            trendAnchorUs_ += gap;
        }
        liveAnchorUs_ = nowUs;
        trendPaused_ = paused;
    }
#endif
    Result latest_, shown_, held_;
    uint8_t raw_[18]{}, rawBytes_ = 0; // Packet::Bytes.
    OverloadSettle settle_;
    SwitchSettle switchSettle_;
#if !defined(OPENOSC_LITE)
    HoldDetector detector_;
#endif
    Statistics stats_;
#if !defined(OPENOSC_LITE)
    void resetTrend() {
        history_.reset();
        dropKeptTrend();
    }
    History history_;
    ChargeCounter charge_;
#endif
    RelativeReading relative_;
#if !defined(OPENOSC_LITE)
    TemperatureSettings temperatureSettings_;
    std::optional<int16_t> startupJunction_, liveJunction_;
#endif
    // The context of the accumulated period: the last reading taken outside HOLD.
    unsigned function_ = ~0U;        // Its decoded Function (~0: none yet).
    bool functionCurrent_ = false, contextPeerRelative_ = false, contextKnown_ = false;
    Function awaited_{};
#if !defined(OPENOSC_LITE)
    // The longest window shown since (trendSpan); beside awaited_ and thermocouple_, each in an
    // alignment gap the 64-bit members below leave on the device.
    TrendArchive *kept_ = nullptr;
#endif
    uint64_t awaitUntilUs_ = 0, freshFromUs_ = 0;
#if !defined(OPENOSC_LITE)
    Quantity trendQuantity_ = Quantity::Unknown; // The trend restarts on a quantity of its own.
#endif
    uint32_t sequence_ = 0;
    bool userHold_ = false, frozen_ = false, awaiting_ = false;
#if !defined(OPENOSC_LITE)
    bool thermocouple_ = false, currentLoop_ = false;
    CurrentClamp::Scale clamp_ = CurrentClamp::Off;
    CurrentLoopSettings currentLoopSettings_;
    TrendArchive *released_ = nullptr; // Lent memory to give back (releasedTrend).
    uint64_t liveAnchorUs_ = 0, trendAnchorUs_ = 0; // trendClock: the live and trend time of the last change.
    bool trendPaused_ = false, trendHoldSeen_ = false; // trendHoldSeen_: a manual HOLD since the last trendClock.
#endif
#if defined(OPENOSC_LITE)
    bool deferredPast_ = false; // The deferred reading (shown_, SwitchSettle) is none of the period's: HOLD, or a reset since.
#else
    // The deferred reading (shown_, SwitchSettle) is none of the period's: HOLD, or a reset since. Nor of the
    // charge's run: a reset or a loss of readings since.
    bool deferredPast_ = false, deferredCut_ = false;
#endif
    bool settled_ = false, proved_ = false; // settled(), released().
};
// The controller's two-byte commands. AUTO/RANGE is the factory's KEY5 stroke (RangeStroke): NextRange
// 20 20 (press), RangeRelease 21 21 (short release), AutoRange 22 22 (hold).
enum class CommandGroup : uint8_t { Voltage, ResistanceGroup, Current, Millivolts, Milliamps,
                                  PeerHold, AutoRange, NextRange, PeerRelative, RangeRelease };
class Command {
public:
    static bool encode(CommandGroup group, uint8_t (&bytes)[2]);
};
} // namespace openosc::dmm
