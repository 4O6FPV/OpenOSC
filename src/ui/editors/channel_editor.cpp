#include "openosc/ui/editors/scope_editor.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/acquisition/probe_attenuation.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/scope/controls.hpp"
#include "openosc/settings/color_value.hpp"
#include <algorithm>
#include <cstdio>

namespace openosc::ui {
namespace {
// A voltage probe as its ratio ("10:1"); a current probe as its sensitivity ("10mV/A").
void probe(scope::ProbeKind kind, uint32_t numerator, uint32_t denominator, char *output, size_t capacity) {
    if (kind != scope::ProbeKind::Current || !plot::Format::sensitivity(numerator, denominator, output, capacity))
        std::snprintf(output, capacity, "%lu:%lu", (unsigned long)numerator, (unsigned long)denominator);
}
} // namespace
PropertyKind ChannelEditor::kind(unsigned row) const {
    switch (row) {
    case Enabled: case Invert: case Visible: return PropertyKind::Toggle;
    case Zero: case DigitalGain: case DigitalOffset: return PropertyKind::Number;
#if !defined(OPENOSC_LITE)
    case Cutoff: return PropertyKind::Action; // MENU: the frequency keypad.
#endif
    default: return PropertyKind::Choice;
    }
}
TextId ChannelEditor::nameId(unsigned row) const {
    static constexpr TextId names[] = {TextId::Channel, TextId::Enabled, TextId::Coupling, TextId::ProbeType, TextId::Probe,
                                       TextId::ScalePerDivision, TextId::AnalogZero, TextId::Invert, TextId::TraceBrightness, TextId::Density};
#if !defined(OPENOSC_LITE)
    if (row == DensityDetail)
        return plot_.channels[channel_].grade == plot::Grade::Colors ? TextId::DensityDuration : TextId::DensityColor;
    if (row == Filter) return TextId::ChannelFilter;
    if (row == Cutoff) return TextId::ControlsMathCutoff;
#endif
    return row < DensityDetail ? names[row] : TextId::Count; // Visible and the digital rows: name().
}
namespace {
// The view's rows of the channel (plot::Controls), for Visible and the digital adjustments.
unsigned viewRow(unsigned row) {
    using R = ChannelEditor::Row;
    return row == R::Visible ? plot::Controls::Visible : row == R::Invert ? plot::Controls::Invert : row == R::DigitalGain ? plot::Controls::Gain
         : row == R::DigitalOffset ? plot::Controls::Position : plot::Controls::Count;
}
}
void ChannelEditor::name(unsigned row, char *output, size_t capacity) const {
    const i18n::Integer number{long(view_.number(channel_))};
    if (row == Visible) i18n::format<TextId::ControlsVisible>(output, capacity, number);
    else if (row == DigitalGain) i18n::format<TextId::ControlsDigitalGain>(output, capacity, number);
    else if (row == DigitalOffset) i18n::format<TextId::ControlsDigitalOffset>(output, capacity, number);
    else PropertyList::name(row, output, capacity);
}
int32_t ChannelEditor::number(unsigned row) const {
    const auto &channel = plot_.channels[channel_];
    return row == Zero ? request_.frontend.position[channel_] : row == DigitalGain ? channel.gainPercent
         : row == DigitalOffset ? channel.positionPermille : 0;
}
void ChannelEditor::setNumber(unsigned row, int32_t value) {
    auto &channel = plot_.channels[channel_];
    if (row == Zero) request_.frontend.position[channel_] = value;
    else if (row == DigitalGain) channel.gainPercent = uint16_t(value);
    else if (row == DigitalOffset) channel.positionPermille = int16_t(value);
}
unsigned ChannelEditor::options(unsigned row) const {
    switch (row) {
#if defined(OPENOSC_LITE)
    case Channel: case Coupling: case Enabled: case Invert: case Visible: return 2;
#else
    case Channel: case Coupling: case ProbeType: case Enabled: case Invert: case Visible: return 2;
#endif
    case Probe: return scope::ProbeAttenuation::count(request_.probeKind[channel_]);
    case Scale: return scope::VoltageRanges::Count;
    case TraceBrightness: return plot::Brightness::choices(plot::Brightness::LowestTrace);
#if !defined(OPENOSC_LITE)
    case Density: return unsigned(plot::Grade::Count);
    case Filter: return unsigned(plot::FilterKind::Count);
    case DensityDetail:
        if (plot_.channels[channel_].grade == plot::Grade::Colors) return plot::DensityDuration::Count;
        return plot_.channels[channel_].singleColor() ? 1 + ColorCatalog::Swatches : 0;
#endif
    default: return 0;
    }
}
bool ChannelEditor::cycle(unsigned row) {
    switch (row) {
#if defined(OPENOSC_LITE)
    case Channel: case Coupling: return choose(row, option(row) ^ 1);
#else
    case Channel: case Coupling: case ProbeType: return choose(row, option(row) ^ 1);
#endif
    case Probe: {
        using Probe = scope::ProbeAttenuation;
        const auto kind = request_.probeKind[channel_];
        const auto next = Probe::cycle(kind, request_.probeNumerator[channel_], request_.probeDenominator[channel_]);
        return choose(row, Probe::index(kind, next));
    }
    default: return false;
    }
}
unsigned ChannelEditor::option(unsigned row) const {
    const auto &f = request_.frontend;
    switch (row) {
    case Channel: return channel_;
    case Enabled: return f.enabled[channel_];
    case Coupling: return unsigned(f.coupling[channel_]);
#if !defined(OPENOSC_LITE)
    case ProbeType: return unsigned(request_.probeKind[channel_]);
#endif
    case Probe: // A ratio outside the list (an older setting) is none of the options until one is chosen.
        return scope::ProbeAttenuation::index(request_.probeKind[channel_], request_.probeNumerator[channel_], request_.probeDenominator[channel_]);
    case Scale: return f.range[channel_];
    case Invert: return plot_.channels[channel_].invert;
    case Visible: return plot_.channels[channel_].visible;
    case TraceBrightness: return plot::Brightness::choice(plot_.channels[channel_].brightness, plot::Brightness::LowestTrace);
#if !defined(OPENOSC_LITE)
    case Density: return unsigned(plot_.channels[channel_].grade);
    case Filter: return unsigned(filter().kind());
    case DensityDetail: {
        const auto &channel = plot_.channels[channel_];
        if (channel.grade == plot::Grade::Colors) return channel.densityDuration;
        const uint8_t color = channel.gradeColor;
        return color == plot::ChannelOptions::InheritColor ? 0 : 1U + color;
    }
#endif
    default: return 0;
    }
}
void ChannelEditor::optionName(unsigned row, unsigned index, char *output, size_t capacity) const {
    switch (row) {
    case Channel: std::snprintf(output, capacity, "%s", view_.inputLabel(index)); break;
    case Coupling: std::snprintf(output, capacity, "%s", index ? "AC" : "DC"); break;
#if !defined(OPENOSC_LITE)
    case ProbeType: i18n::copy(output, capacity, index ? TextId::ProbeCurrent : TextId::ProbeVoltage); break;
#endif
    case Probe: {
        const auto kind = request_.probeKind[channel_];
        probe(kind, scope::ProbeAttenuation::values(kind)[index % scope::ProbeAttenuation::count(kind)], 1, output, capacity);
        break;
    }
    case Scale:
        plot::Format::quantity(scope::AnalogFrontend::millivoltsForRange(index) / 1000.0 *
            request_.probeNumerator[channel_] / request_.probeDenominator[channel_],
            scope::ProbeAttenuation::unit(request_.probeKind[channel_]), output, capacity);
        break;
    case TraceBrightness: { // A value between the steps (options()) as it is.
        const unsigned percent = index < options(row) ? plot::Brightness::percent(index, plot::Brightness::LowestTrace)
                                                      : plot_.channels[channel_].brightness;
        std::snprintf(output, capacity, "%u%%", percent);
        break;
    }
#if !defined(OPENOSC_LITE)
    case Density: {
        static constexpr TextId grades[] = {TextId::Off, TextId::DensityColors, TextId::DensityMono,
                                            TextId::DensityPhosphor, TextId::DensityPhosphorAuto, TextId::DensityPhosphorSoft};
        static_assert(sizeof grades / sizeof *grades == unsigned(plot::Grade::Count));
        i18n::copy(output, capacity, grades[index % unsigned(plot::Grade::Count)]);
        break;
    }
    case Filter: {
        plot::ChannelFilter shown;
        shown.kind(plot::FilterKind(index % unsigned(plot::FilterKind::Count)));
        plot::describeFilter(shown, output, capacity, false);
        break;
    }
    case DensityDetail:
        if (plot_.channels[channel_].grade == plot::Grade::Colors) {
            if (index >= plot::DensityDuration::Count) {
                PropertyList::optionName(row, index, output, capacity);
                break;
            }
            const unsigned tenths = plot::DensityDuration::Tenths[index];
            if (!tenths) i18n::copy(output, capacity, TextId::Auto);
            else if (tenths < 10) std::snprintf(output, capacity, "0.%u s", tenths);
            else std::snprintf(output, capacity, "%u s", tenths / 10);
        } else i18n::copy(output, capacity, index ? ColorCatalog::swatch(index - 1).name : TextId::Channel);
        break;
#endif
    default: PropertyList::optionName(row, index, output, capacity); break;
    }
}
#if !defined(OPENOSC_LITE)
bool ChannelEditor::optionSwatch(unsigned row, unsigned option, uint32_t &rgb) const {
    if (row != DensityDetail || !plot_.channels[channel_].singleColor() ||
        !option || option > ColorCatalog::Swatches) return false;
    rgb = ColorCatalog::swatch(option - 1).rgb;
    return true;
}
#endif
void ChannelEditor::value(unsigned row, char *output, size_t capacity) const {
    const auto &f = request_.frontend;
    switch (row) {
    case Enabled: {
        // Shows where the record memory goes: this channel's points, or what the other one gets.
        char points[16];
        plot::Format::points(request_.depth(), points, sizeof points);
        if (f.enabled[channel_]) i18n::format<TextId::ChannelOnPoints>(output, capacity, points);
        else i18n::format<TextId::ChannelOffOtherPoints>(output, capacity, i18n::Integer(long(view_.number(channel_ ^ 1))), points);
        break;
    }
    case Probe: probe(request_.probeKind[channel_], request_.probeNumerator[channel_], request_.probeDenominator[channel_], output, capacity); break;
    case Zero: std::snprintf(output, capacity, "%d/160", f.position[channel_]); break;
#if !defined(OPENOSC_LITE)
    case Cutoff: plot::formatCutoff(filter().cutoffHz(), output, capacity); break;
#endif
    case DigitalGain: case DigitalOffset: plot::Controls::channelValue(plot_.channels[channel_], viewRow(row), output, capacity); break;
    default: PropertyList::value(row, output, capacity); break;
    }
}
bool ChannelEditor::choose(unsigned row, unsigned index) {
    notice_ = nullptr;
    if (index >= options(row)) return false;
#if !defined(OPENOSC_LITE)
    if (row == ProbeType) { request_.setProbeKind(channel_, scope::ProbeKind(index)); return true; }
#endif
    if (row == Probe) {
        request_.probeNumerator[channel_] = uint16_t(scope::ProbeAttenuation::values(request_.probeKind[channel_])[index]);
        request_.probeDenominator[channel_] = 1;
        return true;
    }
    if (row == Scale) { request_.frontend.range[channel_] = index; return true; }
    if (row == TraceBrightness) { plot_.channels[channel_].brightness = plot::Brightness::percent(index, plot::Brightness::LowestTrace); return true; }
#if !defined(OPENOSC_LITE)
    if (row == Density) { plot_.channels[channel_].grade = plot::Grade(index); return true; }
    if (row == Filter) { filters_.channels[channel_].kind(plot::FilterKind(index)); return true; }
    if (row == DensityDetail) {
        auto &channel = plot_.channels[channel_];
        if (channel.grade == plot::Grade::Colors) channel.densityDuration = uint8_t(index);
        else channel.gradeColor = index ? uint8_t(index - 1) : plot::ChannelOptions::InheritColor;
        return true;
    }
#endif
    return PropertyList::choose(row, index);
}
void ChannelEditor::adjust(unsigned row, int direction) {
    notice_ = nullptr;
    if (!direction) return;
    auto &frontend = request_.frontend;
    const unsigned other = channel_ ^ 1;
    switch (row) {
    case Channel: channel_ ^= 1; break;
    case Enabled:
        // The record memory stays the same total: switching a channel redistributes it.
        if (frontend.enabled[channel_] && plot_.mode == plot::Mode::XY && frontend.enabled[other]) { notice_ = tr(TextId::XyNeedsBoth); break; }
        if (!request_.setChannel(channel_, !frontend.enabled[channel_])) notice_ = tr(view_.slot(channel_) ? TextId::Ch2LastOn : TextId::Ch1LastOn);
        break;
    case Coupling: frontend.coupling[channel_] = scope::Coupling(unsigned(frontend.coupling[channel_]) ^ 1); break;
#if !defined(OPENOSC_LITE)
    case ProbeType: request_.setProbeKind(channel_, scope::ProbeKind(unsigned(request_.probeKind[channel_]) ^ 1)); break;
#endif
    case Zero: frontend.position[channel_] = std::clamp(frontend.position[channel_] + (direction > 0 ? 1 : -1), 0, 160); break;
    case Visible: // X-Y draws both channels: neither is hidden there (as DISP:CONT VISIBLE).
        if (plot_.channels[channel_].visible && plot_.mode == plot::Mode::XY) { notice_ = tr(TextId::MsgXyNeedsCh1Ch2EnabledAndVisible); break; }
        [[fallthrough]];
    case Invert: case DigitalGain: case DigitalOffset: plot::Controls::adjustChannel(plot_.channels[channel_], viewRow(row), direction); break;
    default: break;
    }
}
} // namespace openosc::ui
