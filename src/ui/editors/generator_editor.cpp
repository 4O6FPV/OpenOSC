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
constexpr Row DacWaveRows[] = {Row::Shape, Row::Duty, Row::Level, Row::Frequency, Row::File};
constexpr Row ModuleWaveRows[] = {Row::Shape, Row::Duty, Row::Amplitude, Row::Frequency, Row::File};
constexpr const Row *WaveRows = Caps::Levels ? DacWaveRows : ModuleWaveRows;
constexpr unsigned WaveCount = Caps::Levels ? sizeof DacWaveRows / sizeof *DacWaveRows : sizeof ModuleWaveRows / sizeof *ModuleWaveRows;
// Layout last: the screen's block order (GENERATOR LAYOUT), not a setting of the output. The ZT703S's
// square path and DAC limits are a page of their own; the module has neither.
constexpr Row DacParameters[] = {Row::Level, Row::Duty, Row::Preset, Row::Frequency, Row::OutputSettings, Row::Layout};
constexpr Row ModuleParameters[] = {Row::Amplitude, Row::Duty, Row::Preset, Row::Frequency, Row::Layout};
constexpr Row OutputRows[] = {Row::Drive, Row::MinimumCode, Row::MaximumCode};
template <size_t N> constexpr unsigned rowCount(const Row (&)[N]) { return N; }
constexpr auto Presets = GeneratorEditor::Presets;
constexpr unsigned PresetCount = GeneratorEditor::PresetCount;
// The reference has a place only where main OUTPUT had one: the ZT703S DAC/PWM jack.
constexpr unsigned PresetOptions = PresetCount + (Caps::Levels ? 1 : 0);
// Only a Dedicated square has a drive to choose; elsewhere the row tells the path in use.
bool drives(const generator::Settings &s) { return s.shape == generator::Shape::Square && s.level == generator::Level::Dedicated; }
}
unsigned GeneratorEditor::count() const {
    switch (page_) {
    case Page::Wave: return WaveCount;
    case Page::Output: return Caps::Levels ? rowCount(OutputRows) : 0;
    default: return Caps::Levels ? rowCount(DacParameters) : rowCount(ModuleParameters);
    }
}
GeneratorEditor::Row GeneratorEditor::row(unsigned index) const {
    const Row *rows = page_ == Page::Wave ? WaveRows : page_ == Page::Output ? OutputRows : Caps::Levels ? DacParameters : ModuleParameters;
    return index < count() ? rows[index] : Row::Frequency;
}
unsigned GeneratorEditor::index(Row r) const {
    for (unsigned i = 0; i < count(); ++i) if (row(i) == r) return i;
    return 0;
}
unsigned GeneratorEditor::index(Page page, Row r) {
    GeneratorEditor editor; // The rows depend on the page and the board only.
    editor.page_ = page;
    return editor.index(r);
}
PropertyKind GeneratorEditor::kind(unsigned index) const {
    switch (row(index)) {
    case Row::Level: return draft_.settings.arbitrary() && wave() ? PropertyKind::Info : PropertyKind::Choice; // AWG: the waveform's codes.
    case Row::Amplitude: return draft_.settings.arbitrary() && wave() ? PropertyKind::Info : PropertyKind::Number;
    case Row::Shape: case Row::Preset: return PropertyKind::Choice;
    case Row::File: case Row::Layout: case Row::OutputSettings: return PropertyKind::Page; // The AWG file list, GENERATOR LAYOUT, OUTPUT SETTINGS.
    case Row::Drive: return drives(draft_.settings) ? PropertyKind::Choice : PropertyKind::Info;
    case Row::Duty: return Caps::duty(draft_.settings.shape) ? PropertyKind::Number : PropertyKind::Info;
    case Row::MinimumCode: case Row::MaximumCode: return PropertyKind::Number;
    case Row::Frequency: return PropertyKind::Info; // Set in the frequency editor.
    }
    return PropertyKind::Info;
}
TextId GeneratorEditor::nameId(unsigned index) const {
    static constexpr TextId names[] = {TextId::Wave, TextId::Duty, TextId::Level, TextId::Amplitude, TextId::DacMinimum, TextId::DacMaximum,
                                       TextId::Preset, TextId::Frequency, TextId::SquareOut, TextId::AnalyzeLayout, TextId::AwgFile,
                                       TextId::GeneratorOutputSettings};
    const Row r = row(index);
    return r == Row::Frequency && wave() && draft_.settings.arbitrary() ? TextId::CounterSampleRate : names[unsigned(r)];
}
unsigned GeneratorEditor::options(unsigned index) const {
    switch (row(index)) {
    case Row::Shape: return generator::ShapeCount;
    case Row::Level: return 4;
    case Row::Preset: return PresetOptions;
    case Row::Drive: return drives(draft_.settings) ? 2 : 0;
    default: return 0;
    }
}
unsigned GeneratorEditor::option(unsigned index) const {
    switch (row(index)) {
    case Row::Shape: return unsigned(draft_.settings.shape);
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
    case Row::Shape: i18n::copy(output, capacity, generator::ShapeTexts[option % generator::ShapeCount]); break;
    case Row::Level: i18n::copy(output, capacity, generator::Levels::Texts[option % 4]); break;
    case Row::Drive: i18n::copy(output, capacity, option ? TextId::DrivePwmAlways : TextId::DriveFactory); break;
    case Row::Preset:
        if (option == Reference) i18n::copy(output, capacity, TextId::PresetReference);
        else plot::Format::quantity(Presets[option % PresetCount], "Hz", output, capacity);
        break;
    default: if (capacity) output[0] = 0; break;
    }
}
void GeneratorEditor::limit() {
    if (draft_.settings.arbitrary()) return; // Its own rate: the other shapes' frequency is kept as it is.
    const uint64_t maximum = Caps::maximumMillihertz(draft_.settings.shape, draft_.settings.level, timerHz_);
    if (generator::Frequency::millihertz(draft_.settings.frequencyHz) > maximum) {
        draft_.settings.frequencyHz = generator::Frequency::rational(maximum); draft_.clamped = true;
    }
    if (Caps::Amplitude) {
        const uint16_t top = Caps::amplitudeLimitMillivolts(draft_.settings.shape, generator::Frequency::millihertz(draft_.settings.frequencyHz));
        if (draft_.settings.amplitudeMillivolts > top) { draft_.settings.amplitudeMillivolts = top; draft_.amplitudeClamped = true; }
    }
}
bool GeneratorEditor::choose(unsigned index, unsigned option) {
    if (option >= options(index)) return false;
    switch (row(index)) {
    case Row::Shape: draft_.settings.shape = generator::Shape(option); break;
    case Row::Level: draft_.settings.level = generator::Level(option); break;
    case Row::Drive: draft_.settings.squareDrive = generator::SquareDrive(option); break;
    case Row::Preset:
        if (option == Reference) { // main OUTPUT selector 0 (generator::referenceSettings): its shape, level, duty, 1 kHz.
            const auto reference = generator::referenceSettings();
            draft_.settings.shape = reference.shape; draft_.settings.level = reference.level;
            draft_.settings.dutyPermille = reference.dutyPermille;
            draft_.settings.frequencyHz = reference.frequencyHz;
        } else draft_.settings.frequencyHz = {Presets[option], 1};
        break;
    default: return false;
    }
    limit();
    return true;
}
int32_t GeneratorEditor::number(unsigned index) const {
    switch (row(index)) {
    case Row::Duty: return draft_.settings.dutyPermille;
    case Row::Amplitude: return draft_.settings.amplitudeMillivolts;
    case Row::MinimumCode: case Row::MaximumCode: {
        const auto codes = generator::Levels::codes(draft_.settings);
        return row(index) == Row::MinimumCode ? codes.minimum : codes.maximum;
    }
    default: return 0;
    }
}
void GeneratorEditor::adjust(unsigned index, int direction) {
    if (!direction) return;
    const int step = direction > 0 ? 1 : -1;
    switch (row(index)) {
    case Row::Duty:
        if (Caps::duty(draft_.settings.shape))
            draft_.settings.dutyPermille = uint16_t(std::clamp<int>(int(draft_.settings.dutyPermille) + step * Caps::DutyStepPermille,
                                                              Caps::MinimumDutyPermille, Caps::MaximumDutyPermille));
        break;
    case Row::Amplitude:
        if (Caps::Amplitude)
            draft_.settings.amplitudeMillivolts = uint16_t(std::clamp<int>(int(draft_.settings.amplitudeMillivolts) + step * Caps::AmplitudeStepMillivolts, 0,
                Caps::amplitudeLimitMillivolts(draft_.settings.shape, generator::Frequency::millihertz(draft_.settings.frequencyHz))));
        break;
    case Row::MinimumCode: case Row::MaximumCode: {
        const auto codes = generator::Levels::codes(draft_.settings);
        draft_.settings.minimumCode = codes.minimum; draft_.settings.maximumCode = codes.maximum;
        draft_.settings.level = generator::Level::Custom;
        if (row(index) == Row::MinimumCode) draft_.settings.minimumCode = uint16_t(std::clamp<int>(int(draft_.settings.minimumCode) + step * 25, 0, draft_.settings.maximumCode));
        else draft_.settings.maximumCode = uint16_t(std::clamp<int>(int(draft_.settings.maximumCode) + step * 25, draft_.settings.minimumCode, 4095));
        break;
    }
    default: break;
    }
    limit();
}
void GeneratorEditor::value(unsigned index, char *output, size_t capacity) const {
    char requested[24], maximum[24];
    switch (row(index)) {
    case Row::Level:
        if (wave() && draft_.settings.arbitrary()) { i18n::copy(output, capacity, TextId::DacCodesRange); return; }
        PropertyList::value(index, output, capacity);
        return;
    case Row::Duty:
        if (Caps::duty(draft_.settings.shape)) std::snprintf(output, capacity, "%u.%u%%", draft_.settings.dutyPermille / 10, draft_.settings.dutyPermille % 10);
        else i18n::copy(output, capacity, TextId::NotAvailable);
        return;
    case Row::Amplitude: { // Nominal: the module's output voltage is not calibrated.
        if (wave() && draft_.settings.arbitrary()) { i18n::copy(output, capacity, TextId::CodesAsBytes); return; } // Kept for the other shapes.
        const unsigned top = Caps::amplitudeLimitMillivolts(draft_.settings.shape, generator::Frequency::millihertz(draft_.settings.frequencyHz));
        char set[16], most[16];
        std::snprintf(set, sizeof set, "%u.%u", draft_.settings.amplitudeMillivolts / 1000, draft_.settings.amplitudeMillivolts % 1000 / 100);
        std::snprintf(most, sizeof most, "%u.%u", top / 1000, top % 1000 / 100);
        i18n::format<TextId::AmplitudeNominal>(output, capacity, set, most);
        return;
    }
    case Row::MinimumCode: case Row::MaximumCode:
        i18n::format<TextId::AdcCodes>(output, capacity, i18n::Integer(long(number(index))));
        return;
    case Row::Preset:
        plot::Format::quantity(draft_.settings.frequencyHz.value(), "Hz", output, capacity);
        return;
    case Row::File: // The loaded waveform and its file, or what MENU does.
        if (!arbitrary_.points) i18n::copy(output, capacity, TextId::AwgNone);
        else if (*arbitrary_.file) i18n::format<TextId::AwgFilePoints>(output, capacity, arbitrary_.file, i18n::Integer(long(arbitrary_.points)));
        else i18n::format<TextId::AwgUsbPoints>(output, capacity, i18n::Integer(long(arbitrary_.points)));
        return;
    case Row::Drive: case Row::OutputSettings: driveText(output, capacity); return;
    case Row::Frequency:
        if (wave() && draft_.settings.arbitrary()) { // The rate, and the frequency it repeats the loaded points at.
            plot::Format::quantity(draft_.settings.arbitrarySamplesPerSecond, "S/s", requested, sizeof requested);
            if (arbitrary_.points) {
                plot::Format::quantity(double(draft_.settings.arbitrarySamplesPerSecond) / arbitrary_.points, "Hz", maximum, sizeof maximum);
                std::snprintf(output, capacity, "%s = %s", requested, maximum);
            } else std::snprintf(output, capacity, "%s", requested);
            return;
        }
        plot::Format::quantity(draft_.settings.frequencyHz.value(), "Hz", requested, sizeof requested);
        plot::Format::quantity(Caps::maximumMillihertz(draft_.settings.shape, draft_.settings.level, timerHz_) / 1000.0, "Hz", maximum, sizeof maximum);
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
