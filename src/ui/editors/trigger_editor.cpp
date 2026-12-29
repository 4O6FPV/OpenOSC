#include "openosc/ui/editors/trigger_editor.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/scope/format.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace openosc::ui {
using scope::TriggerCondition;
using scope::TriggerType;
bool TriggerEditor::midpoint(const scope::FrameView &frame, scope::Channel channel, double &code) {
    const unsigned source = unsigned(channel);
    if (source >= 2) return false;
    scope::SignalBand bands[2];
    const auto &band=bands[source];
    if (!scope::SignalBands::measure(frame,bands) || !band.valid) return false;
    code = (int(band.low) + band.high) * .5;
    const auto &m = frame.metadata().channels[source];
    // The quantized extrema each resolve to a code. Within half a code, a
    // band straddling the calibrated zero is consistent with a centered signal.
    if (m.calibrated && band.low <= m.zeroCode && m.zeroCode <= band.high && std::abs(code - m.zeroCode) <= .5)
        code = m.zeroCode;
    return true;
}
TriggerEditor::Page TriggerEditor::page() const {
#if defined(OPENOSC_LITE)
    return page_ == Page::Timing && settings_.qualified() ? Page::Timing : Page::Root;
#else
    const bool video = settings_.type == TriggerType::Video;
    if (page_ == Page::Video && video) return Page::Video;
    return page_ == Page::Timing && settings_.qualified() && !video ? Page::Timing : Page::Root;
#endif
}
const char *TriggerEditor::title() const {
    const auto shown = page();
#if defined(OPENOSC_LITE)
    return tr(shown == Page::Timing ? TextId::ScopeTriggerTiming : TextId::TriggerTitle);
#else
    return tr(shown == Page::Timing ? TextId::ScopeTriggerTiming : shown == Page::Video ? TextId::TriggerVideo : TextId::TriggerTitle);
#endif
}
unsigned TriggerEditor::rows(Field (&out)[Fields]) const {
    unsigned n = 0;
#if !defined(OPENOSC_LITE)
    const bool video = settings_.type == TriggerType::Video;
#endif
    switch (page()) {
#if defined(OPENOSC_LITE)
    case Page::Video: break;
#else
    case Page::Video:
        out[n++] = Standard; out[n++] = Event;
        if (settings_.videoEvent == scope::VideoEvent::Line) out[n++] = VideoLine;
        return n;
#endif
    case Page::Timing: {
        out[n++] = Condition;
        const auto c = settings_.condition;
        if (c == TriggerCondition::Greater || windowed()) out[n++] = Lower;
        if (c == TriggerCondition::Less || windowed()) out[n++] = Upper;
        return n;
    }
    case Page::Root: break;
    }
    for (const Field f : {Source, Type, Slope, Level}) out[n++] = f;
#if defined(OPENOSC_LITE)
    if (settings_.twoLevels()) out[n++] = Level2; // The band's two ends stay together.
#else
    if (!video && settings_.twoLevels()) out[n++] = Level2; // The band's two ends stay together.
#endif
    for (const Field f : {Midpoint, Mode, Reject, Holdoff, Pretrigger, Center, Rearm}) out[n++] = f;
#if defined(OPENOSC_LITE)
    if (settings_.qualified()) out[n++] = Timing;
#else
    if (video) out[n++] = Video;
    else if (settings_.qualified()) out[n++] = Timing;
#endif
    return n;
}
unsigned TriggerEditor::count() const { Field shown[Fields]; return rows(shown); }
TriggerEditor::Field TriggerEditor::field(unsigned row) const {
    Field shown[Fields];
    return row < rows(shown) ? shown[row] : Fields;
}
unsigned TriggerEditor::row(Field f) const {
    Field shown[Fields];
    const unsigned n = rows(shown);
    for (unsigned r = 0; r < n; ++r) if (shown[r] == f) return r;
    return n;
}
bool TriggerEditor::primary(Field f) const {
    return !settings_.twoLevels() || (f == Level) == (settings_.level >= settings_.level2);
}
int16_t &TriggerEditor::levelField(Field f) { return primary(f) ? settings_.level : settings_.level2; }
int16_t TriggerEditor::levelValue(Field f) const { return primary(f) ? settings_.level : settings_.level2; }
PropertyKind TriggerEditor::kind(unsigned row) const {
    switch (field(row)) {
    case Level: case Level2: case Pretrigger: case Lower: case Upper: case VideoLine: case Holdoff: return PropertyKind::Number;
    case Center: case Midpoint: case Rearm: return PropertyKind::Action;
    case Timing: case Video: return PropertyKind::Page;
    case Reject: return PropertyKind::Toggle;
    default: return PropertyKind::Choice;
    }
}
TextId TriggerEditor::label(unsigned row) const {
    static constexpr TextId names[] = {TextId::TriggerType, TextId::TriggerSource, TextId::TriggerEdge, TextId::Level, TextId::Mode,
                                       TextId::TriggerPretrigger, TextId::TriggerCenter, TextId::TriggerNoiseReject, TextId::AnalyzeTriggerMidpoint,
                                       TextId::TriggerLowLevel, TextId::TriggerTime, TextId::TriggerLowerLimit, TextId::TriggerUpperLimit,
                                       TextId::TriggerVideoStandard, TextId::TriggerVideoEvent, TextId::TriggerVideoLine,
                                       TextId::TriggerHoldoff, TextId::AnalyzeRearmSingle, TextId::ScopeTriggerTiming, TextId::TriggerVideo};
    static_assert(sizeof names / sizeof *names == Fields);
    const Field f = field(row);
    if (f == Slope && settings_.qualified()) return settings_.type == TriggerType::Transition ? TextId::TriggerSlope : TextId::TriggerPolarity;
    if (f == Level && settings_.twoLevels()) return TextId::TriggerHighLevel;
    return f < Fields ? names[f] : TextId::Count;
}
bool TriggerEditor::raw(unsigned row) const {
    const Field f = field(row);
    return (f == Level || f == Level2) && !calibration_[unsigned(settings_.channel)].calibrated;
}
TextId TriggerEditor::nameId(unsigned row) const { return raw(row) ? TextId::Count : label(row); } // A raw level: name().
void TriggerEditor::name(unsigned row, char *output, size_t capacity) const {
    if (raw(row)) i18n::format<TextId::TriggerRawLevel>(output, capacity, tr(label(row)));
    else PropertyList::name(row, output, capacity);
}
unsigned TriggerEditor::options(unsigned row) const {
    switch (field(row)) {
    case Source: case Slope: case Reject: return 2;
    case Mode: return 3;
#if defined(OPENOSC_LITE)
    case Type: return unsigned(TriggerType::Video);
#else
    case Type: return 5;
    case Standard: return 2;
    case Event: return 5;
#endif
    case Condition: return settings_.type == TriggerType::Runt ? 5 : 4; // Any: a runt of any width.
    default: return 0;
    }
}
unsigned TriggerEditor::option(unsigned row) const {
    switch (field(row)) {
    case Source: return unsigned(settings_.channel);
    case Slope: return unsigned(settings_.edge);
    case Mode: return unsigned(settings_.mode);
    case Reject: return unsigned(settings_.reject);
    case Type: return unsigned(settings_.type);
#if !defined(OPENOSC_LITE)
    case Standard: return unsigned(settings_.videoStandard);
    case Event: return unsigned(settings_.videoEvent);
#endif
    case Condition: {
        const unsigned c = unsigned(settings_.condition);
        return (c + 4) % 5; // Any is displayed when sent over SCPI, and selectable for Runt.
    }
    default: return 0;
    }
}
TextId TriggerEditor::conditionName(unsigned index) {
    static constexpr TextId conditions[] = {TextId::TriggerLessThan, TextId::TriggerMoreThan, TextId::TriggerBetween, TextId::TriggerOutside,
                                            TextId::TriggerAny};
    return index < 5 ? conditions[index] : TextId::Count;
}
TextId TriggerEditor::modeName(scope::TriggerMode mode) {
    static constexpr TextId modes[] = {TextId::Auto, TextId::TriggerNormal, TextId::TriggerSingle};
    return modes[unsigned(mode)];
}
void TriggerEditor::optionName(unsigned row, unsigned index, char *output, size_t capacity) const {
#if defined(OPENOSC_LITE)
    static constexpr TextId types[] = {TextId::TriggerEdge, TextId::TriggerPulseWidth, TextId::TriggerRunt, TextId::TriggerTransition};
#else
    static constexpr TextId types[] = {TextId::TriggerEdge, TextId::TriggerPulseWidth, TextId::TriggerRunt, TextId::TriggerTransition,
                                       TextId::TriggerVideo};
    static constexpr TextId events[] = {TextId::TriggerVideoAnyField, TextId::TriggerVideoField1, TextId::TriggerVideoField2,
                                        TextId::TriggerVideoAnyLine, TextId::TriggerVideoLine};
#endif
    const Field f = field(row);
    const bool positive = !index;
    if (f == Source) std::snprintf(output, capacity, "%s", view_.inputLabel(index));
    else if (f == Slope) i18n::copy(output, capacity, !settings_.qualified() ? (positive ? TextId::TriggerRising : TextId::TriggerFalling)
                                                     : settings_.type == TriggerType::Transition ? (positive ? TextId::TriggerRise : TextId::TriggerFall)
                                                     : positive ? TextId::TriggerPositive : TextId::TriggerNegative);
    else if (f == Mode && index < 3) i18n::copy(output, capacity, modeName(scope::TriggerMode(index)));
#if defined(OPENOSC_LITE)
    else if (f == Type && index < 4) i18n::copy(output, capacity, types[index]);
#else
    else if (f == Type && index < 5) i18n::copy(output, capacity, types[index]);
    else if (f == Standard) i18n::copy(output, capacity, index ? TextId::TriggerVideoNtsc : TextId::TriggerVideoPal);
    else if (f == Event && index < 5) i18n::copy(output, capacity, events[index]);
#endif
    else if (f == Condition && index < 5) i18n::copy(output, capacity, conditionName(index));
    else PropertyList::optionName(row, index, output, capacity); // Noise reject: Off/On.
}
void TriggerEditor::value(unsigned row, char *output, size_t capacity) const {
    const Field f = field(row);
    if (f == Level || f == Level2) {
        const int level = levelValue(f);
        const auto &cal = calibration_[unsigned(settings_.channel)];
        char shown[32];
        if (cal.calibrated)
            plot::Format::quantity(scope::TriggerLevel::shownVolts(level, cal),cal.unit(),shown,sizeof shown);
        else i18n::format<TextId::TriggerCounts>(shown, sizeof shown, i18n::Integer(level));
        const int at = end(level); // At either end of the plot's range: no further step that way.
        if (at > 0) i18n::format<TextId::TriggerAtMaximum>(output, capacity, shown);
        else if (at < 0) i18n::format<TextId::TriggerAtMinimum>(output, capacity, shown);
        else utf8::copy(output, capacity, shown);
    } else if (f == Lower || f == Upper) {
        const uint32_t ns = f == Lower ? settings_.minimumNs : settings_.maximumNs;
        if (!plot::Format::quantity(ns * 1e-9, "s", output, capacity, 3)) std::snprintf(output, capacity, "%lu ns", (unsigned long)ns);
    } else if (f == Holdoff) {
        if (!settings_.holdoffUs) i18n::copy(output, capacity, TextId::Off);
        else plot::Format::quantity(settings_.holdoffUs * 1e-6, "s", output, capacity, 3);
    } else if (f == Pretrigger) std::snprintf(output,capacity,"%u.%u%%",settings_.position/10,settings_.position%10);
#if !defined(OPENOSC_LITE)
    else if (f == VideoLine) std::snprintf(output, capacity, "%u", unsigned(settings_.videoLine));
#endif
    else if (f == Timing) i18n::copy(output, capacity, conditionName((unsigned(settings_.condition) + 4) % 5)); // As Condition's option.
#if !defined(OPENOSC_LITE)
    else if (f == Video) i18n::copy(output, capacity, settings_.videoStandard == scope::VideoStandard::Ntsc ? TextId::TriggerVideoNtsc : TextId::TriggerVideoPal);
#endif
    else PropertyList::value(row, output, capacity);
}
int32_t TriggerEditor::number(unsigned row) const {
    switch (field(row)) {
    case Level: case Level2: return levelValue(field(row));
    case Pretrigger: return settings_.position;
    case Lower: return int32_t(settings_.minimumNs);
    case Upper: return int32_t(settings_.maximumNs);
#if !defined(OPENOSC_LITE)
    case VideoLine: return settings_.videoLine;
#endif
    case Holdoff: return int32_t(settings_.holdoffUs);
    default: return 0;
    }
}
void TriggerEditor::setNumber(unsigned row, int32_t value) {
    switch (field(row)) {
    case Level: case Level2: levelField(field(row)) = int16_t(value); break;
    case Pretrigger: settings_.position = uint16_t(value); break;
    case Lower: settings_.minimumNs = uint32_t(value); break;
    case Upper: settings_.maximumNs = uint32_t(value); break;
    case Holdoff: settings_.holdoffUs = uint32_t(value); break;
#if !defined(OPENOSC_LITE)
    case VideoLine:
        settings_.videoLine = uint16_t(std::clamp<int32_t>(value, 1, int32_t(scope::TriggerSettings::videoLines(settings_.videoStandard))));
        break;
#endif
    default: break;
    }
}
uint32_t TriggerEditor::stepTime(uint32_t ns, int steps) {
    static constexpr uint32_t Mantissas[TimeSteps] = {10, 12, 15, 20, 25, 30, 40, 50, 60, 70, 80, 90};
    // The steps as one ascending list: 1..9 ns, then the mantissas x 10^d ns from 10 ns to 1 s.
    const auto valueAt = [](int index) {
        if (index < 9) return uint64_t(index + 1);
        index -= 9;
        uint64_t v = Mantissas[index % TimeSteps];
        for (int d = index / TimeSteps; d > 0; --d) v *= 10;
        return v;
    };
    constexpr int Last = 9 + 8 * TimeSteps; // 1 s.
    int below = 0; // The highest step at or below ns.
    while (below < Last && valueAt(below + 1) <= ns) ++below;
    const bool exact = valueAt(below) == ns;
    const int index = std::clamp(steps > 0 ? below + steps : below + steps + (exact ? 0 : 1), 0, Last);
    return uint32_t(std::clamp<uint64_t>(valueAt(index), scope::TriggerSettings::MinimumNs, scope::TriggerSettings::MaximumNs));
}
uint32_t TriggerEditor::stepHoldoff(uint32_t us, int steps) {
    using scope::TriggerSettings;
    if (!us) return steps > 0 ? stepHoldoff(TriggerSettings::MinimumHoldoffUs, steps - 1) : 0;
    const uint32_t next = stepTime(us, steps); // The table has no unit of its own.
    return next < TriggerSettings::MinimumHoldoffUs ? 0 : std::min(next, TriggerSettings::MaximumHoldoffUs);
}
void TriggerEditor::adjust(unsigned row, int direction) {
    if (!direction) return;
    const int step = direction > 0 ? 1 : -1;
    switch (const Field f = field(row)) {
    case Source:
        if (enabled_[unsigned(settings_.channel)^1]) settings_.channel = scope::Channel(unsigned(settings_.channel)^1);
        break;
    case Slope: settings_.edge = scope::Edge(unsigned(settings_.edge) ^ 1); break;
    case Level: case Level2: {
        // The band's ends do not pass each other: High stays at or above Low.
        const bool two = settings_.twoLevels();
        const int low = f == Level && two ? std::max<int>(levelBounds_.low, levelValue(Level2)) : levelBounds_.low;
        const int high = f == Level2 ? std::min<int>(levelBounds_.high, levelValue(Level)) : levelBounds_.high;
        auto &level = levelField(f);
        level = int16_t(std::clamp(levelBounds_.clamp(level) + direction, std::min(low, high), high));
        break;
    }
    case Mode: settings_.mode = scope::TriggerMode((unsigned(settings_.mode) + 3 + step) % 3); break;
    case Type:
#if defined(OPENOSC_LITE)
        settings_.type = TriggerType((unsigned(settings_.type) + 4 + step) % 4);
#else
        settings_.type = TriggerType((unsigned(settings_.type) + 5 + step) % 5);
#endif
        if (settings_.type != TriggerType::Runt && settings_.condition == TriggerCondition::Any)
            settings_.condition = TriggerCondition::Greater; // Any is a runt's only.
        break;
    case Condition: {
        const unsigned n = options(row);
        const unsigned index = (option(row) + n + unsigned(step)) % n;
        settings_.condition = TriggerCondition(settings_.type == TriggerType::Runt ? (index + 1) % 5 : index + 1);
        if (windowed() && settings_.minimumNs >= settings_.maximumNs) settings_.maximumNs = stepTime(settings_.minimumNs, 1);
        break;
    }
    case Lower: case Upper: {
        auto &ns = f == Lower ? settings_.minimumNs : settings_.maximumNs;
        ns = stepTime(ns, direction);
        // Between and Outside keep the lower limit under the upper one.
        if (windowed() && settings_.minimumNs >= settings_.maximumNs)
            ns = f == Lower ? stepTime(settings_.maximumNs, -1) : stepTime(settings_.minimumNs, 1);
        break;
    }
    case Holdoff: settings_.holdoffUs = stepHoldoff(settings_.holdoffUs, direction); break;
    case Pretrigger: settings_.position=std::clamp<int>(int(settings_.position)+(direction>0 ? 25 : -25),0,1000); break;
#if !defined(OPENOSC_LITE)
    case Standard:
        settings_.videoStandard = scope::VideoStandard(unsigned(settings_.videoStandard) ^ 1);
        settings_.videoLine = uint16_t(std::min<unsigned>(settings_.videoLine, scope::TriggerSettings::videoLines(settings_.videoStandard)));
        break;
    case Event: settings_.videoEvent = scope::VideoEvent((unsigned(settings_.videoEvent) + 5 + step) % 5); break;
    case VideoLine: {
        const int lines = int(scope::TriggerSettings::videoLines(settings_.videoStandard));
        settings_.videoLine = uint16_t(std::clamp(int(settings_.videoLine) + direction, 1, lines));
        break;
    }
#endif
    case Reject: settings_.reject = !settings_.reject; break;
    default: break;
    }
}
} // namespace openosc::ui
