#include "openosc/measurement/dmm/session.hpp"
#include "openosc/measurement/dmm/function.hpp"
#include "openosc/measurement/dmm/ranges.hpp"
#include "openosc/measurement/dmm/resolution.hpp"
#include "openosc/data/decimal.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace openosc::dmm {
#if !defined(OPENOSC_LITE)
namespace {
Result asTemperature(const Result &packet, const TemperatureSettings &settings, bool thermocouple,
                     std::optional<int16_t> mcuJunction) {
    Result result;
    result.sequence = packet.sequence;
    result.timestampUs = packet.timestampUs;
    result.packetHold = packet.packetHold;
    result.currentInput = packet.currentInput;
    result.peerRelative = !thermocouple && packet.peerRelative;
    result.primary = {0, Quantity::Temperature, DataStatus::NoReading};
    const char *unit = TemperatureUnits::unit(settings.fahrenheit);
    std::strcpy(result.unit, unit);
    std::strcpy(result.rawUnit, unit);
    std::strcpy(result.mainText, "--");
    // The sensor's own reading (mV DC for a thermocouple, resistance for an RTD), absolute: the DMM's
    // REL shows only a difference, which no curve converts.
    const Function wire = settings.rtd() ? Function::Resistance : Function::MillivoltsDc;
    const bool source = !thermocouple || (Functions::identify(packet) == wire && !packet.peerRelative);
    if (!source) return result;
    result.primary.status = packet.primary.status;
    if (!packet.primary.valid()) return result;
    double celsius = packet.primary.si;
    if (thermocouple && settings.rtd()) { // GitHub #641: the leads' resistance off, then IEC 60751.
        if (!Rtd::convertReading(packet.primary.si, Resolution::of(packet).quantum(), settings.leadOhms(),
                                 Rtd::nominalOhms(settings.sensor), celsius)) {
            result.primary.status = DataStatus::Overload;
            return result;
        }
    } else if (thermocouple) {
        const bool manual = settings.source == JunctionSource::Manual;
        if (!manual && !mcuJunction) {
            result.primary.status = DataStatus::NoReading;
            return result;
        }
        const double junction = manual ? settings.junctionCelsius() : *mcuJunction / 10.0;
        if (!Thermocouple::junctionInRange(settings.type, junction)) {
            result.primary.status = DataStatus::NoReading;
            return result;
        }
        if (!Thermocouple::convert(packet.primary.si, junction, settings.type, celsius)) {
            result.primary.status = DataStatus::Overload;
            return result;
        }
    }
    // The offset, once, on a temperature the input really gave: an overload or no reading was returned above.
    // The meter's own REL is a difference, which an offset does not change.
    if (!result.peerRelative) celsius += settings.offsetCelsius();
    result.decimals = 1;
    result.primary.si = celsius;
    const double shown = TemperatureUnits::display(celsius, unit, result.peerRelative);
    result.rawMagnitude = unsigned(std::lround(std::fabs(shown) * 10));
    Decimal::fixed(shown, result.decimals, result.mainText, sizeof result.mainText);
    return result;
}
// A voltage packet as the current of the clamp that gives it: the meter's own digits, the decimal point
// and the unit moved, nothing rounded. Another function's packet is returned as it is.
Result asClampCurrent(const Result &packet, CurrentClamp::Scale scale) {
    const auto function = Functions::identify(packet);
    NumericValue volt;
    if (scale == CurrentClamp::Off || Functions::quantity(function) != Quantity::Voltage ||
        !UnitParser::parse("1", packet.unit, volt)) return packet;
    Result result = packet;
    unsigned range = ClampReading::NoRange;
    Ranges::current(packet, &range);
    result.clamp = {scale, uint8_t(function), uint8_t(range)};
    result.primary.quantity = Quantity::Current;
    // The last digit's power of ten in amperes, then the first unit that shows it with 0 to 4 decimals. An
    // OL or dashes without a point say nothing of it: amperes.
    const bool layout = packet.decimals != 255 || packet.primary.valid();
    const int digit = int(std::lround(std::log10(volt.si))) - int(layout ? Resolution::decimals(packet) : 0) + CurrentClamp::exponent(scale);
    static constexpr struct { const char *name; int exponent; } Units[] = {{"A", 0}, {"mA", -3}, {"kA", 3}};
    const auto *unit = std::find_if(std::begin(Units), std::end(Units), [&](const auto &u) { return u.exponent >= digit && u.exponent <= digit + 4; });
    if (!layout || unit == std::end(Units)) unit = Units;
    const unsigned decimals = unsigned(std::max(0, unit->exponent - digit));
    std::strcpy(result.unit, unit->name);
    std::strcpy(result.rawUnit, unit->name);
    if (layout) result.decimals = uint8_t(decimals);
    if (!packet.primary.valid()) return result; // OL and dashes keep their text.
    char digits[sizeof result.mainText];
    unsigned count = 0;
    for (const char *c = packet.mainText; *c; ++c) if (*c >= '0' && *c <= '9') digits[count++] = *c;
    // One digit before the point; more only where they count.
    unsigned first = 0;
    while (count - first > decimals + 1 && digits[first] == '0') ++first;
    char *out = result.mainText;
    if (packet.mainText[0] == '-') *out++ = '-';
    const unsigned kept = count - first, zeros = kept > decimals ? 0 : decimals + 1 - kept;
    for (unsigned i = 0; i < zeros + kept; ++i) {
        if (decimals && i + decimals == zeros + kept) *out++ = '.';
        *out++ = i < zeros ? '0' : digits[first + i - zeros];
    }
    *out = 0;
    UnitParser::parse(result.mainText, result.unit, result.primary);
    return result;
}
}

