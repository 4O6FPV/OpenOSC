#if OPENOSC_PLUGINS
#include "openosc/ui/editors/plugin_properties.hpp"
#include "openosc/application/plugin_display.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/plugin/abi.h"
#include "openosc/plugin/catalog.hpp"
#include "openosc/plugin/extension.hpp"
#include "openosc/ui/format/meter.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace openosc::ui {
namespace {
void quantity(double value, unsigned decimals, const char *unit, char *output, size_t capacity) {
    char number[24];
    if (!std::isfinite(value)) { utf8::copy(output, capacity, "--"); return; }
    if (!Decimal::fixed(value, decimals, number, sizeof number)) Decimal::number(value, number, sizeof number, 6);
    if (!std::strcmp(unit, "-")) unit = ""; // A unitless plugin.
    const char *shown = std::strlen(unit) <= 4 ? MeterText::unit(unit) : unit; // "Ohm", "degC" as the DMM's.
    std::snprintf(output, capacity, "%s%s%s", number, *unit ? " " : "", shown);
}
const char *input(const plugin::Manifest &m, unsigned source) { // OSC_SOURCE_*.
    static constexpr const char *meter[] = {"DC V", "AC V", "DC A", "AC A", "Ω", "F", "Hz", "°C", "Continuity"};
    static constexpr const char *block[] = {"CH1", "CH2", "AWG", "DMM digits"};
    if (m.extension() && !m.scope()) return m.meter() ? "DMM" : "Events";
    --source;
    if (m.kind == OSC_KIND_SCALAR) return source < sizeof meter / sizeof *meter ? meter[source] : "";
    return source < sizeof block / sizeof *block ? block[source] : "";
}
} // namespace

