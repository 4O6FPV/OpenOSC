#include "openosc/ui/editors/meter_current_loop_properties.hpp"
#include "openosc/data/decimal.hpp"
#include <algorithm>
#include <cstdio>

namespace openosc::ui {
namespace {
using Settings = dmm::CurrentLoopSettings;

// An endpoint as a summary shows it: whole values without ".0".
void formatEndpoint(int32_t tenths, char *output, size_t capacity) {
    if (!output || !capacity) return;
    if (tenths % 10 == 0) {
        std::snprintf(output, capacity, "%ld", long(tenths / 10));
        return;
    }
    if (!Decimal::fixed(tenths / 10.0, 1, output, capacity)) output[0] = 0;
}
// "low..high unit" ("%" attached): the summary and the presets' names.
void formatSpan(int32_t low, int32_t high, const char *unit, char *output, size_t capacity) {
    if (!output || !capacity) return;
    char lowText[16], highText[16];
    formatEndpoint(low, lowText, sizeof lowText);
    formatEndpoint(high, highText, sizeof highText);
    const char *gap = *unit && *unit != '%' ? " " : "";
    std::snprintf(output, capacity, "%s..%s%s%s", lowText, highText, gap, unit);
}
// The nearest whole unit, in tenths (half away from zero).
int32_t whole(int32_t tenths) { return Settings::roundWhole(tenths); }
constexpr unsigned optionCount(unsigned row) {
    using R = MeterCurrentLoopProperties::Row;
    switch (row) {
    case R::Preset: return 1 + dmm::LoopPresetCount; // Custom, then the presets.
    case R::Unit: return unsigned(dmm::LoopUnit::Count);
    case R::Resolution: case R::Input: case R::Transfer: case R::Namur: case R::Readout: return 2;
    default: return 0;
    }
}
} // namespace

void MeterCurrentLoopProperties::summary(const Settings &settings, char *output, size_t capacity) {
    formatSpan(settings.lowTenths, settings.highTenths, dmm::CurrentLoop::unitText(settings), output, capacity);
}

PropertyKind MeterCurrentLoopProperties::kind(unsigned row) const {
    switch (row) {
    case Low: case High: return PropertyKind::Number;
    case Namur: return PropertyKind::Toggle;
    case Reset: return PropertyKind::Action;
    default: return PropertyKind::Choice;
    }
}

TextId MeterCurrentLoopProperties::nameId(unsigned row) const {
    static constexpr TextId names[] = {TextId::Preset, TextId::CurrentLoopLow, TextId::CurrentLoopHigh,
                                       TextId::CurrentLoopUnit, TextId::CurrentLoopResolution, TextId::CurrentLoopInput,
                                       TextId::CurrentLoopTransfer, TextId::CurrentLoopNamur, TextId::CurrentLoopReadout,
                                       TextId::CurrentLoopReset};
    static_assert(sizeof names / sizeof *names == Count);
    if (row == Low && settings_.zeroBased()) return TextId::CurrentLoopZeroLow;
    return row < Count ? names[row] : TextId::Count;
}

void MeterCurrentLoopProperties::value(unsigned row, char *output, size_t capacity) const {
    if (!output || !capacity) return;
    if (row == Low || row == High) {
        char numberText[24];
        const int32_t tenths = number(row);
        const unsigned decimals = settings_.decimals();
        const double shown = decimals ? tenths / 10.0 : whole(tenths) / 10.0;
        const char *unit = dmm::CurrentLoop::unitText(settings_);
        const char *gap = *unit && *unit != '%' ? " " : "";
        if (Decimal::fixed(shown, decimals, numberText, sizeof numberText))
            std::snprintf(output, capacity, "%s%s%s", numberText, gap, unit);
        else output[0] = 0;
    } else PropertyList::value(row, output, capacity);
}

unsigned MeterCurrentLoopProperties::options(unsigned row) const { return optionCount(row); }

unsigned MeterCurrentLoopProperties::option(unsigned row) const {
    switch (row) {
    case Preset:
        for (unsigned i = 0; i < dmm::LoopPresetCount; ++i)
            if (dmm::LoopPresets[i].matches(settings_)) return 1 + i;
        return 0; // Custom.
    case Unit: return unsigned(settings_.unit);
    case Resolution: return settings_.wholeNumbers();
    case Input: return settings_.zeroBased();
    case Transfer: return settings_.squareRoot();
    case Namur: return settings_.namur();
    case Readout: return settings_.scaledPrimary();
    default: return 0;
    }
}

void MeterCurrentLoopProperties::optionName(unsigned row, unsigned index, char *output, size_t capacity) const {
    if (!output || !capacity) return;
    output[0] = 0;
    switch (row) {
    case Preset:
        if (!index) { i18n::copy(output, capacity, TextId::CurrentLoopCustom); break; }
        if (index <= dmm::LoopPresetCount) {
            const auto &p = dmm::LoopPresets[index - 1];
            Settings shown;
            p.apply(shown);
            formatSpan(p.lowTenths, p.highTenths, dmm::CurrentLoop::unitText(shown), output, capacity);
        }
        break;
    case Unit:
        if (!index) i18n::copy(output, capacity, TextId::Auto);
        else std::snprintf(output, capacity, "%s", dmm::CurrentLoop::unitName(dmm::LoopUnit(index)));
        break;
    case Resolution: std::snprintf(output, capacity, "%s", index ? "1" : "0.1"); break;
    case Input: std::snprintf(output, capacity, "%s", index ? "0-20 mA" : "4-20 mA"); break;
    case Transfer: i18n::copy(output, capacity, index ? TextId::CurrentLoopSquareRoot : TextId::CurrentLoopLinear); break;
    case Readout:
        if (index) i18n::copy(output, capacity, TextId::CurrentLoopScaled);
        else std::snprintf(output, capacity, "mA");
        break;
    default: PropertyList::optionName(row, index, output, capacity); break;
    }
}

bool MeterCurrentLoopProperties::choose(unsigned row, unsigned index) {
    if (index >= options(row)) return false;
    switch (row) {
    case Preset:
        if (index) dmm::LoopPresets[index - 1].apply(settings_); // Custom keeps what is set.
        return true;
    case Unit: settings_.unit = dmm::LoopUnit(index); return true;
    case Resolution:
        settings_.flag(Settings::WholeNumbers, index);
        if (index) { settings_.lowTenths = whole(settings_.lowTenths); settings_.highTenths = whole(settings_.highTenths); }
        return true;
    case Input: settings_.flag(Settings::ZeroBased, index); return true;
    case Transfer: settings_.flag(Settings::SquareRoot, index); return true;
    case Namur: settings_.flag(Settings::Namur, index); return true;
    case Readout: settings_.flag(Settings::ScaledPrimary, index); return true;
    default: return false;
    }
}

void MeterCurrentLoopProperties::adjust(unsigned row, int steps) {
    if (row != Low && row != High) {
        if (kind(row) == PropertyKind::Choice || kind(row) == PropertyKind::Toggle) {
            const int next = int(option(row)) + steps;
            if (next >= 0 && unsigned(next) < options(row)) choose(row, unsigned(next));
        }
        return;
    }
    if (!settings_.wholeNumbers()) { setNumber(row, number(row) + steps); return; }
    setNumber(row, int32_t(std::clamp<int64_t>(int64_t(whole(number(row))) + int64_t(steps) * 10,
                                                Settings::MinimumTenths, Settings::MaximumTenths)));
}

int32_t MeterCurrentLoopProperties::number(unsigned row) const {
    return row == Low ? settings_.lowTenths : row == High ? settings_.highTenths : 0;
}

void MeterCurrentLoopProperties::setNumber(unsigned row, int32_t value) {
    const auto clamped = std::clamp(value, Settings::MinimumTenths, Settings::MaximumTenths);
    const auto aligned = settings_.wholeNumbers() ? whole(clamped) : clamped;
    if (row == Low) settings_.lowTenths = aligned;
    else if (row == High) settings_.highTenths = aligned;
}
} // namespace openosc::ui