void Session::resetTemperatureReading(uint64_t nowUs) {
    userHold_ = frozen_ = false;
    relative_.clear();
    reselect();
    expire(nowUs);
    shown_ = (thermocouple_ || latest_.primary.quantity == Quantity::Temperature)
                 ? asTemperature(Result{}, temperatureSettings_, true, mcuJunction()) : Result{};
    shown_.primary.status = DataStatus::NoData;
}
void Session::configureTemperature(TemperatureSettings settings, uint64_t nowUs) {
    if (!settings.valid()) return;
    const bool changed = settings.fahrenheit != temperatureSettings_.fahrenheit ||
        (thermocouple_ && !settings.sameConversion(temperatureSettings_));
    const bool offset = settings.offsetDeciC != temperatureSettings_.offsetDeciC;
    temperatureSettings_ = settings;
    if (thermocouple_ && !settings.configured()) { thermocouple(false, nowUs); return; }
    if (!thermocouple_ && shown_.primary.quantity != Quantity::Temperature) return;
    if (changed) resetTemperatureReading(nowUs);
    else if (offset && shown_.sequence) showAgain(); // Without a packet yet there is nothing to move.
}
// The last packet at once in the view it has now. What was kept of the view before restarts: HOLD, REL, the
// statistics and the trend.
void Session::showAgain() {
    userHold_ = frozen_ = false;
    relative_.clear();
    reselect();
    shown_ = view(latest_);
}
void Session::thermocouple(bool enabled, uint64_t nowUs) {
    if (enabled == thermocouple_ || (enabled && !temperatureSettings_.configured())) return;
    if (enabled) currentLoop_ = false;
    thermocouple_ = enabled;
    resetTemperatureReading(nowUs);
}
Result Session::view(const Result &packet) const {
    if (thermocouple_ || packet.primary.quantity == Quantity::Temperature)
        return asTemperature(packet, temperatureSettings_, thermocouple_, mcuJunction());
    return asClampCurrent(packet, clamp_);
}
void Session::configureClamp(CurrentClamp::Scale scale) {
    if (scale >= CurrentClamp::Count || scale == clamp_) return;
    clamp_ = scale;
    if (thermocouple_ || Functions::quantity(Functions::identify(latest_)) != Quantity::Voltage) return;
    showAgain();
}
#endif
Function Session::reported(const Result &reading) const { return Functions::reported(reading, functionOf(reading)); }
Function Session::functionOf(const Result &reading) const {
#if defined(OPENOSC_LITE)
    return Functions::identify(reading);
#else
    if (thermocouple_) return Function::Temperature;
    const auto physical = Functions::identify(reading);
    return currentLoop_ && physical == Function::MilliampsDc ? Function::CurrentLoop : physical;
#endif
}
#if !defined(OPENOSC_LITE)
void Session::currentLoop(bool enabled, uint64_t nowUs) {
    if (enabled == currentLoop_) return;
    currentLoop_ = enabled;
    if (enabled && thermocouple_) {
        thermocouple_ = false;
        resetTemperatureReading(nowUs);
        return;
    }
    userHold_ = frozen_ = false;
    relative_.clear();
    reselect();
}

