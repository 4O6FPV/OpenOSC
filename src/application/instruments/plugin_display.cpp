#if OPENOSC_PLUGINS
#include "openosc/application/plugin_display.hpp"
#include "openosc/plugin/extension.hpp"
#include "openosc/plugin/session.hpp"
#include "openosc/ui/application_view.hpp"
#include "openosc/ui/components/plugin_value.hpp"
#include <algorithm>
#include <cstdlib>

namespace openosc {
namespace {
plugin::Session &session() { return plugin::Session::instance(); }
// Of the running plugin, when it declares one of `ports`; else nullptr.
plugin::Extension *extension(uint32_t ports) {
    auto *running = session().extension();
    return running && running->has(ports) ? running : nullptr;
}
uint32_t hash(const char *id) { // FNV-1a, never 0.
    uint32_t value = 2166136261u;
    for (; *id; ++id) value = (value ^ uint8_t(*id)) * 16777619u;
    return value ? value : 1;
}
// The record's point under a time cursor; the nearest end where the line stands beside the record.
uint32_t pointAt(const plot::Viewport &view, unsigned permille, uint32_t samples) {
    const int64_t offset = int64_t(view.spanQ16 / 1000 * permille + view.spanQ16 % 1000 * permille / 1000);
    return uint32_t(std::clamp<int64_t>(plot::Viewport::floorSample(view.startQ16 + offset + 32768), 0, int64_t(samples) - 1));
}
} // namespace

PluginDisplay &PluginDisplay::instance() {
    static PluginDisplay display;
    return display;
}
bool PluginDisplay::active() const { return extension(OSC_PORT_RECORD) != nullptr; }
bool PluginDisplay::matches(const scope::FrameMetadata &shown) const {
    const auto *running = extension(OSC_PORT_RECORD);
    return running && running->matches(shown);
}
const char *PluginDisplay::name() const {
    const auto *manifest = session().manifest();
    return manifest ? manifest->name : "";
}
const char *PluginDisplay::status() const { return session().status(); }
unsigned PluginDisplay::points() const {
    const auto *running = extension(OSC_PORT_TRACE);
    return running ? running->traceCount() : 0;
}
const OscPoint &PluginDisplay::point(unsigned index) const { return session().extension()->point(index); }
unsigned PluginDisplay::marks() const {
    const auto *running = extension(OSC_PORT_MARKER);
    return running ? running->markerCount() : 0;
}
const OscMarker &PluginDisplay::mark(unsigned index) const { return session().extension()->marker(index); }
unsigned PluginDisplay::readouts() const { return session().readouts(); }
plot::PluginLayer::Readout PluginDisplay::readout(unsigned index) const {
    const auto &s = session();
    return {s.readoutLabel(index), s.readoutUnit(index), s.readout(index), s.readoutDecimals(index)};
}

PluginDisplay::Choices PluginDisplay::chosen() const {
    const auto *manifest = session().manifest();
    return choices_.plugin && manifest && choices_.plugin == hash(manifest->id) ? choices_ : Choices{};
}
PluginDisplay::Choices &PluginDisplay::choose() {
    choices_ = chosen();
    if (const auto *manifest = session().manifest()) choices_.plugin = hash(manifest->id);
    return choices_;
}
bool PluginDisplay::offersCurve() const { return extension(OSC_PORT_TRACE) != nullptr; }
bool PluginDisplay::curveShown(bool free) const {
    const auto curve = chosen().curve;
    return curve == Choices::Curve::Shown || (free && curve == Choices::Curve::Automatic);
}
void PluginDisplay::showCurve(bool shown) {
    choose().curve = shown ? Choices::Curve::Shown : Choices::Curve::Hidden;
    rechosen_ = true;
}
bool PluginDisplay::numbersShown() const { return !chosen().hideNumbers; }
void PluginDisplay::showNumbers(bool shown) {
    choose().hideNumbers = !shown;
    rechosen_ = true;
}

bool PluginDisplay::scope(ApplicationView &view, bool held, uint32_t now) {
    provide(*this);
    const bool running = active(), turned = running != running_;
    if (!running && !running_) return false;
    const auto &model = view.waveform().model();
    if (running) cursors(model, held);
    const bool matched = running && model.hasFrame() && matches(model.metadata());
    if (!running) record_ = 0;
    else if (const uint32_t record = session().record(); record && record != record_) { record_ = record; recordAt_ = now; }
    const bool recent = running && !held && record_ && uint32_t(now - recordAt_) < RecentMs;
    const uint32_t revision = session().revision();
    // The plot changes with a result of its record alone, the numbers with anything the session says.
    const bool plot = matched != matched_ || turned || rechosen_ ||
                      (matched && revision != revision_ && extension(OSC_PORT_TRACE | OSC_PORT_MARKER));
    const bool changed = plot || revision != revision_ || recent != recent_;
    running_ = running; matched_ = matched; recent_ = recent; revision_ = revision;
    rechosen_ = false;
    if (changed) view.pluginChanged(plot);
    return turned;
}
// In RUN each record moves the window by a part of a column: the points then stay, or the plugin would begin
// its record again for a line nobody moved.
void PluginDisplay::cursors(const plot::Model &model, bool held) {
    if (!extension(OSC_PORT_CURSORS)) return;
    const auto &options = model.options();
    const auto &lines = options.cursors;
    const uint32_t samples = model.hasFrame() ? model.metadata().samples : 0;
    uint32_t a = NoPoint, b = NoPoint;
    if (samples && lines.time && options.timeView()) {
        const auto &window = model.viewport();
        a = pointAt(window, lines.xA, samples);
        b = pointAt(window, lines.xB, samples);
        const int64_t column = window.width > 1 ? int64_t(window.spanQ16 / 65536 / (window.width - 1U)) + 1 : 1;
        const auto near = [column](uint32_t x, uint32_t y) { return y != NoPoint && std::llabs(int64_t(x) - int64_t(y)) <= column; };
        if (!held && lines.xA == lineA_ && lines.xB == lineB_ && std::max(cursorA_, cursorB_) < samples && near(a, cursorA_) && near(b, cursorB_)) {
            a = cursorA_; b = cursorB_;
        }
        lineA_ = lines.xA; lineB_ = lines.xB;
    }
    cursorA_ = a; cursorB_ = b;
    session().cursors(a, b); // Another plugin has none yet: told in every pass, it takes a change alone.
}

bool PluginDisplay::offersDigits() const { return extension(OSC_PORT_METER) != nullptr; }
bool PluginDisplay::digits() const { return offersDigits() && chosen().digits; }
void PluginDisplay::digits(bool chosen) { choose().digits = chosen; }
void PluginDisplay::meter(ui::MeterContext &context, bool live) {
    constexpr unsigned Digits = 9; // "-0.123456": what the reading's place holds in every face.
    if (!live || !digits() || context.qcActive || context.selecting != dmm::Function::Unknown || !session().readouts()) return;
    const auto number = readout(0);
    if (!ui::PluginValue::number(number.value, number.decimals, digits_, sizeof digits_, Digits)) return;
    context.pluginDigits = digits_;
    context.pluginUnit = ui::PluginValue::unit(number.unit);
}

bool PluginDisplay::key(unsigned number) {
    if (!extension(OSC_PORT_KEY)) return false;
    session().key(number);
    return true;
}
} // namespace openosc
#endif