bool PluginProperties::awg() const {
    const auto *m = session_.manifest();
    return m && m->kind == OSC_KIND_BLOCK && m->source == OSC_SOURCE_AWG;
}
bool PluginProperties::features(unsigned any) const {
    const auto *m = session_.manifest();
    return m && (m->scope() || m->extension()) && (m->features & any);
}
bool PluginProperties::video() const { return features(OSC_FEATURE_VIDEO); }
PluginProperties::Preset PluginProperties::captures() const {
    if (!video()) return Preset::None;
    const auto &m = *session_.manifest();
    return m.stream() && m.kind == OSC_KIND_BLOCK ? Preset::Count : Preset::Stream;
}
bool PluginProperties::selectable() const {
    const auto *m = session_.manifest();
    return m && m->scope() && m->abiMinor >= 2;
}
unsigned PluginProperties::rights() const {
    constexpr unsigned Rights = OSC_FEATURE_HOLD | OSC_FEATURE_LOG | OSC_FEATURE_SAVE;
    const auto *m = session_.manifest();
    return (features(Rights) ? m->features & Rights : 0) |
           (m ? m->ports & (OSC_PORT_CAPTURE | OSC_PORT_SINGLE | OSC_PORT_RANGE | OSC_PORT_GENERATOR) : 0);
}
void PluginProperties::rightsText(char *output, size_t capacity) const {
    const unsigned r = rights();
    if (session_.manifest() && session_.manifest()->extension()) {
        std::snprintf(output, capacity, "%s%s%s%s%s%s%s",
                      r & OSC_PORT_HOLD ? "HOLD " : "", r & OSC_PORT_LOG ? "log " : "", r & OSC_PORT_SAVE ? "files " : "",
                      r & OSC_PORT_CAPTURE ? "setup " : "", r & OSC_PORT_SINGLE ? "single " : "",
                      r & OSC_PORT_RANGE ? "range " : "", r & OSC_PORT_GENERATOR ? "GEN freq" : "");
        return;
    }
    const bool hold = r & OSC_FEATURE_HOLD, log = r & OSC_FEATURE_LOG, save = r & OSC_FEATURE_SAVE;
    std::snprintf(output, capacity, "%s%s%s%s%s", hold ? "HOLD" : "", hold && (log || save) ? ", " : "", log ? "log" : "", log && save ? ", " : "",
                  save ? "files" : "");
}
void PluginProperties::generator(const generator::Settings &settings) {
    preview_ = settings;
    preview_.continuous();
    preview_.shape = generator::Shape::Arbitrary;
    rate_ = settings.arbitrarySamplesPerSecond;
}
const generator::Settings *PluginProperties::preview() const {
    if (!awg() || !session_.awgCount()) return nullptr;
    preview_.arbitrarySamplesPerSecond = session_.awgRate() ? session_.awgRate() : rate_;
    return &preview_;
}
const uint16_t *PluginProperties::previewSamples(unsigned &points, uint32_t &revision) const {
    points = session_.awgCount();
    revision = session_.revision();
    return points ? session_.awgCodes() : nullptr;
}
// Why there is no result comes first, then the module's own line; else which plugin this is.
const char *PluginProperties::notice() const {
    if (*session_.error()) return session_.error();
    if (*session_.status()) return session_.status();
    if (const auto *m = session_.manifest()) return m->id;
    if (session_.truncated()) return tr(TextId::PluginTruncated);
    if (session_.count() || session_.reading()) return plugin::Catalog::Directory;
    i18n::format<TextId::PluginNone>(notice_, sizeof notice_, plugin::Catalog::Directory);
    return notice_;
}
unsigned PluginProperties::startupRow() const {
    const auto *m = session_.manifest();
    return m ? parameterRow(m->paramCount) + m->meterKeys() + m->has(OSC_PORT_SOUND) + 2U + PluginDisplay::instance().offersDigits() + (m->abiMinor >= 2 && (selectable() || m->paramCount || m->has(OSC_PORT_STORE))) : 1;
}
unsigned PluginProperties::count() const {
    // Keep the choice accessible even if the saved file was removed or failed validation.
    return startupRow() + (session_.manifest() || *session_.startupName()) + presets_.count();
}
PluginProperties::Item PluginProperties::item(unsigned row) const {
    const auto *m = session_.manifest();
    if (row >= count() - presets_.count() && row < count()) return Item::Uart;
    if (row == startupRow()) return Item::Autostart;
    if (!row || !m) return Item::File;
    if (m->meterKeys() && row + 1 + m->has(OSC_PORT_SOUND) == startupRow()) return Item::Shortcut;
    if (m->has(OSC_PORT_SOUND) && row + 1 == startupRow()) return Item::Sound;
    if (row == EnableRow) return Item::Enable;
    if (row == ShowRow) return Item::Show;
    if (row < parameterRow(0)) return row == AllowRow && rights() ? Item::Allow : Item::Capture;
    row = parameter(row);
    if (row < m->paramCount) return Item::Parameter;
    if (row == m->paramCount) return Item::Name;
    if (row == m->paramCount + 2U && PluginDisplay::instance().offersDigits()) return Item::Digits;
    return row == m->paramCount + 1U ? Item::Input : Item::Save;
}
const OscMenu *PluginProperties::menu(unsigned row) const {
    const auto *e = session_.extension();
    const auto *m = e ? e->menu(parameter(row)) : nullptr;
    return m && param(row).low == 0 && param(row).high == m->count - 1 ? m : nullptr;
}
PropertyKind PluginProperties::kind(unsigned row) const {
    switch (item(row)) {
    case Item::File: case Item::Capture: case Item::Digits: return PropertyKind::Choice;
    case Item::Show: return generator::PwmOnly && awg() ? PropertyKind::Info : PropertyKind::Action;
    case Item::Enable: case Item::Allow: case Item::Save: case Item::Sound: case Item::Shortcut: case Item::Uart: case Item::Autostart: return PropertyKind::Action;
    case Item::Input: return selectable() ? PropertyKind::Choice : PropertyKind::Info;
    case Item::Parameter: return menu(row) ? PropertyKind::Choice : adjustable(param(row)) ? PropertyKind::Number : PropertyKind::Info;
    default: return PropertyKind::Info;
    }
}
TextId PluginProperties::nameId(unsigned row) const {
    switch (item(row)) {
    case Item::File: return TextId::PluginFile;
    case Item::Enable: return session_.active() ? TextId::PluginDisable : TextId::PluginEnable;
    case Item::Show: return !awg() ? TextId::MsgView : generator::PwmOnly ? TextId::ShapeArbitrary : TextId::CloneSend;
    case Item::Input: return TextId::GainInput;
    case Item::Save: return TextId::SettingsSave;
    case Item::Autostart: return TextId::PluginAutostart;
    default: return TextId::Count;
    }
}
void PluginProperties::name(unsigned row, char *output, size_t capacity) const {
    switch (item(row)) {
    case Item::Uart: utf8::copy(output, capacity, preset(row).name); break;
    case Item::Shortcut: utf8::copy(output, capacity, "DMM shortcut"); break;
    case Item::Sound: utf8::copy(output, capacity, "Allow sound"); break;
    case Item::Digits: utf8::copy(output, capacity, "Large digits"); break;
    case Item::Parameter: utf8::copy(output, capacity, param(row).label); break;
    case Item::Name: utf8::copy(output, capacity, session_.manifest()->name); break;
    case Item::Allow: utf8::copy(output, capacity, "Allow actions"); break; // English, as the plugin's own labels.
    case Item::Capture: utf8::copy(output, capacity, "Capture"); break;
    default: PropertyList::name(row, output, capacity); break;
    }
}
void PluginProperties::value(unsigned row, char *output, size_t capacity) const {
    if (!capacity) return;
    output[0] = 0;
    const auto *m = session_.manifest();
    switch (item(row)) {
    case Item::File: {
        const char *file = session_.filename(session_.selected());
        utf8::copy(output, capacity, *file ? file : session_.reading() ? "..." : "--");
        break;
    }
    case Item::Digits: optionName(row, option(row), output, capacity); break;
    case Item::Uart: std::snprintf(output, capacity, "UART %lu", (unsigned long)preset(row).baud); break;
    case Item::Shortcut: {
        const auto key = session_.extension() ? session_.extension()->meterKey() : 0;
        if (key) std::snprintf(output, capacity, "Hold F%u", key);
        else utf8::copy(output, capacity, tr(TextId::Off));
        break;
    }
    case Item::Sound:
        utf8::copy(output, capacity, tr(session_.extension() && session_.extension()->cues().audible() ? TextId::On : TextId::Off));
        break;
    case Item::Allow: rightsText(output, capacity); break;
    case Item::Autostart:
        utf8::copy(output, capacity, session_.startsSelected() ? tr(TextId::On) :
                   *session_.startupName() ? session_.startupName() : tr(TextId::Off));
        break;
    case Item::Capture: utf8::copy(output, capacity, PluginCapture::name(capture())); break;
    case Item::Parameter:
        if (menu(row)) optionName(row, option(row), output, capacity);
        else setting(param(row), session_.param(parameter(row)), output, capacity);
        break;
    case Item::Name: std::snprintf(output, capacity, "r%lu", static_cast<unsigned long>(m->revision)); break;
    case Item::Input: utf8::copy(output, capacity, input(*m, session_.channel())); break;
    case Item::Show:
        if (m->face() || m->indicator()) utf8::copy(output, capacity, "DMM");
        else if (m->kind == OSC_KIND_SCALAR) result(session_, output, capacity);
        else if (awg() && session_.awgCount()) std::snprintf(output, capacity, "%u", session_.awgCount());
        else if (session_.readouts()) {
            char number[40];
            readout(session_, 0, number, sizeof number);
            std::snprintf(output, capacity, "%s %s", session_.readoutLabel(0), number);
        } else utf8::copy(output, capacity, "--");
        break;
    default: break;
    }
}
unsigned PluginProperties::options(unsigned row) const {
    switch (item(row)) {
    case Item::Parameter: return menu(row) ? menu(row)->count : 0;
    case Item::Digits: return 2;
    case Item::File: return session_.count();
    case Item::Capture: return unsigned(captures());
    case Item::Input: return selectable() ? 2 : 0;
    default: return 0;
    }
}
unsigned PluginProperties::option(unsigned row) const {
    switch (item(row)) {
    case Item::Parameter: return menu(row) ? unsigned(session_.param(parameter(row))) : 0;
    case Item::Digits: return PluginDisplay::instance().digits();
    case Item::Capture: return unsigned(capture());
    case Item::Input: return session_.channel() - unsigned(OSC_SOURCE_SCOPE_CH1);
    default: return usable() ? session_.selected() : unsigned(plugin::Session::Files);
    }
}
void PluginProperties::optionName(unsigned row, unsigned index, char *output, size_t capacity) const {
    switch (item(row)) {
    case Item::Parameter: {
        const auto *m = menu(row);
        utf8::copy(output, capacity, m && index < m->count ? m->labels[index] : "");
        break;
    }
    case Item::Digits: utf8::copy(output, capacity, index ? "Plugin" : "Reading"); break;
    case Item::Capture: utf8::copy(output, capacity, PluginCapture::name(Preset(index))); break;
    case Item::Input: utf8::copy(output, capacity, input(*session_.manifest(), OSC_SOURCE_SCOPE_CH1 + index)); break;
    default: utf8::copy(output, capacity, session_.filename(index)); break;
    }
}
bool PluginProperties::choose(unsigned row, unsigned index) {
    switch (item(row)) {
    case Item::Parameter:
        if (index >= options(row)) return false;
        session_.setParam(parameter(row), index);
        break;
    case Item::Digits: PluginDisplay::instance().digits(index != 0); break;
    case Item::Capture: capture_ = Preset(index); break;
    case Item::Input: session_.channel(uint8_t(OSC_SOURCE_SCOPE_CH1 + index)); break;
    default: wanted_ = index; break;
    }
    return true;
}
// A fixed setting has nothing to choose; a range out of all proportion has no steps.
bool PluginProperties::adjustable(const plugin::Param &p) {
    const double span = p.high - p.low;
    return span > 1e-30 && span < 1e30;
}
PluginProperties::Steps PluginProperties::steps(const plugin::Param &p) {
    const double span = p.high - p.low;
    const double exponent = std::floor(std::log10(span / 200));
    Steps s{std::pow(10, exponent), exponent < 0 ? std::round(std::pow(10, -exponent)) : 0, 0, 10};
    s.count = int32_t(std::lround(span / s.size)); // 200 to 2000.
    // A setting of whole numbers over a short range (a line, an order): Up and Down count in ones.
    const auto whole = [](double v) { return v == std::floor(v); };
    if (s.size < .1 && whole(p.low) && whole(p.high) && whole(p.initial)) s.coarse = int(std::lround(1 / s.size));
    return s;
}
// With the places its steps have; a value between them (the author's own) with those it needs.
void PluginProperties::setting(const plugin::Param &p, double value, char *output, size_t capacity) {
    constexpr unsigned Places = 6;
    double scale = adjustable(p) ? steps(p).inverse : 0;
    unsigned decimals = 0;
    while (scale > 1.5 && decimals < Places) { scale /= 10; ++decimals; }
    const double magnitude = std::fabs(value);
    for (double unit = std::pow(10, decimals); decimals < Places && std::fabs(std::round(value * unit) / unit - value) > magnitude * 1e-9; unit *= 10) ++decimals;
    if ((value && magnitude < 1e-4) || magnitude >= 1e7 || !Decimal::fixed(value, decimals, output, capacity)) Decimal::number(value, output, capacity, 6);
}
int32_t PluginProperties::number(unsigned row) const {
    if (kind(row) != PropertyKind::Number) return 0;
    const auto &p = param(row);
    return int32_t(std::lround((session_.param(parameter(row)) - p.low) / steps(p).size));
}
void PluginProperties::setNumber(unsigned row, int32_t count) {
    if (kind(row) != PropertyKind::Number) return;
    const auto &p = param(row);
    const auto s = steps(p);
    count = std::clamp<int32_t>(count, 0, s.count);
    const double offset = s.inverse ? count / s.inverse : count * s.size;
    session_.setParam(parameter(row), count == s.count ? p.high : std::min(p.low + offset, p.high));
}
void PluginProperties::adjust(unsigned row, int count) {
    if (const auto *m = menu(row); m && count)
        choose(row, (option(row) + (count > 0 ? 1 : m->count - 1)) % m->count);
    else setNumber(row, number(row) + count);
}
int PluginProperties::coarseStep(unsigned row) const { return kind(row) == PropertyKind::Number ? steps(param(row)).coarse : 1; }
void PluginProperties::result(const plugin::Session &session, char *output, size_t capacity) {
    const auto *m = session.manifest();
    quantity(session.hasValue() ? session.value() : NAN, m ? m->decimals : 0, m ? m->unit : "", output, capacity);
}
void PluginProperties::readout(const plugin::Session &session, unsigned index, char *output, size_t capacity) {
    quantity(session.readout(index), session.readoutDecimals(index), session.readoutUnit(index), output, capacity);
}
} // namespace openosc::ui
#endif