void History::merge(Range &into, const Range &from) {
    if (into.empty()) { into = from; return; }
    into.minimum = std::min(into.minimum, from.minimum);
    into.maximum = std::max(into.maximum, from.maximum);
}
unsigned History::advance(uint64_t timeUs) {
    const uint32_t slot = slotOf(timeUs), latest = slotOf(latestUs_);
    if (any_ && slot + Columns <= latest) return Columns; // Older than the window.
    // A newer slot: the slots passed since the newest reading have none of their own yet.
    if (any_ && slot > latest) {
        for (uint32_t k = 0; k < std::min<uint32_t>(slot - latest, Columns); ++k) {
            const unsigned index = (slot - k) % Columns;
            columns_[index] = Range{};
            overloads_[index] = false;
        }
    }
    if (!any_ || timeUs > latestUs_) latestUs_ = timeUs;
    any_ = true;
    return slot % Columns;
}
void History::push(double value, uint64_t timeUs) {
    if (!std::isfinite(value)) return;
    const auto index = advance(timeUs);
    if (index == Columns) return;
    const float reading = float(value);
    merge(columns_[index], {reading, reading});
}
void History::overload(uint64_t timeUs) {
    if (!any_) return; // Before the first reading there is no curve to break.
    const auto index = advance(timeUs);
    if (index != Columns) overloads_[index] = true;
}
bool History::span(unsigned index) {
    if (index >= SpanCount) index = SpanCount - 1;
    if (index == span_) return false;
    Range previous[Columns]; // About 2 KiB of stack, only for the key press: not kept in DTCM.
    std::copy(std::begin(columns_), std::end(columns_), std::begin(previous));
    const auto previousOverloads = overloads_;
    const uint64_t before = spanUs();
    const uint32_t oldLatest = slotOf(latestUs_);
    span_ = uint8_t(index); // Clamped above.
    for (auto &column : columns_) column = Range{};
    overloads_.reset();
    if (!any_) return true;
    const uint32_t latest = slotOf(latestUs_);
    const uint32_t first = latest + 1 >= Columns ? latest + 1 - Columns : 0;
    uint32_t oldest = UINT32_MAX; // The first new slot with readings.
    for (unsigned i = 0; i < Columns; ++i) {
        if (oldLatest + i < Columns - 1) continue; // Before time 0.
        const uint32_t old = oldLatest + i - (Columns - 1);
        const auto &column = previous[old % Columns];
        const bool overload = previousOverloads[old % Columns], valid = !column.empty();
        if (!valid && !overload) continue;
        // The old column's time [start, end), within the readings kept, in new slots.
        const uint64_t start = uint64_t(old) * before / Columns, end = (uint64_t(old) + 1) * before / Columns;
        // The original interval is the finest known time for both extrema (#583).
        uint32_t from = slotOf(start), to = slotOf((end > start ? end : start + 1) - 1);
        if (to > latest) to = latest;
        if (from < first) from = first;
        for (uint32_t slot = from; slot <= to; ++slot) {
            const unsigned index = slot % Columns;
            if (overload) overloads_[index] = true;
            if (valid) {
                merge(columns_[index], column);
                oldest = std::min(oldest, slot);
            }
        }
    }
    any_ = oldest != UINT32_MAX || overloads_.any();
    if (!any_) latestUs_ = 0;
    // A HOLD mark with no curve left before it is dropped too (it does not come back on a longer span).
    for (auto &mark : marks_)
        if (mark && slotOf(mark - 1) <= oldest) mark = 0;
    return true;
}
uint64_t TrendArchive::earliestEnd(uint64_t now, uint64_t span) const {
    if (history.empty()) return now;
    const uint32_t latest = history.slotOf(history.latestUs_);
    const uint32_t first = latest >= History::Columns ? latest - History::Columns + 1 : 0;
    for (uint32_t slot = first; slot <= latest; ++slot) {
        const auto at = slot % History::Columns;
        if (history.columns_[at].empty() && !history.overloads_[at]) continue;
        return std::min(now, uint64_t(slot) * history.spanUs() / History::Columns + span);
    }
    return now;
}
uint64_t TrendArchive::end(uint64_t now, uint64_t span) const {
    return browsing() ? std::clamp(endUs_, earliestEnd(now, span), now) : now;
}
bool TrendArchive::scroll(bool earlier, uint64_t now, uint64_t span) {
    if (!earlier && !browsing()) return false;
    const auto first = earliestEnd(now, span);
    if (!browsing() && first == now) return false;
    const auto current = browsing() ? std::clamp(endUs_, first, now) : now;
    const auto step = std::max(span / 2, history.spanUs() / History::Columns);
    if (earlier && current == first) return false;
    if (earlier) endUs_ = current - std::min(step, current - first);
    else endUs_ = now - current <= step ? 0 : current + step;
    return true;
}
void TrendArchive::zoom(uint64_t before, uint64_t after, uint64_t now) {
    if (!browsing()) return;
    const auto right = end(now, before);
    if (right < before) { endUs_ = 0; return; }
    const uint64_t middle = right - before / 2;
    endUs_ = middle + after / 2 >= now ? 0 : std::max(middle + after / 2, earliestEnd(now, after));
}
// A zoom cannot recover the original samples. Show the full min/max envelope of each
// retained time bucket across its width so a short glitch survives magnification.
bool TrendArchive::column(unsigned index, uint64_t end, uint64_t span, History::Column &out) const {
    if (index >= History::Columns || history.empty() || !span || span > history.spanUs()) return false;
    const auto right = end * History::Columns + uint64_t(index) * span;
    if (right < span * History::Columns) return false;
    const auto begin = right - span * History::Columns;
    const auto latest = history.slotOf(history.latestUs_);
    const auto width = history.spanUs();
    out = {};
    for (auto slot = begin / width; slot <= (begin + span - 1) / width; ++slot) {
        if (slot > latest || latest - slot >= History::Columns) continue;
        const auto at = slot % History::Columns;
        const auto &values = history.columns_[at];
        if (!values.empty()) History::merge(out, values);
        out.overload |= history.overloads_[at];
    }
    return !out.empty() || out.overload;
}
bool TrendArchive::markColumn(unsigned index, uint64_t end, uint64_t span, unsigned &column) const {
    if (index >= History::MaxMarks || !history.marks_[index]) return false;
    const auto mark = history.marks_[index] - 1;
    if (mark > end || end - mark >= span) return false;
    column = History::Columns - 1 - unsigned((end - mark) * History::Columns / span);
    return true;
}
bool Session::trendSpan(unsigned index, TrendArchive *spare, uint64_t nowUs) {
    if (spare && trendKeepWanted(index)) { spare->history = history_; kept_ = spare; }
    if (kept_ && index >= kept_->history.span()) { // Back to the kept window or longer: all of it again.
        history_ = kept_->history;
        released_ = kept_;
        kept_ = nullptr;
        history_.span(index);
        return true;
    }
    if (kept_ && index != history_.span()) kept_->zoom(history_.spanUs(), uint64_t(History::SpanSeconds[index]) * 1000000, trendTime(nowUs));
    const bool longer = kept_ && index > history_.span(), changed = history_.span(index);
    if (longer) { // Still shorter than the kept window: its older readings fill in.
        History older = kept_->history;
        older.span(index);
        history_.fillOlder(older);
    }
    return changed;
}
void History::fillOlder(const History &older) {
    if (!older.any_ || older.span_ != span_) return;
    if (!any_) { *this = older; return; }
    const uint32_t latest = slotOf(latestUs_), first = latest + 1 >= Columns ? latest + 1 - Columns : 0;
    uint32_t oldest = first;
    while (oldest <= latest && columns_[oldest % Columns].empty() && !overloads_[oldest % Columns]) ++oldest;
    for (uint32_t slot = first; slot < oldest; ++slot) {
        columns_[slot % Columns] = older.columns_[slot % Columns];
        overloads_[slot % Columns] = older.overloads_[slot % Columns];
    }
    if (oldest <= latest) { // The one column both fed: its earlier readings and OL too; the newer ones stay exact.
        const unsigned index = oldest % Columns;
        if (!older.columns_[index].empty()) merge(columns_[index], older.columns_[index]);
        if (older.overloads_[index]) overloads_[index] = true;
    }
    for (const auto mark : older.marks_)
        if (mark && slotOf(mark - 1) >= first && slotOf(mark - 1) < oldest) this->mark(mark - 1);
}
bool History::column(unsigned index, uint64_t endUs, Column &output) const {
    if (!any_ || index >= Columns) return false;
    const uint32_t latest = slotOf(latestUs_), end = slotOf(endUs > latestUs_ ? endUs : latestUs_);
    if (end + index < Columns - 1) return false; // Before time 0.
    const uint32_t slot = end + index - (Columns - 1);
    // Newer than the newest reading, or older than the slots kept.
    if (slot > latest || slot + Columns <= latest) return false;
    const unsigned at = slot % Columns;
    const auto &column = columns_[at];
    const bool overload = overloads_[at];
    if (column.empty() && !overload) return false;
    output = {column, overload};
    return true;
}
#endif
bool OverloadSettle::skip(const Result &result, bool held) {
    const bool resistance = result.kind == Kind::Resistance && result.primary.quantity == Quantity::Resistance;
    unsigned range = NoRange;
    if (!resistance || !Ranges::current(result, &range)) range = NoRange;
    const bool settled = range != NoRange && range == previous_;
    previous_ = range;
    if (!resistance || held) return false;
    if (result.primary.status == DataStatus::Overload) { left_ = Skipped; return false; }
    if (!left_) return false;
    // A manual range does not hunt, and the range the last packet settled on holds: shown at once.
    if (result.range == RangeMode::Manual || settled) { left_ = 0; return false; }
    --left_;
    return true;
}
bool SwitchSettle::shifted(const Result &packet, unsigned from, bool automatic) {
    // Neighbours in the voltage and current tables are one decimal apart, the higher one the coarser.
    const bool up = range_ > from;
    if (!known_ || (up ? range_ - from : from - range_) != 1 || packet.peerRelative ||
        std::signbit(before_) != std::signbit(packet.primary.si)) return false;
    const double digits = up ? packet.primary.si / 10 : packet.primary.si * 10;
    const double quantum = Resolution::of(packet).quantum() * (up ? .1 : 10); // The old range's.
    if (packet.rawMagnitude < MinimumCounts || std::fabs(before_) < (MinimumCounts - .5) * quantum) return false;
    const double moved = std::fabs(digits) - std::fabs(before_);
    if (std::fabs(moved) * Tolerance > std::fabs(before_)) {
        // AUTO leaves a range because its reading passed the end: the digits have moved there, that way only.
        unsigned count = 0;
        const auto *ranges = Ranges::list(Functions::identify(packet), count);
        const double size = std::fabs(digits);
        if (!automatic || (moved > 0) != up || (up ? size < NearFullScale * ranges[from].maximumSi : size > ranges[range_].maximumSi)) return false;
    }
    deferredSi_ = packet.primary.si;
    digitsSi_ = digits;
    return true;
}
bool SwitchSettle::disproved(const Result &packet) const {
    const double now = std::fabs(packet.primary.si), before = std::fabs(before_), digits = std::fabs(digitsSi_), sent = std::fabs(deferredSi_);
    if (packet.peerRelative) return false;
    if (packet.primary.si == 0) return true;
    if (std::signbit(packet.primary.si) != std::signbit(deferredSi_)) return false;
    // Nearer to the digits' own scale than to the reading as sent, by ratio.
    if (sent > digits ? now * now >= digits * sent : now * now <= digits * sent) return false;
    return digits * (1 + 1 / Tolerance) >= std::min(before, now) && digits * (1 - 1 / Tolerance) <= std::max(before, now);
}
SwitchSettle::Decision SwitchSettle::observe(const Result &packet, bool rtd) {
    Decision decision;
    const auto settle = [&](bool real) { // The deferred reading's fate.
        if (!deferred_) return;
        deferred_ = false;
        decision.release = real;
        decision.lost = !real;
        if (real) before_ = deferredSi_;
    };
    const auto function = Functions::identify(packet);
    if (function == Function::Unknown) { settle(true); return decision; }
    unsigned index = None;
    Ranges::current(packet, &index);
    const unsigned from = range_;
    const bool switched = function_ != None && unsigned(function) != function_;
    const bool ranged = !switched && index != None && range_ != None && index != range_;
    if (switched || index != None) range_ = uint8_t(index);
    function_ = uint8_t(function);
    const auto quantity = Functions::quantity(function);
    const bool stepped = ranged && (quantity == Quantity::Voltage || quantity == Quantity::Current || (rtd && quantity == Quantity::Resistance));
    if (switched || ranged) {
        settle(true); // Nothing in its range has spoken against it.
        if (switched) known_ = false;
        if (switched || opening_) zeros_ = 0; // Else one limit for the zeros in a row, however often the range changes.
        opening_ = switched;
        waiting_ = switched ? quantity == Quantity::Voltage : stepped;
    }
    if (!packet.primary.valid()) { // No number: the zeros may follow, nothing compares across it.
        settle(true);
        known_ = false;
        return decision;
    }
    const bool automatic = automatic_ || packet.range == RangeMode::Auto;
    automatic_ = packet.range == RangeMode::Auto;
    if (stepped && packet.primary.si != 0 && shifted(packet, from, automatic)) {
        waiting_ = false;
        deferred_ = true;
        decision.verdict = Verdict::Defer;
        return decision;
    }
    if (deferred_) settle(index == None || !disproved(packet));
    // Under the controller's REL a zero is the reference itself.
    if (packet.primary.si == 0 && !packet.peerRelative) {
        const bool agrees = known_ && std::fabs(before_) < Resolution::of(packet).quantum();
        if ((waiting_ || decision.lost) && zeros_ < Skipped && !agrees) {
            ++zeros_;
            waiting_ = true;
            decision.verdict = opening_ ? Verdict::Skip : Verdict::Withhold;
            return decision;
        }
    }
    waiting_ = false;
    zeros_ = 0;
    before_ = packet.primary.si;
    known_ = !packet.peerRelative;
    return decision;
}
void Session::accumulate(const Result &reading, bool counts) {
#if defined(OPENOSC_LITE)
    if (counts) stats_.push(reading.primary, DisplayPrefix::exponent(Resolution::of(reading).quantum()));
#else
    if (counts && !stats_.push(reading.primary, DisplayPrefix::exponent(Resolution::of(reading).quantum()))) return;
    history_.push(reading.primary.si, trendTime(reading.timestampUs));
    if (kept_) kept_->history.push(reading.primary.si, trendTime(reading.timestampUs));
#endif
}
void Session::reselect() {
    resetStatistics(); // The charge stays: only a confirmed packet of another function resets it.
    settle_.clear();
#if !defined(OPENOSC_LITE)
    detector_.reselect(); // The old function's snapshot and window go with the selection.
#endif
    awaiting_ = false;
}
Function Session::awaited() const { return awaiting_ ? awaited_ : Function::Unknown; }
void Session::restart(Function function, uint64_t untilUs) {
    reselect();
#if !defined(OPENOSC_LITE)
    if (!charge_.counting(function)) interruptCharge(); // Another function is awaited: no interval across the change.
#endif
    awaited_ = function;
    awaitUntilUs_ = untilUs;
    awaiting_ = true;
}
bool Session::accept(const uint8_t *packet, size_t bytes, uint64_t timestampUs, bool functionPending) {
    Result candidate;
    if (!Decoder::decode(packet, bytes, candidate)) {
#if !defined(OPENOSC_LITE)
        interruptCharge(); // A reading was lost: no interval across it.
#endif
        return false; // Nothing else changes.
    }
    candidate.timestampUs = timestampUs;
    candidate.sequence = ++sequence_;
    rawBytes_ = uint8_t(bytes < sizeof raw_ ? bytes : sizeof raw_);
    std::memcpy(raw_, packet, rawBytes_);
    using Verdict = SwitchSettle::Verdict;
#if defined(OPENOSC_LITE)
    const auto decision = switchSettle_.observe(candidate);
#else
    const auto decision = switchSettle_.observe(candidate, thermocouple_ && temperatureSettings_.rtd());
#endif
    const auto verdict = decision.verdict;
    const bool settled = verdict == Verdict::Count || verdict == Verdict::Skip;
    settled_ = false;
    // The deferred reading, still the one shown, was taken before this packet: it goes before any change below.
    proved_ = decision.release;
#if !defined(OPENOSC_LITE)
    if (proved_ && !deferredCut_) charge_.observe(shown_, shown_.timestampUs, true);
#endif
    if (proved_ && !deferredPast_) accumulate(shown_, true);
#if !defined(OPENOSC_LITE)
    if (decision.lost || verdict == Verdict::Withhold) interruptCharge(); // It was no current: no interval across it.
#endif
    latest_ = candidate;
#if !defined(OPENOSC_LITE)
    trendClock(timestampUs); // The DMM's own HOLD starts or ends with this packet.
    // Keep the wire result for DMM command confirmation. The rest of the session works in the
    // displayed quantity: HOLD, REL, statistics and history see the temperature of a thermocouple and
    // the amperes of a current clamp.
    candidate = view(latest_);
#endif
    // The hold mode sees the packet in the context it settles (before HOLD's stop: a mode's cycle never
    // freezes with the display). While a function command is in flight the hold window cannot use
    // this reading. A local REL that this packet's function change clears does not apply to it.
    // Clear the software 4-20 mA overlay once a settled packet confirms the meter left mA DC.
    const auto function = functionOf(candidate);
#if !defined(OPENOSC_LITE)
    if (currentLoop_ && !awaiting_ && (!candidate.currentInput || (function != Function::Unknown && function != Function::CurrentLoop)))
        currentLoop_ = false;
#endif
    const bool known = function != Function::Unknown;
    const bool functionChanged = known && function_ != ~0U && (unsigned(function) != function_ || candidate.currentInput != functionCurrent_);
    const bool settles = (known && function == awaited_) || timestampUs >= awaitUntilUs_;
#if defined(OPENOSC_LITE)
    if (verdict == Verdict::Defer) deferredPast_ = true; // Until it is known to be one of the period.
#else
    // The charge reads the packet itself: the manual HOLD, the hold modes and the local REL only change
    // what is shown. A selection not yet confirmed is not integrated.
    const bool confirmed = !awaiting_ || settles;
    if (settled) charge_.observe(candidate, timestampUs, confirmed);
    if (verdict == Verdict::Defer) {
        deferredPast_ = true; // Until it is known to be one of the period.
        deferredCut_ = false;
        if (!confirmed) interruptCharge();
    }
#endif
    // After a resistance overload, settling readings are skipped: nothing below sees them (display, hold
    // mode, statistics, trend). Under HOLD the settling waits, as the factory decodes nothing then. An RTD's
    // temperature is shown at once all the same: its settling readings only stay out of what accumulates.
    if (functionChanged) settle_.clear();
    const bool settling = settle_.skip(latest_, userHold_ || candidate.packetHold);
#if defined(OPENOSC_LITE)
    if (settling) return true;
#else
    if (settling && !thermocouple_) return true;
#endif
    shown_ = candidate; // At once, whatever the verdict: only what accumulates waits for settled readings.
    settled_ = settled && !settling;
#if !defined(OPENOSC_LITE)
    detector_.observe(candidate, {relative_.active() && !functionChanged, candidate.packetHold,
                                  functionPending || (awaiting_ && !settles)});
#endif
    if (held()) {
        if (!frozen_) {
            held_ = candidate;
            frozen_ = true;
        }
        return true;
    }
    frozen_ = false;
    // The context of the accumulated readings, compared only here: under HOLD nothing accumulates,
    // so a reading of another function or REL state that arrives then restarts the period on
    // resume, not while the held display still shows the old one. Function: V, mV, A, mA/uA (DC
    // or AC each), resistance, continuity, diode (kind 5 and 7 alike), capacitance.
    const bool changed = functionChanged || (contextKnown_ && candidate.peerRelative != contextPeerRelative_);
    if (changed) { relative_.clear(); resetStatistics(); }
    if (known) { function_ = unsigned(function); functionCurrent_ = candidate.currentInput; }
    contextPeerRelative_ = candidate.peerRelative; contextKnown_ = true;
    // After a selection, the first reading of the selected function (or the selector's deadline) seeds.
    if (awaiting_ && settles) awaiting_ = false;
    if (awaiting_) return true;
    // OL breaks the trend curve. The next valid reading in this context continues the statistics
    // (GitHub #218). Other invalid readings, including the "--." placeholder, are skipped.
#if !defined(OPENOSC_LITE)
    if (candidate.primary.status == DataStatus::Overload) {
        history_.overload(trendTime(timestampUs));
        if (kept_) kept_->history.overload(trendTime(timestampUs));
    }
#endif
    if (!candidate.primary.valid()) return true;
#if !defined(OPENOSC_LITE)
    if (trendQuantity_ != candidate.primary.quantity) { resetTrend(); trendQuantity_ = candidate.primary.quantity; }
#endif
    if (verdict == Verdict::Defer) deferredPast_ = false;
    // A thermocouple's starting zero is its junction's temperature.
#if defined(OPENOSC_LITE)
    if (settled_) accumulate(candidate, verdict == Verdict::Count);
#else
    if (settled_) accumulate(candidate, verdict == Verdict::Count || thermocouple_);
#endif
    return true;
}
bool Session::hold(bool enabled) {
    if (enabled && !shown_.primary.valid())
        return false;
#if !defined(OPENOSC_LITE)
    if (enabled) detector_.cancel(); // One HOLD at a time: the manual one ends a mode's cycle.
#endif
    userHold_ = enabled;
#if !defined(OPENOSC_LITE)
    trendHoldSeen_ = trendHoldSeen_ || enabled;
#endif
    if (enabled && !frozen_) {
        held_ = shown_;
        frozen_ = true;
    }
    if (!held())
        frozen_ = false;
    return true;
}
DataStatus Session::status(uint64_t nowUs, uint64_t staleAfterUs) const {
    if (!sequence_)
        return DataStatus::NoData;
    if (nowUs < latest_.timestampUs || nowUs - latest_.timestampUs > staleAfterUs || latest_.timestampUs < freshFromUs_)
        return DataStatus::Stale;
    return displayed().primary.status;
}
bool Command::encode(CommandGroup group, uint8_t (&bytes)[2]) {
    static constexpr uint8_t codes[] = {0x50, 0x40, 0x80, 0x60, 0x90, 0x10, 0x22, 0x20, 0x30, 0x21};
    const unsigned index = static_cast<unsigned>(group);
    if (index >= sizeof codes)
        return false;
    bytes[0] = bytes[1] = codes[index];
    return true;
}
} // namespace openosc::dmm
