#include "openosc/ui/editors/generator_editor.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/generator/frequency.hpp"
#include "openosc/ui/scope/format.hpp"
#include <algorithm>
#include <cstdio>

namespace openosc::ui {
namespace {
using Caps = generator::Capabilities;
using Row = GeneratorEditor::Row;
using Program = generator::Program;
#if !defined(OPENOSC_LITE)
unsigned highest(const generator::Settings &s, uint32_t timerHz) {
    const auto limit = Caps::maximumMillihertz(s.shape, generator::Level::Custom, timerHz) / 1000;
    unsigned i = Program::Bounds - 1;
    while (i > 1 && Program::Hertz[i] > limit) --i;
    return i;
}
#endif
#if defined(OPENOSC_LITE)
constexpr Row WaveRows[] = {Row::Shape, Row::Frequency};
#else
constexpr Row WaveRows[] = {Row::Shape, Row::Frequency, Row::File};
#endif
// Editing amplitude or offset can reveal the DAC limits. Put both edits before those limits
// so the navigator stays on the same field until MENU or Cancel.
#if defined(OPENOSC_LITE)
constexpr Row DacParameters[] = {Row::Level, Row::Amplitude, Row::Offset, Row::MinimumCode, Row::MaximumCode,
                                 Row::Duty, Row::Preset, Row::Drive, Row::FullScale};
constexpr Row PwmParameters[] = {Row::Duty, Row::Preset};
constexpr Row ModuleParameters[] = {Row::Amplitude, Row::Duty, Row::Preset};
#else
constexpr Row DacParameters[] = {Row::Level, Row::Amplitude, Row::Offset, Row::MinimumCode, Row::MaximumCode,
                                 Row::Duty, Row::Preset, Row::Drive, Row::Program, Row::FullScale, Row::Layout};
constexpr Row PwmParameters[] = {Row::Duty, Row::Preset, Row::Layout};
constexpr Row ModuleParameters[] = {Row::Amplitude, Row::Duty, Row::Preset, Row::Layout};
constexpr Row DacArbitrary[] = {Row::Level, Row::FullScale, Row::Layout};
constexpr Row ModuleArbitrary[] = {Row::Amplitude, Row::Layout};
constexpr Row Modes[] = {Row::Sweep, Row::Burst};
constexpr Row SweepRows[] = {Row::SweepStart, Row::SweepStop, Row::SweepTime, Row::Direction};
constexpr Row BurstRows[] = {Row::BurstCycles, Row::BurstIdle};
#endif
template <typename T, size_t N> constexpr unsigned rowCount(const T (&)[N]) { return N; }
constexpr auto Presets = GeneratorEditor::Presets;
constexpr unsigned PresetCount = GeneratorEditor::PresetCount;
// The reference has a place only where main OUTPUT had one: the ZT703S DAC/PWM jack.
constexpr unsigned PresetOptions = PresetCount + (Caps::Levels ? 1 : 0);
// Only a Dedicated square has a drive to choose; elsewhere the row tells the path in use.
bool drives(const generator::Settings &s) { return !s.program.active() && s.shape == generator::Shape::Square && s.level == generator::Level::Dedicated; }
#if !defined(OPENOSC_LITE)
void modeText(unsigned option, char *output, size_t capacity) {
    if (option == 1 || option == 2)
        std::snprintf(output, capacity, "%s %s", tr(TextId::GeneratorSweep), tr(option == 1 ? TextId::ControlsLinear : TextId::GeneratorSweepLog));
    else i18n::copy(output, capacity, option ? TextId::GeneratorGroupBurst : TextId::Off);
}
#endif
// The shapes and levels offered: PwmOnly offers the Dedicated square alone (option 0).
generator::Shape shapeAt(unsigned option) { return generator::PwmOnly ? generator::Shape::Square : generator::Shape(option); }
}
unsigned GeneratorEditor::count() const {
    const auto &s = draft_.settings;
    switch (page_) {
#if defined(OPENOSC_LITE)
    case Page::Wave: return rowCount(WaveRows);
    case Page::Program: return 0; // LITE never opens it.
    case Page::Parameters:
        if (generator::PwmOnly) return rowCount(PwmParameters);
        if (!Caps::Levels) return rowCount(ModuleParameters);
#else
    case Page::Wave: return rowCount(WaveRows) - (generator::PwmOnly ? 1 : 0);
    case Page::Program:
        if (!Caps::Levels || generator::PwmOnly || s.arbitrary()) return 0;
        return rowCount(Modes) + (s.program.sweeping() ? rowCount(SweepRows) : s.program.bursting() ? rowCount(BurstRows) : 0);
    case Page::Parameters:
        if (generator::PwmOnly) return rowCount(PwmParameters);
        if (!Caps::Levels) return s.arbitrary() ? rowCount(ModuleArbitrary) : rowCount(ModuleParameters);
        if (s.arbitrary()) return rowCount(DacArbitrary);
#endif
        return rowCount(DacParameters) - (s.level == generator::Level::Custom ? 0 : 2);
    }
    return 0;
}
GeneratorEditor::Row GeneratorEditor::row(unsigned index) const {
    if (index >= count()) return Row::Frequency;
    if (wave()) return WaveRows[index];
    const auto &s = draft_.settings;
#if !defined(OPENOSC_LITE)
    if (pairedHeader()) {
        if (index < rowCount(Modes)) return Modes[index];
        return (s.program.sweeping() ? SweepRows : BurstRows)[index - rowCount(Modes)];
    }
#endif
    if (generator::PwmOnly) return PwmParameters[index];
#if defined(OPENOSC_LITE)
    if (!Caps::Levels) return ModuleParameters[index];
#else
    if (!Caps::Levels) return (s.arbitrary() ? ModuleArbitrary : ModuleParameters)[index];
    if (s.arbitrary()) return DacArbitrary[index];
#endif
    if (s.level != generator::Level::Custom && index >= 3) index += 2;
    return DacParameters[index];
}
unsigned GeneratorEditor::index(Row r) const {
    for (unsigned i = 0; i < count(); ++i) if (row(i) == r) return i;
    return 0;
}
PropertyKind GeneratorEditor::kind(unsigned index) const {
    switch (row(index)) {
    case Row::Level: return draft_.settings.arbitrary() ? PropertyKind::Info : PropertyKind::Choice; // AWG: the waveform's codes.
    case Row::Amplitude: case Row::Offset:
        return draft_.settings.arbitrary() || (Caps::Levels && generator::Levels::pwm(draft_.settings)) ? PropertyKind::Info : PropertyKind::Number;
    case Row::FullScale: return PropertyKind::Number;
    case Row::Burst: return PropertyKind::Toggle;
    case Row::Sweep: case Row::Direction:
    case Row::Shape: case Row::Preset: return PropertyKind::Choice;
    case Row::SweepStart: case Row::SweepStop: case Row::SweepTime:
    case Row::BurstCycles: case Row::BurstIdle: return PropertyKind::Number;
    case Row::File: case Row::Layout: case Row::Program: return PropertyKind::Page;
    case Row::Drive: return drives(draft_.settings) ? PropertyKind::Choice : PropertyKind::Info;
    case Row::Duty: return Caps::duty(draft_.settings.shape) ? PropertyKind::Number : PropertyKind::Info;
    case Row::MinimumCode: case Row::MaximumCode: return PropertyKind::Number;
    case Row::Frequency: return PropertyKind::Info; // Set in the frequency editor.
    }
    return PropertyKind::Info;
}
TextId GeneratorEditor::nameId(unsigned index) const {
    static constexpr TextId names[] = {
        TextId::Wave, TextId::Duty, TextId::Level, TextId::Amplitude, TextId::SettingsOffset, TextId::DacMinimum, TextId::DacMaximum,
        TextId::Preset, TextId::Frequency, TextId::SquareOut, TextId::AnalyzeLayout, TextId::AwgFile, TextId::GeneratorProgram,
        TextId::GeneratorSweep, TextId::GeneratorGroupBurst, TextId::GeneratorSweepStart, TextId::GeneratorSweepStop,
        TextId::GeneratorSweepTime, TextId::GeneratorSweepDirection, TextId::GeneratorBurstCycles, TextId::GeneratorBurstIdle,
        TextId::GeneratorFullScale};
    static_assert(rowCount(names) == unsigned(Row::FullScale) + 1);
    const Row r = row(index);
    return r == Row::Frequency && draft_.settings.arbitrary() ? TextId::CounterSampleRate : names[unsigned(r)];
}
unsigned GeneratorEditor::options(unsigned index) const {
    switch (row(index)) {
#if !defined(OPENOSC_LITE)
    case Row::Sweep: return 3;
    case Row::Burst: return 2;
    case Row::Direction: return 3;
#endif
    case Row::Shape: return generator::PwmOnly ? 1 : generator::ShapeCount;
    case Row::Level: return draft_.settings.arbitrary() ? 0 : generator::PwmOnly ? 1 : 4;
    case Row::Preset: return PresetOptions;
    case Row::Drive: return drives(draft_.settings) ? 2 : 0;
    default: return 0;
    }
}
unsigned GeneratorEditor::option(unsigned index) const {
    switch (row(index)) {
#if !defined(OPENOSC_LITE)
    case Row::Sweep: return draft_.settings.program.sweeping() ? unsigned(draft_.settings.program.mode) : 0;
    case Row::Burst: return draft_.settings.program.bursting();
    case Row::Direction: return unsigned(draft_.settings.program.direction);
#endif
    case Row::Shape: return generator::PwmOnly ? 0 : unsigned(draft_.settings.shape);
    case Row::Level: return unsigned(draft_.settings.level);
    case Row::Drive: return unsigned(draft_.settings.squareDrive);
    case Row::Preset: // A frequency off the presets is none of them until one is chosen.
        for (unsigned i = 0; i < PresetCount; ++i) if (draft_.settings.frequencyHz.value() == Presets[i]) return i;
        return PresetOptions;
    default: return 0;
    }
}
void GeneratorEditor::optionName(unsigned index, unsigned option, char *output, size_t capacity) const {
    switch (row(index)) {
#if !defined(OPENOSC_LITE)
    case Row::Sweep:
        i18n::copy(output, capacity, !option ? TextId::Off : option == 1 ? TextId::ControlsLinear : TextId::GeneratorSweepLog);
        break;
    case Row::Burst: PropertyList::optionName(index, option, output, capacity); break;
    case Row::Direction:
        i18n::copy(output, capacity, option == 0 ? TextId::GeneratorSweepUp : option == 1 ? TextId::GeneratorSweepDown : TextId::GeneratorSweepUpdown);
        break;
#endif
    case Row::Shape: i18n::copy(output, capacity, generator::ShapeTexts[unsigned(shapeAt(option)) % generator::ShapeCount]); break;
    case Row::Level: i18n::copy(output, capacity, generator::Levels::Texts[option % 4]); break;
    case Row::Drive: i18n::copy(output, capacity, option ? TextId::DrivePwmAlways : TextId::DriveFactory); break;
    case Row::Preset:
        if (option == Reference) i18n::copy(output, capacity, TextId::PresetReference);
        else plot::Format::quantity(Presets[option % PresetCount], "Hz", output, capacity);
        break;
    default: if (capacity) output[0] = 0; break;
    }
}
void GeneratorEditor::limit(Draft &draft) const {
    auto &s = draft.settings;
    if (generator::PwmOnly) { // The one output it has: the Dedicated square on PWM, continuous.
        s.shape = generator::Shape::Square; s.level = generator::Level::Dedicated;
        s.squareDrive = generator::SquareDrive::Pwm; s.continuous();
    }
#if !defined(OPENOSC_LITE)
    if (s.arbitrary()) return; // Its own rate: the other shapes' frequency is kept as it is.
    auto &p = s.program;
    if (const auto top = p.sweeping() ? highest(s, timerHz_) : p.high; p.high > top) {
        p.high = uint8_t(top);
        if (p.low >= p.high) p.low = p.high - 1;
        draft.clamped = true;
    }
#endif
    const uint64_t maximum = generator::Tuning::maximum(s, timerHz_);
    if (generator::Frequency::millihertz(s.frequencyHz) > maximum) {
        s.frequencyHz = generator::Frequency::rational(maximum); draft.clamped = true;
    }
    if (Caps::Amplitude) {
        const uint16_t top = Caps::amplitudeLimitMillivolts(s.shape, generator::Frequency::millihertz(s.frequencyHz));
        if (s.amplitudeMillivolts > top) { s.amplitudeMillivolts = top; draft.amplitudeClamped = true; }
    }
}
void GeneratorEditor::previewChoice(unsigned index, unsigned option, generator::Settings &picture) const {
    // Use the same limits and mode changes as MENU without changing the edit or the output.
    auto candidate = draft_;
    if (applyChoice(candidate, index, option)) picture = candidate.settings;
}
bool GeneratorEditor::choose(unsigned index, unsigned option) {
    return applyChoice(draft_, index, option);
}
bool GeneratorEditor::applyChoice(Draft &draft, unsigned index, unsigned option) const {
    auto &s = draft.settings;
    if (option >= options(index)) return false;
    switch (row(index)) {
#if !defined(OPENOSC_LITE)
    case Row::Sweep:
        if (option || s.program.sweeping()) s.program.mode = Program::Mode(option);
        break;
    case Row::Burst:
        if (option || s.program.bursting()) s.program.mode = option ? Program::Mode::Burst : Program::Mode::Continuous;
        break;
    case Row::Direction: s.program.direction = Program::Direction(option); break;
#endif
    case Row::Shape:
        s.shape = shapeAt(option);
#if !defined(OPENOSC_LITE)
        if (s.arbitrary()) s.continuous();
#endif
        break;
    case Row::Level: s.level = generator::Level(option); break;
    case Row::Drive: s.squareDrive = generator::SquareDrive(option); break;
    case Row::Preset:
        s.continuous();
        if (option == Reference) { // main OUTPUT selector 0 (generator::referenceSettings): its shape, level, duty, 1 kHz.
            const auto reference = generator::referenceSettings();
            s.shape = reference.shape; s.level = reference.level;
            s.dutyPermille = reference.dutyPermille;
            s.frequencyHz = reference.frequencyHz;
        } else s.frequencyHz = {Presets[option], 1};
        break;
    default: return false;
    }
    limit(draft);
    return true;
}
int32_t GeneratorEditor::number(unsigned index) const {
    switch (row(index)) {
#if !defined(OPENOSC_LITE)
    case Row::SweepStart: return int32_t(Program::Hertz[draft_.settings.program.low]);
    case Row::SweepStop: return int32_t(Program::Hertz[draft_.settings.program.high]);
    case Row::SweepTime: return draft_.settings.program.tenths;
    case Row::BurstCycles: return draft_.settings.program.cycles;
    case Row::BurstIdle: return draft_.settings.program.idle;
#endif
    case Row::Duty: return draft_.settings.dutyPermille;
    case Row::FullScale: return draft_.settings.scale.millivolts;
    case Row::Amplitude: case Row::Offset: case Row::MinimumCode: case Row::MaximumCode: {
        const auto codes = generator::Levels::codes(draft_.settings);
        const Row field = row(index);
        if (field == Row::Amplitude) return Caps::Amplitude ? draft_.settings.amplitudeMillivolts : codes.maximum - codes.minimum;
        if (field == Row::Offset) return (codes.maximum + codes.minimum) / 2;
        return field == Row::MinimumCode ? codes.minimum : codes.maximum;
    }
    default: return 0;
    }
}
void GeneratorEditor::adjustCodes(Row field, int step) {
    auto &s = draft_.settings;
    const auto codes = generator::Levels::codes(s);
    constexpr int top = generator::DacScale::Top;
    const int delta = step * s.scale.step();
    int low = codes.minimum, high = codes.maximum;
    if (field == Row::MinimumCode) low = std::clamp(low + delta, 0, high);
    else if (field == Row::MaximumCode) high = std::clamp(high + delta, low, top);
    else {
        // Offset preserves the span. Amplitude preserves the centre until one end reaches a rail.
        const int width = std::clamp(high - low + (field == Row::Amplitude ? delta : 0), 0, top);
        low = std::clamp((low + high) / 2 - width / 2 + (field == Row::Offset ? delta : 0), 0, top - width);
        high = low + width;
    }
    if (low == codes.minimum && high == codes.maximum) return;
    s.minimumCode = uint16_t(low);
    s.maximumCode = uint16_t(high);
    s.level = generator::Level::Custom;
}
void GeneratorEditor::adjust(unsigned index, int direction) {
    if (!direction || kind(index) != PropertyKind::Number) return;
    const int step = direction > 0 ? 1 : -1;
#if !defined(OPENOSC_LITE)
    auto &p = draft_.settings.program;
#endif
    switch (row(index)) {
#if !defined(OPENOSC_LITE)
    case Row::SweepStart: p.low = uint8_t(std::clamp<int>(p.low + step, 0, p.high - 1)); break;
    case Row::SweepStop: {
        const int top = highest(draft_.settings, timerHz_);
        if (p.low >= top) p.low = uint8_t(top - 1);
        p.high = uint8_t(std::clamp<int>(p.high + step, p.low + 1, top));
        break;
    }
    case Row::SweepTime: {
        const int n = p.tenths - (step < 0 ? 1 : 0);
        const int stride = n < 100 ? 1 : n < 600 ? 10 : 100;
        p.tenths = uint16_t(std::clamp<int>((n / stride + (step > 0)) * stride, 1, 6000));
        break;
    }
    case Row::BurstCycles:
        p.cycles = uint8_t(std::clamp<int>(p.cycles + step, 1, Program::MaximumCycles));
        if (p.periods() > Program::MaximumCycles) p.idle = uint8_t(Program::MaximumCycles - p.cycles);
        break;
    case Row::BurstIdle: p.idle = uint8_t(std::clamp<int>(p.idle + step, 0, Program::MaximumCycles - p.cycles)); break;
#endif
    case Row::Duty:
        if (Caps::duty(draft_.settings.shape))
            draft_.settings.dutyPermille = uint16_t(std::clamp<int>(int(draft_.settings.dutyPermille) + step * Caps::DutyStepPermille,
                                                              Caps::MinimumDutyPermille, Caps::MaximumDutyPermille));
        break;
    case Row::FullScale: {
        auto &scale = draft_.settings.scale;
        scale.millivolts = uint16_t(std::clamp<int>(scale.millivolts + step * 10, scale.Minimum, scale.Maximum));
        return; // Calibration changes only the displayed voltage.
    }
    case Row::Amplitude:
        if (!Caps::Amplitude) { adjustCodes(Row::Amplitude, step); break; }
        if (!draft_.settings.arbitrary())
            draft_.settings.amplitudeMillivolts = uint16_t(std::clamp<int>(int(draft_.settings.amplitudeMillivolts) + step * Caps::AmplitudeStepMillivolts, 0,
                Caps::amplitudeLimitMillivolts(draft_.settings.shape, generator::Frequency::millihertz(draft_.settings.frequencyHz))));
        break;
    case Row::Offset: case Row::MinimumCode: case Row::MaximumCode:
        adjustCodes(row(index), step);
        break;
    default: break;
    }
    limit(draft_);
}
void GeneratorEditor::value(unsigned index, char *output, size_t capacity) const {
    char requested[24], maximum[24];
    switch (row(index)) {
#if !defined(OPENOSC_LITE)
    case Row::SweepStart: case Row::SweepStop:
        plot::Format::quantity(number(index), "Hz", output, capacity, 6);
        return;
    case Row::SweepTime:
        std::snprintf(output, capacity, "%u.%u s", unsigned(number(index)) / 10, unsigned(number(index)) % 10);
        return;
    case Row::BurstCycles: case Row::BurstIdle:
        std::snprintf(output, capacity, "%u", unsigned(number(index)));
        return;
#endif
    case Row::Level:
#if !defined(OPENOSC_LITE)
        if (draft_.settings.arbitrary()) { generator::LevelText::describe(draft_.settings, output, capacity, arbitrary_.samples, arbitrary_.points); return; }
#endif
        PropertyList::value(index, output, capacity);
        return;
    case Row::Duty:
        if (Caps::duty(draft_.settings.shape)) std::snprintf(output, capacity, "%u.%u%%", draft_.settings.dutyPermille / 10, draft_.settings.dutyPermille % 10);
        else i18n::copy(output, capacity, TextId::NotAvailable);
        return;
    case Row::FullScale:
        draft_.settings.scale.voltage(generator::DacScale::Top, output, capacity);
        return;
    case Row::Offset: case Row::MinimumCode: case Row::MaximumCode: case Row::Amplitude: {
        if (Caps::Levels) {
            if (generator::Levels::pwm(draft_.settings)) std::snprintf(output, capacity, "PWM");
            else draft_.settings.scale.voltage(unsigned(number(index)), output, capacity);
            return;
        }
        if (draft_.settings.arbitrary()) { i18n::copy(output, capacity, TextId::CodesAsBytes); return; } // Kept for the other shapes.
        const unsigned top = Caps::amplitudeLimitMillivolts(draft_.settings.shape, generator::Frequency::millihertz(draft_.settings.frequencyHz));
        char set[16], most[16];
        std::snprintf(set, sizeof set, "%u.%u", draft_.settings.amplitudeMillivolts / 1000, draft_.settings.amplitudeMillivolts % 1000 / 100);
        std::snprintf(most, sizeof most, "%u.%u", top / 1000, top % 1000 / 100);
        i18n::format<TextId::AmplitudeNominal>(output, capacity, set, most);
        return;
    }
    case Row::Preset:
        plot::Format::quantity(draft_.settings.frequencyHz.value(), "Hz", output, capacity);
        return;
#if !defined(OPENOSC_LITE)
    case Row::File: // The loaded waveform and its file, or what MENU does.
        if (!arbitrary_.points) i18n::copy(output, capacity, TextId::AwgNone);
        else if (*arbitrary_.file) i18n::format<TextId::AwgFilePoints>(output, capacity, arbitrary_.file, i18n::Integer(long(arbitrary_.points)));
        else i18n::format<TextId::AwgUsbPoints>(output, capacity, i18n::Integer(long(arbitrary_.points)));
        return;
    case Row::Program:
        modeText(unsigned(draft_.settings.program.mode), output, capacity);
        return;
#endif
    case Row::Drive: driveText(output, capacity); return;
    case Row::Frequency:
#if !defined(OPENOSC_LITE)
        if (draft_.settings.arbitrary()) { // The rate, and the frequency it repeats the loaded points at.
            plot::Format::quantity(draft_.settings.arbitrarySamplesPerSecond, "S/s", requested, sizeof requested);
            if (arbitrary_.points) {
                plot::Format::quantity(double(draft_.settings.arbitrarySamplesPerSecond) / arbitrary_.points, "Hz", maximum, sizeof maximum);
                std::snprintf(output, capacity, "%s = %s", requested, maximum);
            } else std::snprintf(output, capacity, "%s", requested);
            return;
        }
#endif
        plot::Format::quantity(draft_.settings.frequencyHz.value(), "Hz", requested, sizeof requested);
        plot::Format::quantity(generator::Tuning::maximum(draft_.settings, timerHz_) / 1000.0, "Hz", maximum, sizeof maximum);
        i18n::format<TextId::FrequencyMaximum>(output, capacity, requested, maximum);
        return;
    default: PropertyList::value(index, output, capacity); return;
    }
}
// The choice, then the path it gives at this frequency (or the path of any other output).
void GeneratorEditor::driveText(char *output, size_t capacity) const {
    if (drives(draft_.settings))
        i18n::format<TextId::DriveNow>(output, capacity, tr(generator::Levels::DriveTexts[unsigned(draft_.settings.squareDrive) & 1]),
                                       generator::Levels::pwm(draft_.settings) ? "PWM" : "DAC");
    else std::snprintf(output, capacity, "%s", generator::Levels::pwm(draft_.settings) ? "PWM" : "DAC");
}
} // namespace openosc::ui
