#include "openosc/ui/screens/generator_screen.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/generator/capabilities.hpp"
#include "openosc/ui/scope/format.hpp"
#include <cstdio>

namespace openosc::ui {
namespace {
// The cards' shape names: the menus' where they fit a card, shorter ones where not.
#if defined(OPENOSC_LITE)
constexpr TextId Shapes[] = {TextId::ShapeSine, TextId::ShapeSquare, TextId::ShapeTriangle, TextId::ShapeHalfSine, TextId::CardShapePositiveSine,
                             TextId::ShapeSawtooth};
#else
constexpr TextId Shapes[] = {TextId::ShapeSine, TextId::ShapeSquare, TextId::ShapeTriangle, TextId::ShapeHalfSine, TextId::CardShapePositiveSine,
                             TextId::ShapeSawtooth, TextId::CardShapeArbitrary};
#endif
static_assert(sizeof Shapes / sizeof *Shapes == generator::ShapeCount);
TextId shapeName(generator::Shape shape) { return unsigned(shape) < generator::ShapeCount ? Shapes[unsigned(shape)] : TextId::CardShapeInvalid; }
} // namespace
void GeneratorScreen::activate(const ApplicationState &) {
    host_.elements().text(ElementId::Details, tr(TextId::GeneratorSetFrequency)); // The frequency block's title, also on a rebuilt view.
    if (shown_) { update(snapshot_); return; } // Restore the last known output state.
    cards(); // Initial values are "--" and Off.
    host_.parameters().select(1);
    host_.status(TextId::Off, StatusTone::Neutral);
    host_.elements().text(ElementId::Reading, "--");
    host_.elements().text(ElementId::Unit, "Hz");
    host_.elements().text(ElementId::Measurements, "");
}
// F1 Wave, F2 Frequency (Unit in FREQUENCY: Hz/kHz/MHz), F3 Params, F4 Back from the list or Cancel
// of a field or the frequency; the open panel's card accented.
const SoftKeys &GeneratorScreen::keys(const GeneratorKeys &keys) {
    using Panel = GeneratorKeys::Panel;
    values();
    const TextId rateLabel = snapshot_.requested.arbitrary() ? TextId::CounterSampleRate : TextId::Frequency;
    std::snprintf(unit_, sizeof unit_, "%s", keys.unit ? keys.unit : "");
    keys_ = {};
    keys_.keys[0] = {TextId::Wave, shape(), true};
    keys_.keys[1] = keys.panel == Panel::Frequency ? SoftKey{TextId::MsgUnit, unit_, true} : SoftKey{rateLabel, frequency_, true};
    keys_.keys[2] = {TextId::CardParameters, params_, true};
    keys_.keys[3] = keys.panel == Panel::Frequency ? SoftKey{TextId::Cancel, rateLabel, true}
                  : keys.editing ? SoftKey{TextId::Cancel, TextId::Field, true} : SoftKey{TextId::Back, keys.panel == Panel::Program ? TextId::CardParameters : TextId::MsgMain, true};
    keys_.selected = keys.panel == Panel::Wave ? 0 : keys.panel == Panel::Frequency ? 1 : (keys.panel == Panel::Params || keys.panel == Panel::Program) ? 2 : SoftKeys::None;
    return keys_;
}
void GeneratorScreen::status(const generator::Snapshot &snapshot) {
    // The ZT706S module answers asynchronously: SENDING while a frame is on the wire or waits for its
    // acknowledge, NO ACK when none came (the output state is then unknown).
    const bool error = snapshot.status == DataStatus::HardwareError, silent = snapshot.status == DataStatus::Timeout;
    const TextId state = error ? TextId::GeneratorOutputError : silent ? TextId::GeneratorNoAck
                       : snapshot.status == DataStatus::Busy ? TextId::GeneratorSending
                       : snapshot.enabled ? TextId::On : TextId::Off;
    host_.status(state, error || silent ? StatusTone::Alert : snapshot.enabled ? StatusTone::Good : StatusTone::Neutral);
}
void GeneratorScreen::update(const generator::Snapshot &snapshot) {
    auto &elements = host_.elements();
    status(snapshot);
    // Arbitrary: the frequency its rate repeats the loaded points at (none loaded: "--").
    const auto &requested = snapshot.requested;
    const bool arbitrary = requested.arbitrary();
    const auto &program = requested.program;
    elements.text(ElementId::Details, tr(program.sweeping() ? TextId::GeneratorSweep : program.bursting() ? TextId::GeneratorGroupBurst :
                                        arbitrary ? TextId::GeneratorRepetitionRate : TextId::GeneratorSetFrequency));
    const Rational hertz = !arbitrary ? requested.frequencyHz
                         : snapshot.arbitraryPoints ? Rational{requested.arbitrarySamplesPerSecond, snapshot.arbitraryPoints} : Rational{0, 0};
    const bool live = program.sweeping() && snapshot.enabled && snapshot.applied.actualHz.valid();
    const double set = live ? snapshot.applied.actualHz.value() : program.sweeping() ? program.firstHz() : hertz.value();
    const unsigned divisor = set >= 1000000 ? 1000000 : set >= 1000 ? 1000 : 1;
    const char *unit = divisor == 1000000 ? "MHz" : divisor == 1000 ? "kHz" : "Hz";
    char value[48] = "--", applied[32] = "--", text[160];
    const uint64_t denominator = uint64_t(hertz.denominator) * divisor;
    if (denominator) {
        const uint64_t fixed = program.sweeping() ? uint64_t(set * 100000 / divisor + .5) : uint64_t(hertz.numerator) * 100000 / denominator;
        std::snprintf(value, sizeof value, "%lu.%05lu", static_cast<unsigned long>(fixed / 100000),
                      static_cast<unsigned long>(fixed % 100000));
    }
    elements.text(ElementId::Reading, value);
    elements.text(ElementId::Unit, unit);
    if (snapshot.applied.actualHz.valid())
        plot::Format::quantity(snapshot.applied.actualHz.value(), "Hz", applied, sizeof applied);
    if (arbitrary && !snapshot.arbitraryPoints) i18n::copy(text, sizeof text, TextId::MsgNoAwgWaveformLoaded);
    else if (arbitrary) { // The rate that plays: the DAC timer's, or the module's ClockHz / divisor (nominal).
        char rate[24] = "--";
        if (snapshot.applied.actualHz.valid() && snapshot.applied.count)
            plot::Format::quantity(snapshot.applied.actualHz.value() * snapshot.applied.count, "S/s", rate, sizeof rate);
        i18n::format<TextId::GeneratorAppliedPoints>(text, sizeof text, applied, i18n::Integer(long(snapshot.arbitraryPoints)), rate);
    } else i18n::format<TextId::GeneratorApplied>(text, sizeof text, applied);
    elements.text(ElementId::Measurements, text);
    // Every preset alike: Applied in the frequency block, the level in the preview caption.
    snapshot_ = snapshot; shown_ = true;
    cards();
    host_.preview().update(snapshot.requested,
        host_.theme().elements[unsigned(MeasurementMode::Generator)][unsigned(ElementId::Preview)].color,
        snapshot.arbitrarySamples, snapshot.arbitraryPoints, snapshot.arbitraryRevision);
}
void GeneratorScreen::values() {
    const auto &s = snapshot_.requested;
    shape_ = shapeName(s.shape);
    if (shown_ && s.arbitrary()) plot::Format::quantity(double(s.arbitrarySamplesPerSecond), "S/s", frequency_, sizeof frequency_);
    else if (shown_) plot::Format::quantity(s.frequencyHz.value(), "Hz", frequency_, sizeof frequency_);
    const unsigned duty = s.dutyPermille; // 50.5 % as set, not cut to 50 %.
    if (!shown_) i18n::copy(params_, sizeof params_, TextId::GeneratorFixed);
    else if (s.arbitrary() && snapshot_.arbitraryPoints) i18n::format<TextId::GeneratorPoints>(params_, sizeof params_, i18n::Integer(long(snapshot_.arbitraryPoints)));
    else if (generator::Capabilities::Levels && !s.arbitrary() && s.shape != generator::Shape::Square && s.level == generator::Level::Custom)
        s.scale.range(s.minimumCode, s.maximumCode, params_, sizeof params_);
    else if (s.shape != generator::Shape::Square) generator::LevelText::name(s, params_, sizeof params_);
    else if (duty % 10) std::snprintf(params_, sizeof params_, "%u.%u%%", duty / 10, duty % 10);
    else std::snprintf(params_, sizeof params_, "%u%%", duty / 10);
}
void GeneratorScreen::summary() {
    auto &strip = host_.generatorSummary();
    const auto &s = snapshot_.requested;
    const bool square = s.shape == generator::Shape::Square;
    const bool dac = generator::Capabilities::Levels && !generator::Levels::pwm(s) && !s.arbitrary();
    const bool module = generator::Capabilities::Amplitude && !s.arbitrary();
    strip.fields(dac ? 4 : module && square ? 3 : 2);
    strip.item(0, TextId::Wave, shape());
    if (s.arbitrary()) {
        strip.item(1, TextId::CounterSampleRate, frequency_);
        return;
    }
    if (square) strip.item(1, TextId::Duty, params_);
    if (module) {
        char amplitude[16];
        generator::LevelText::name(s, amplitude, sizeof amplitude);
        strip.item(square ? 2 : 1, TextId::Amplitude, shown_ ? amplitude : "--");
    } else if (dac) {
        if (!square) strip.item(1, TextId::Level, shown_ ? TextRef(generator::Levels::Texts[unsigned(s.level)]) : TextRef("--"));
        const auto codes = generator::Levels::codes(s);
        char volts[16];
        s.scale.voltage(codes.maximum - codes.minimum, volts, sizeof volts);
        strip.item(2, TextId::Amplitude, shown_ ? volts : "--");
        s.scale.voltage((codes.minimum + codes.maximum) / 2, volts, sizeof volts);
        strip.item(3, TextId::SettingsOffset, shown_ ? volts : "--");
    }
}
void GeneratorScreen::cards() {
    values();
    summary();
    auto &bar = host_.parameters();
    bar.item(0, TextId::Wave, shape());
    bar.item(1, snapshot_.requested.arbitrary() ? TextId::CounterSampleRate : TextId::Frequency, frequency_);
    bar.item(2, TextId::CardParameters, params_);
    bar.item(3, TextId::CardOutput, snapshot_.enabled ? TextId::On : TextId::Off);
}
} // namespace openosc::ui
