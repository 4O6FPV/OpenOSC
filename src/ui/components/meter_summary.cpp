#include "openosc/ui/components/meter_summary.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/measurement/dmm/function.hpp"
#include "openosc/ui/components/meter_reading.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/format/meter.hpp"
#include <cctype>
#include <cstring>
#include "openosc/measurement/dmm/ranges.hpp"
#include <algorithm>
#include <initializer_list>
#include <cstdio>

namespace openosc::ui {
void MeterSummary::create(lv_obj_t *parent, lv_obj_t *metaParent, lv_obj_t *overParent) {
    lv_obj_set_overflow_visible(parent, true); // The bar's minus, left of the block (MeterBar).
    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_set_size(root_, lv_pct(100), lv_pct(100));
    lv_obj_set_scrollable(root_, false);
    auto label = [&](lv_obj_t *owner, const char *text, int width) {
        auto *object = Elements::label(owner, text, 0, 0);
        lv_obj_set_size(object, width, 16);
        return object;
    };
    auto *meta = metaParent ? metaParent : root_;
    range_ = label(meta, "", 58);
    reference_ = label(meta, "", 150);
    secondary_ = label(overParent ? overParent : meta, "", 80);
#if !defined(OPENOSC_LITE)
    dbm_ = label(lv_obj_get_parent(secondary_), "", 1);
#endif
    relative_ = label(meta, "", 150);
    static constexpr TextId names[Columns] = {TextId::StatisticMinimum, TextId::StatisticMaximum, TextId::StatisticAverage};
    for (unsigned c = 0; c < Columns; ++c) {
        names_[c] = label(root_, tr(names[c]), ColumnWidth);
        values_[c] = label(root_, "", ColumnWidth);
    }
    compact_ = false; statisticsRows_ = true; metaY_ = statsY_ = 0;
    bar_.create(root_); // Before arrange(): it places the bar too.
#if !defined(OPENOSC_LITE)
    qc_.create(root_);  // Over the bar's place: QC check's verdict band.
#endif
    arrange();
    MeterLook look;
    look.palette = {0, 0xe2e8f0, 0x94a3b8, 0x38bdf8, 0x243449, 0, 0xf87171};
    for (auto &color : look.colors) color = look.palette.ink;
    look.colors[unsigned(MeterRole::StatNames)] = look.palette.muted;
    palette(look);
}
void MeterSummary::compact(bool on, int metaY, int statsY) {
    if (on == compact_ && metaY == metaY_ && statsY == statsY_) return;
    compact_ = on; metaY_ = metaY; statsY_ = statsY;
    arrange();
}
void MeterSummary::statisticsRows(bool rows) {
    if (rows == statisticsRows_) return;
    statisticsRows_ = rows;
    arrange();
}
void MeterSummary::arrange() {
    lv_obj_set_style_text_align(secondary_, LV_TEXT_ALIGN_RIGHT, 0);
    flowMeta();
    for (unsigned c = 0; c < Columns; ++c) centre(c); // Placed again as the values change.
    if (!compact_) bar_.top(statisticsRows_ ? BarTop : BarTopAlone);
#if !defined(OPENOSC_LITE)
    qc_.top(statisticsRows_ ? MeterQcBanner::Y : 0);
#endif
    lv_obj_set_style_text_align(range_, LV_TEXT_ALIGN_LEFT, 0);
    // Compact: the dial draws them all (AnalogDial::range, its marking).
    for (auto *label : {range_, reference_, relative_, secondary_}) lv_obj_set_hidden(label, compact_ || lv_obj_is_hidden(root_));
}
void MeterSummary::metaRow(int y, int height, int baseline, int right) {
    if (y == rowY_ && height == rowHeight_ && baseline == rowBaseline_ && right == rowRight_) return;
    rowY_ = y; rowHeight_ = height; rowBaseline_ = baseline; rowRight_ = right;
    if (!compact_) flowMeta();
}
void MeterSummary::secondaryRow(int left, int right, int y, bool centred) {
    if (left == secondaryLeft_ && right == secondaryRight_ && y == secondaryY_ && centred == secondaryCentred_) return;
    secondaryLeft_ = left; secondaryRight_ = right; secondaryY_ = y; secondaryCentred_ = centred;
    if (!compact_) flowMeta();
}
// The meta group at the texts' own widths, so no state is clipped by a box sized for another (UNKNOWN
// is wider than MANUAL): the range mode, then the range; an empty text takes no room. Digital: the
// group ends at metaRow's right, its text on the sign's baseline; with REL, at the row's top and the
// REL reference right-aligned at its bottom. The secondary reading (AC frequency, charge) under the
// digits (secondaryRow), with dBm on the same line. Compact: the dial draws them all.
void MeterSummary::flowMeta() {
#if !defined(OPENOSC_LITE)
    const bool power = *lv_label_get_text(dbm_);
    lv_obj_set_hidden(dbm_, !power || compact_ || lv_obj_is_hidden(root_));
#endif
    if (compact_) { metaLeft_ = originX_ + CompactMetaX; return; }
    const int relative = *lv_label_get_text(relative_) ? textWidth(relative_) : 0;
    lv_obj_t *const texts[] = {range_, reference_};
    int widths[2], total = 0, shown = 0;
    for (unsigned i = 0; i < 2; ++i) {
        widths[i] = *lv_label_get_text(texts[i]) ? textWidth(texts[i]) : 0;
        if (widths[i]) { total += widths[i]; ++shown; }
    }
    total += shown > 1 ? (shown - 1) * MetaGap : 0;
    int x = rowRight_ - total;
    const auto first = [&](lv_obj_t *label) { // Each on the same baseline, in its own font.
        const auto *font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
        return (relative ? rowY_ + font->line_height - font->base_line + 1 : rowBaseline_) - (font->line_height - font->base_line);
    };
    const int second = rowY_ + rowHeight_ - MetaLine + 1;
    metaLeft_ = std::min(shown ? x : rowRight_, relative ? rowRight_ - relative : rowRight_);
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_set_pos(texts[i], widths[i] ? x : rowRight_, first(texts[i]));
        lv_obj_set_size(texts[i], std::max(1, widths[i]), MetaLine);
        if (widths[i]) x += widths[i] + MetaGap;
    }
    lv_obj_set_pos(relative_, rowRight_ - relative, second);
    lv_obj_set_size(relative_, std::max(1, relative), MetaLine);
    const int secondary = *lv_label_get_text(secondary_) ? textWidth(secondary_) : 0;
#if defined(OPENOSC_LITE)
    const int secondaryX = secondaryCentred_ ? secondaryLeft_ + (secondaryRight_ - secondaryLeft_ - secondary) / 2
                                             : secondaryRight_ - secondary;
#else
    const int powerWidth = power ? textWidth(dbm_) : 0;
    int left = secondaryLeft_, right = secondaryRight_;
    if (power && secondary + MetaGap + powerWidth > right - left) {
        // A custom, narrow digits box still has the full screen available on this row.
        const int screen = lv_display_get_horizontal_resolution(lv_obj_get_display(secondary_));
        const int width = std::min(screen, secondary + MetaGap + powerWidth);
        left = std::clamp((left + right - width) / 2, 0, screen - width);
        right = left + width;
    }
    const int secondaryX = power ? left : secondaryCentred_
        ? secondaryLeft_ + (secondaryRight_ - secondaryLeft_ - secondary) / 2 : secondaryRight_ - secondary;
#endif
    lv_obj_set_pos(secondary_, secondaryX, secondaryY_);
    lv_obj_set_size(secondary_, std::max(1, secondary), MetaLine);
#if !defined(OPENOSC_LITE)
    if (power) {
        lv_obj_set_pos(dbm_, right - powerWidth, secondaryY_);
        lv_obj_set_size(dbm_, powerWidth, MetaLine);
    }
#endif
}
namespace {
// "250 Ω", "2.5 kΩ", "60 µF": the reading's unit signs, spaced from the number.
void spaced(double value, Quantity quantity, char *output, size_t capacity) {
    static constexpr const char *units[] = {"", "V", "A", "\xce\xa9", "F", "Hz"};
    char text[32];
    if (!plot::Format::quantity(value, "", text, sizeof text, 6)) { std::snprintf(output, capacity, "----"); return; }
    size_t n = std::strlen(text);
    char prefix[3] = "";
    if (n && std::strchr("pnumkMG", text[n - 1])) {
        if (text[--n] == 'u') std::snprintf(prefix, sizeof prefix, "\xc2\xb5");
        else prefix[0] = text[n];
    }
    std::snprintf(output, capacity, "%.*s %s%s", int(n), text, prefix, units[unsigned(quantity)]);
}
} // namespace
// In the reading's display units (MeterText::unit: kΩ, µF), as the reading's own unit label. A
// resistance or capacitance in the prefix of its own magnitude at the quantum of its readings
// (dmm::DisplayPrefix, Statistics' exponents; GitHub #168), as the main digits are. The number and
// its unit apart, so the caller may leave out a unit the main reading already shows.
void MeterSummary::statisticText(double value, Quantity quantity, Statistic &output, bool relative, int8_t exponent) const {
    static constexpr const char *units[] = {"", "V", "A", "Ohm", "F", "Hz"};
    const auto unit = [&](const char *raw) { std::snprintf(output.unit, sizeof output.unit, "%s", MeterText::unit(raw)); };
    output.number[0] = output.unit[0] = 0;
    if (prefix_.valid() && prefix_.quantity() == quantity) {
        const auto prefix = exponent != dmm::DisplayPrefix::Unknown ? prefix_.at(exponent) : prefix_;
        const char *prefixed = nullptr;
        if (prefix.format(value, output.number, sizeof output.number, prefixed)) { unit(prefixed); return; }
    }
    if (resolution_.valid() && resolution_.quantity() == quantity &&
        resolution_.format(value, "", output.number, sizeof output.number, relative)) { unit(resolution_.unit()); return; }
    if (quantity == Quantity::Temperature) { std::snprintf(output.number, sizeof output.number, "----"); return; }
    char text[24];
    const char *base = units[unsigned(quantity)];
    if (!plot::Format::quantity(value, base, text, sizeof text, dmm::Resolution::MaxDigits)) {
        std::snprintf(output.number, sizeof output.number, "----");
        return;
    }
    // The number and its SI prefix, then the prefixed unit in its display form.
    const size_t length = std::strlen(text), plain = std::strlen(base);
    const size_t prefixed = length >= plain + 1 && std::isalpha(uint8_t(text[length - plain - 1])) ? plain + 1 : plain;
    const size_t cut = length - std::min(prefixed, length);
    unit(text + cut);
    text[cut] = 0;
    std::snprintf(output.number, sizeof output.number, "%s", text);
}
int MeterSummary::textWidth(lv_obj_t *label) {
    lv_point_t size;
    lv_text_get_size(&size, lv_label_get_text(label), lv_obj_get_style_text_font(label, LV_PART_MAIN), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}
// A column of MIN/MAX/AVG's row (both faces, as on the dial): the name and the value side by side,
// the pair centred in the column's third.
void MeterSummary::centre(unsigned c) {
    const int y = compact_ ? statsY_ : NameY;
    const int name = textWidth(names_[c]);
    const int value = MeterReading::contentWidth(values_[c]);
    const int x = columnX(c) + std::max(0, (ColumnWidth - name - CompactNameGap - value) / 2);
    lv_obj_set_pos(names_[c], x, y);
    lv_obj_set_size(names_[c], name, CompactRow);
    lv_obj_set_pos(values_[c], x + name + CompactNameGap, y);
    lv_obj_set_size(values_[c], std::max(1, std::min(value, ColumnWidth - name - CompactNameGap)), CompactRow);
}
namespace {
constexpr MeterRole valueRoles[MeterSummary::Columns] = {MeterRole::Minimum, MeterRole::Maximum, MeterRole::Average};
void font(lv_obj_t *label, const lv_font_t *font) {
    if (lv_obj_get_style_text_font(label, LV_PART_MAIN) != font) lv_obj_set_style_text_font(label, font, 0);
}
#if defined(OPENOSC_LITE)
const char *secondaryLabel(const dmm::Result &result, char *frequency, size_t capacity) {
    if (!result.secondary.valid()) return "";
#else
const char *secondaryLabel(const dmm::Result &result, const char *charge, char *frequency, size_t capacity) {
    if (!result.secondary.valid()) return charge ? charge : "";
#endif
    const char *text = result.secondaryText;
    if (result.secondary.quantity != Quantity::Frequency) return text;
    const size_t length = std::strlen(text);
    if (length < 3 || std::strcmp(text + length - 2, "Hz")) return text;
    size_t number = length - 2;
    const bool kilo = text[number - 1] == 'K' || text[number - 1] == 'k';
    if (kilo) --number;
    while (number && text[number - 1] == ' ') --number;
    if (!number || text[number - 1] < '0' || text[number - 1] > '9') return text;
    std::snprintf(frequency, capacity, "%.*s %s", static_cast<int>(number), text, kilo ? "kHz" : "Hz");
    return frequency;
}
} // namespace
void MeterSummary::palette(const MeterLook &look) {
    look_ = look;
    for (unsigned c = 0; c < Columns; ++c) {
        Elements::textColor(names_[c], look.color(MeterRole::StatNames));
        font(names_[c], look.text(MeterRole::StatNames, CompactFont));
        Elements::textColor(values_[c], look.color(valueRoles[c]));
    }
    Elements::textColor(reference_, look.color(MeterRole::Range));
    Elements::textColor(relative_, look.color(MeterRole::Range));
    font(relative_, look.text(MeterRole::Range, CompactFont));
    Elements::textColor(secondary_, look.color(MeterRole::Secondary));
#if !defined(OPENOSC_LITE)
    Elements::textColor(dbm_, look.color(MeterRole::Secondary));
#endif
    font(reference_, look.text(MeterRole::Range, CompactFont));
    font(secondary_, look.text(MeterRole::Secondary, CompactFont));
#if !defined(OPENOSC_LITE)
    font(dbm_, look.text(MeterRole::Secondary, CompactFont));
#endif
    font(range_, look.text(MeterRole::Mode, CompactFont));
    flowMeta(); // The texts' widths follow their fonts.
    for (unsigned c = 0; c < Columns; ++c) centre(c);
    bar_.palette(look.palette);
}
void MeterSummary::visible(bool value) {
#if !defined(OPENOSC_LITE)
    if (!value && qc_.active()) qc({});
#endif
    lv_obj_set_hidden(root_, !value);
    for (auto *label : {range_, reference_, relative_, secondary_}) lv_obj_set_hidden(label, !value || compact_); // Compact: on the dial.
#if !defined(OPENOSC_LITE)
    lv_obj_set_hidden(dbm_, !value || compact_ || !*lv_label_get_text(dbm_));
#endif
}
#if defined(OPENOSC_LITE)
void MeterSummary::update(const dmm::Result &result, const dmm::Statistics *statistics, uint32_t accent, double reference,
                          bool relative, bool peerRelative, const char *primaryUnit) {
#else
void MeterSummary::update(const dmm::Result &result, const dmm::Statistics *statistics, uint32_t accent,
                          double reference, bool relative, bool peerRelative, const char *charge, const char *primaryUnit,
                          const dmm::Result *gauge, unsigned dbmOhms, const char *secondaryRight) {
#endif
    const double offset = relative ? reference : 0;
    if (const auto resolution = dmm::Resolution::of(result); resolution.valid()) {
        resolution_ = resolution;
        prefix_ = dmm::DisplayPrefix::of(result);
    }
    char frequency[sizeof result.secondaryText + 1];
#if defined(OPENOSC_LITE)
    bool changed = Elements::setText(secondary_, secondaryLabel(result, frequency, sizeof frequency));
#else
    bool changed = Elements::setText(secondary_, secondaryLabel(result, charge, frequency, sizeof frequency));
    char power[40] = "";
    double dbm;
    if (secondaryRight && *secondaryRight) {
        std::snprintf(power, sizeof power, "%s", secondaryRight);
    } else if (dbmOhms && !relative && !peerRelative && dmm::Functions::voltageDbm(result, dbmOhms, dbm)) {
        char number[16];
        if (Decimal::fixed(dbm, 2, number, sizeof number))
            std::snprintf(power, sizeof power, "%s dBm @%uΩ", number, dbmOhms);
    }
    changed |= Elements::setText(dbm_, power);
#endif
    if (relative) {
        char value[sizeof(Statistic::number) + sizeof(Statistic::unit)], text[48];
        if (result.primary.quantity == Quantity::Temperature) {
            Statistic shown;
            statisticText(reference, result.primary.quantity, shown);
            std::snprintf(value, sizeof value, "%s%s", shown.number, shown.unit);
        } else spaced(reference, result.primary.quantity, value, sizeof value);
        i18n::format<TextId::MeterRelativeReference>(text, sizeof text, value); changed |= Elements::setText(relative_, text);
    } else changed |= Elements::setText(relative_, peerRelative ? tr(TextId::MeterRelativeController) : "");
    // The range stays under REL: the reference has its own line.
#if defined(OPENOSC_LITE)
    const auto &rangeReading = result;
#else
    const auto &rangeReading = gauge ? *gauge : result;
#endif
    const bool temperature = rangeReading.primary.quantity == Quantity::Temperature;
    if (temperature) changed |= Elements::setText(reference_, tr(TextId::Temperature));
    else if (const double fullScale = dmm::Ranges::fullScale(rangeReading); fullScale > 0) {
        char value[32];
        spaced(fullScale, rangeReading.primary.quantity, value, sizeof value);
        changed |= Elements::setText(reference_, value); // "6.6 V" after AUTO / MANUAL.
    } else changed |= Elements::setText(reference_, "");
    changed |= Elements::setText(range_, temperature ? "" : tr(rangeReading.range == dmm::RangeMode::Auto ? TextId::RangeAuto
                                         : rangeReading.range == dmm::RangeMode::Manual ? TextId::RangeManual : TextId::RangeUnknown));
    if (changed) flowMeta();
    Elements::textColor(range_, accent);
    // The names stay while statistics are shown. An empty period or one for another quantity shows "--".
    const bool shown = statistics != nullptr;
    const auto view = shown ? dmm::StatisticsView::of(*statistics, result.primary.quantity, offset) : dmm::StatisticsView{};
    char texts[Columns][sizeof(Statistic::number) + sizeof(Statistic::unit)] = {};
    if (shown && !view.valid)
        for (auto &text : texts) std::snprintf(text, sizeof text, "--");
    if (view.valid) {
        const double numbers[Columns] = {view.minimum, view.maximum, view.average};
        const int8_t exponents[Columns] = {view.minimumExponent, view.maximumExponent, view.averageExponent};
        Statistic values[Columns];
        for (unsigned c = 0; c < Columns; ++c)
            statisticText(numbers[c], view.quantity, values[c], relative || peerRelative, exponents[c]);
        // The unit once, beside the main digits, when all three are in it (GitHub #185); else each its own.
        bool shared = primaryUnit && *primaryUnit;
        for (const auto &value : values) shared = shared && !std::strcmp(value.unit, primaryUnit);
        for (unsigned c = 0; c < Columns; ++c)
            std::snprintf(texts[c], sizeof texts[c], "%.23s%.11s", values[c].number, shared ? "" : values[c].unit);
    }
    // The three in CompactFont beside their names, each in its own typeface (both faces, as on the dial).
    for (unsigned c = 0; c < Columns; ++c) {
        MeterReading::show(values_[c], texts[c], look_.text(valueRoles[c], CompactFont));
        centre(c);
        // Statistics Off or Trend: neither names nor values.
        lv_obj_set_hidden(names_[c], !shown);
        lv_obj_set_hidden(values_[c], !shown);
    }
}
} // namespace openosc::ui
