#include "openosc/ui/screens/meter_screen.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/i18n/utf8.hpp"
#include <algorithm>
#include <cstdio>
#include "openosc/ui/format/meter.hpp"
#include "openosc/ui/components/meter_reading.hpp"
#include "openosc/ui/components/function_icon.hpp"
#include "openosc/ui/components/meter_bar.hpp"
#include "openosc/ui/components/meter_summary.hpp"
#include "openosc/ui/components/meter_style.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/measurement/dmm/terminals.hpp"
#include "openosc/measurement/dmm/resolution.hpp"
#include "openosc/plugin/abi.h"
#include <cstring>
#include <initializer_list>

namespace openosc::ui {
#if !defined(OPENOSC_LITE)
namespace {
// A 4-20 mA loop state's tag (GitHub #276): "" in span or without a reading.
const char *loopTagText(dmm::LoopSpanState state) {
    switch (state) {
    case dmm::LoopSpanState::Open: return tr(TextId::LoopSpanOpen);
    case dmm::LoopSpanState::FaultLow: return tr(TextId::LoopSpanFaultLow);
    case dmm::LoopSpanState::Below: return tr(TextId::LoopSpanLow);
    case dmm::LoopSpanState::Above: return tr(TextId::LoopSpanHigh);
    case dmm::LoopSpanState::FaultHigh: return tr(TextId::LoopSpanFaultHigh);
    default: return "";
    }
}
} // namespace
#endif
namespace {
constexpr unsigned Mode = unsigned(MeasurementMode::Multimeter);
// Rows from a line's top to its baseline, and to the top of its capitals.
int baseline(const lv_font_t *font) { return font->line_height - font->base_line; }
int capTop(const lv_font_t *font) {
    lv_font_glyph_dsc_t glyph;
    if (!lv_font_get_glyph_dsc(font, &glyph, 'H', 0)) return 0;
    return baseline(font) - (glyph.box_h + glyph.ofs_y);
}
// The function sign's DC/AC letters (FunctionSymbols: the 24 px UI font, its line centred in the sign).
const lv_font_t *signFont() { return Elements::font(24); }
int signLine() { return (FunctionIcon::Height - signFont()->line_height) / 2; }
#if !defined(OPENOSC_LITE)
// The reading's mark (MeterReading::show): ~ for an alternating quantity, + for one with a sign.
char markOf(dmm::Function function) {
    using F = dmm::Function;
    switch (function) {
    case F::VoltageAc: case F::MillivoltsAc: case F::CurrentAc: case F::MilliampsAc: return '~';
    case F::VoltageDc: case F::MillivoltsDc: case F::CurrentDc: case F::MilliampsDc: case F::Temperature: return '+';
    default: return 0;
    }
}
#endif
}
void MeterScreen::activate(const ApplicationState &) {
#if !defined(OPENOSC_LITE)
    temperatureAxis_.reset();
    currentLoop_ = false;
#endif
    cards(dmm::Function::Unknown, false, false, ParameterBar::Count, "");
    host_.status(TextId::NoData, StatusTone::Warning);
#if OPENOSC_PLUGINS
    indicator_ = {}; // Until the next reading.
    pluginFace_.picture(nullptr, 0);
#endif
    styled_ = false; // The theme was applied again: so are the DMM colours.
    style(face_, palette_, appearance_);
    layout(analog_);
    host_.functionIcon().show(dmm::Function::Unknown, false, look_.color(MeterRole::Function));
    host_.functionIcon().warning(false); // As the digits: style() gave them their own colour back.
    host_.elements().text(ElementId::Unit, "");
    reading("----.--", DataStatus::NoData);
    host_.elements().text(ElementId::Details, tr(TextId::MeterWaiting));
    host_.elements().text(ElementId::Measurements, "");
    host_.meterSummary().update({}, nullptr, look_.color(MeterRole::Mode));
    feed({}, DataStatus::NoData, nullptr);
}
// The DMM's reading, components and cards follow the selected palette and appearance overrides.
void MeterScreen::style(unsigned face, unsigned palette, const MeterAppearance &appearance) {
    if (styled_ && face == face_ && palette == palette_ && appearance == appearance_) return;
    face_ = face; palette_ = palette; appearance_ = appearance; styled_ = true;
    const auto &theme = host_.theme();
    auto parameters = theme.elements[Mode][unsigned(ElementId::Parameters)];
    look_ = MeterStyles::look(palette, face, appearance, theme, parameters.color);
#if OPENOSC_PLUGINS
    own_ = look_;
#endif
    auto &elements = host_.elements();
    auto *panel = host_.meterPanel();
    lv_obj_set_pos(panel, 0, ScreenLayout::Top); // The whole body: the soft keys draw their own cards over it.
    lv_obj_set_size(panel, 320, ScreenLayout::Body);
    lv_obj_set_hidden(panel, false);
    auto *unit = elements.get(ElementId::Unit);
    // The unit in its role's typeface at the theme's size (24: IBM Plex Sans or Noto Sans Mono 24).
    const auto *unitFont = look_.text(MeterRole::Unit, theme.elements[Mode][unsigned(ElementId::Unit)].font);
    if (lv_obj_get_style_text_font(unit, LV_PART_MAIN) != unitFont) lv_obj_set_style_text_font(unit, unitFont, 0);
    parameters.color = look_.color(MeterRole::CardSelection);
    const auto &colors = look_.palette;
    host_.parameters().palette(theme, parameters, {colors.panel, colors.line, colors.muted});
    // An explicit Card text colours the selected card's text too (Card frame: only its frame);
    // Default keeps the theme's behaviour: the selected text in the frame's colour.
    host_.parameters().text(look_.text(MeterRole::CardText, parameters.font), look_.color(MeterRole::CardText),
                            appearance[MeterRole::CardText].color != MeterRoleStyle::Inherit);
    // The info line's font at the layout's size; nothing is shown or hidden here (a menu may be open).
    const unsigned details = analog_ ? MeterSummary::CompactFont : theme.elements[Mode][unsigned(ElementId::Details)].font;
    auto *line = elements.get(ElementId::Details);
    if (lv_obj_get_style_text_font(line, LV_PART_MAIN) != look_.text(MeterRole::Details, details))
        lv_obj_set_style_text_font(line, look_.text(MeterRole::Details, details), 0);
    paint();
}
void MeterScreen::paint() {
    auto *panel = host_.meterPanel();
#if OPENOSC_PLUGINS
    look_ = own_;
    lv_obj_remove_event_cb(panel, drawBand);
    if (indicator_.kind && !banded()) {
        MeterStyles::indicate(look_, indicator_.kind);
        look_.colors[unsigned(MeterRole::Background)] = look_.palette.background = indicator_.rgb;
    } else if (banded()) {
        lv_obj_add_event_cb(panel, drawBand, LV_EVENT_DRAW_MAIN, this);
        if (!indicator_.analog) // The texts on the band. The analog display has none there.
            for (const auto role : {MeterRole::Function, MeterRole::Details, MeterRole::Mode, MeterRole::Range}) look_.colors[unsigned(role)] = 0;
        if (indicator_.unitAbove) look_.colors[unsigned(MeterRole::Unit)] = 0;
    }
    lv_obj_invalidate(panel);
#endif
    lv_obj_set_style_bg_color(panel, lv_color_hex(look_.color(MeterRole::Background)), 0);
    auto &elements = host_.elements();
    Elements::textColor(elements.get(ElementId::Reading), look_.color(MeterRole::Reading));
    Elements::textColor(elements.get(ElementId::Unit), look_.color(MeterRole::Unit));
    Elements::textColor(elements.get(ElementId::Details), look_.color(MeterRole::Details));
    Elements::textColor(elements.get(ElementId::Measurements), look_.palette.ink);
    host_.meterSummary().palette(look_);
#if !defined(OPENOSC_LITE)
    host_.meterTrend().palette(look_);
#endif
    host_.dial().palette(look_);
}
#if OPENOSC_PLUGINS
void MeterScreen::indicate(unsigned kind, uint32_t rgb) {
    if (kind > OSC_INDICATOR_TOP) kind = OSC_INDICATOR_OFF;
    // Black text and the jack symbols must stay legible even with a dark custom swatch.
    if (!rgb) rgb = MeterStyles::indicator(kind).background;
    else if ((rgb >> 16) * 299 + ((rgb >> 8) & 255) * 587 + (rgb & 255) * 114 < 145000)
        rgb = (rgb >> 1 & 0x7f7f7f) + 0x808080;
    const Indicator indicator{uint8_t(kind), analog_, !analog_ && largeReading_, rgb};
    if (indicator == indicator_) return;
    indicator_ = indicator;
    paint();
}
bool MeterScreen::banded() const { return indicator_.kind == OSC_INDICATOR_TOP; }
lv_area_t MeterScreen::band() const {
    const auto &block = analog_ ? analogSpans_[unsigned(AnalogBlock::Dial)] : digitalSpans_[unsigned(DigitalBlock::Reading)];
    const bool first = block.y - ScreenLayout::Top < ScreenLayout::ButtonsHeight / 2; // No block above it.
    const int top = first ? int(ScreenLayout::Top) : analog_ ? block.y : signY_ - BandMargin;
    const int bottom = analog_ ? std::max(block.y, top + AnalogBand - 1) : signY_ + FunctionIcon::Height + BandMargin - 1;
    return {0, top, 319, bottom};
}
void MeterScreen::drawBand(lv_event_t *event) {
    const auto &self = *static_cast<const MeterScreen *>(lv_event_get_user_data(event));
    lv_draw_rect_dsc_t band;
    lv_draw_rect_dsc_init(&band);
    band.bg_color = lv_color_hex(self.indicator_.rgb);
    const auto area = self.band();
    lv_draw_rect(lv_event_get_layer(event), &band, &area);
}
#endif
// Digital (ScreenLayout::digital): the reading block is the sign row (function sign, jacks) over
// the 64..80 px digits with their unit beside or above them at the right edge, the measurements block
// the summary (MIN/MAX/AVG, bar; its meta group at the sign row's right) or the trend. Analog (ScreenLayout::analog): the dial
// block is the sign and the meta row (range mode, range, AC frequency) over the 92 px dial with RMS
// and the jacks as its marking; the measurements block MIN/MAX/AVG on one row; the reading block
// the 64 px digits with their unit, centred. Both reading rows are MeterReading::showRow's (GitHub
// #185). The soft keys are the order's Buttons block. The theme's x, widths and fonts stay; its y
// inside a block are taken relative to its default body top.
void MeterScreen::layout(bool analog) {
    analog_ = analog;
    const auto *t = host_.theme().elements[Mode];
    const auto &reading = t[unsigned(ElementId::Reading)], &unit = t[unsigned(ElementId::Unit)];
    const auto &details = t[unsigned(ElementId::Details)], &rows = t[unsigned(ElementId::Measurements)];
    auto &elements = host_.elements();
    auto *summary = elements.get(ElementId::Measurements), *line = elements.get(ElementId::Details);
    auto *value = elements.get(ElementId::Reading);
    const auto place = [](lv_obj_t *object, int x, int y, int w, int h) { lv_obj_set_pos(object, x, y); lv_obj_set_size(object, w, h); };
    host_.functionIcon().visible(true);
    host_.meterSummary().bar(!analog && bar_);
    MeterReading::release(line);
    Elements::textColor(line, look_.color(MeterRole::Details));
    if (analog) {
        ScreenLayout::analog(analogOrder_, statistics_, analogSpans_);
        const auto &dial = analogSpans_[unsigned(AnalogBlock::Dial)], &stats = analogSpans_[unsigned(AnalogBlock::Measurements)];
        // The summary spans the body: its meta row goes with the dial, its statistics row stands alone.
        place(summary, rows.x, ScreenLayout::Top, rows.width, ScreenLayout::Body);
        host_.meterSummary().origin(rows.x); // The panel's x of the block (the meta group lives on the panel).
        host_.meterSummary().compact(true, dial.y - ScreenLayout::Top, stats.shown ? stats.y - ScreenLayout::Top - AnalogStatsLift : -1);
        host_.meterSummary().statisticsRows(true);
        host_.functionIcon().place(reading.x, dial.y + 1);
        host_.dial().place(reading.x, dial.y + ScreenLayout::DialOffset, reading.width, ScreenLayout::DialHeight);
        const auto &row = analogSpans_[unsigned(AnalogBlock::Reading)];
        readingBox_ = {reading.x, row.y, reading.x + reading.width - 1, row.y + row.height - 1};
        // The jacks (RMS, VFC) at the top right, their capitals' top on the sign's; the dial's marking
        // (the AC frequency) right under them.
        const auto *jacksFont = look_.text(MeterRole::Details, MeterSummary::CompactFont);
        const int jacks = rows.x + rows.width / 2, signTop = dial.y + 1;
        const int jacksY = signTop + signLine() + capTop(signFont()) - capTop(jacksFont);
        place(line, jacks, jacksY, rows.x + rows.width - jacks, MeterSummary::CompactRow);
        lv_obj_set_style_text_font(line, jacksFont, 0);
        lv_obj_set_style_text_align(line, LV_TEXT_ALIGN_RIGHT, 0);
        host_.dial().markingRow(jacksY + MeterSummary::CompactRow - (dial.y + ScreenLayout::DialOffset));
        // HOLD right of the sign (update() places it after the sign's ink), its capitals' top on the sign's.
        holdY_ = signTop + signLine() + capTop(signFont()) - capTop(Elements::font(AnalogDial::HoldFont));
        lv_obj_set_hidden(value, false);
        host_.buttons(analogSpans_[unsigned(AnalogBlock::Buttons)].y);
    } else {
        // With MIN/MAX/AVG and the bar (or the trend) the blocks keep their fixed rows. Otherwise the
        // measurements block holds only what is shown and the free rows are equal gaps: above the
        // sign row, between the digits and the measurements, below them (two when nothing is shown).
#if defined(OPENOSC_LITE)
        const bool full = statistics_ && bar_;
#else
        const bool band = bar_ || qcBand_; // The bar's place: the bar, or QC check's band over it.
        const bool full = statistics_ && (band || trend_);
#endif
        int top = -1, digits = 0; // The reading's top inside its block (-1: centred) and its digit size.
        int centred = 0; // Nothing below the reading: centre() uses only these rows of its block (0: all).
#if defined(OPENOSC_LITE)
        if (full) ScreenLayout::digital(digital_, statistics_, true, digitalSpans_);
#else
        if (browsing_) {
            using L = ScreenLayout;
            constexpr int height = L::DigitalMeasurements + MeterTrend::ExtraHeight;
            const int heights[] = {L::Body - height - L::ButtonsHeight, height, L::ButtonsHeight};
            L::stack(digital_, heights, digitalSpans_);
            digits = L::Digits - MeterTrend::ExtraHeight;
        } else if (full) ScreenLayout::digital(digital_, statistics_, band, digitalSpans_);
#endif
        else {
            using L = ScreenLayout;
#if defined(OPENOSC_LITE)
            const int content = statistics_ ? MeterSummary::StatisticsRows : bar_ ? MeterBar::Rows : 0;
#else
            const int content = statistics_ ? MeterSummary::StatisticsRows : qcBand_ ? MeterQcBanner::Height : bar_ ? MeterBar::Rows : 0;
#endif
            // The block's rows above its content (MIN/MAX/AVG still Lowered within the gap).
            const int lead = statistics_ ? MeterSummary::NameY - MeterSummary::Lowered : 0;
            // The reading's rows: the sign row, the digits, the AC frequency's row under them.
            const int extra = L::SignRow + L::SecondaryRow;
            const int gaps = content ? 3 : 2, room = L::Body - L::ButtonsHeight - content;
            digits = L::Digits;
            for (int size : {L::LargeDigits, 72})
                if (room - extra - size >= gaps * MinGap) { digits = size; break; }
            const int gap = std::max(0, (room - extra - digits) / gaps);
            const int readingRows = content ? gap + extra + digits + gap - lead : room;
            const int heights[] = {readingRows, content ? L::Body - L::ButtonsHeight - readingRows : 0, L::ButtonsHeight};
            L::stack(digital_, heights, digitalSpans_);
            top = gap;
            // With nothing shown the digits stay as far under the sign as with MIN/MAX/AVG alone (the
            // Statistics display): centred in that display's reading rows, from this sign row.
            if (!content) {
                const int below = std::max(0, (L::Body - L::ButtonsHeight - MeterSummary::StatisticsRows - extra - digits) / 3);
                centred = gap + extra + digits + below - (MeterSummary::NameY - MeterSummary::Lowered);
            }
        }
        const auto &body = digitalSpans_[unsigned(DigitalBlock::Reading)], &meter = digitalSpans_[unsigned(DigitalBlock::Measurements)];
        readingBottom_ = body.y + (centred ? centred : body.height); // centre(): the digits between the sign row and here.
        digits_ = digits ? digits : ScreenLayout::digitsFor(body.height - ScreenLayout::SecondaryRow);
        const int grown = digits_ - ScreenLayout::Digits;
        // Centred in its block over the AC frequency's row.
        const int inside = top >= 0 ? top : (body.height - ScreenLayout::SecondaryRow - ScreenLayout::DigitalReading - grown) / 2;
        const int dy = body.y + inside - ThemeBodyTop;
        signY_ = unit.y + dy; // The sign row: the function sign's top.
        host_.functionIcon().place(reading.x, signY_);
        place(summary, rows.x, meter.y, rows.width, meter.height);
        host_.meterSummary().compact(false);
        host_.meterSummary().statisticsRows(statistics_);
        // The jacks' line on the DC/AC letters' baseline (meta() places it after the sign's ink).
        const auto *detailsFont = look_.text(MeterRole::Details, details.font);
        place(line, details.x, signBaseline() - baseline(detailsFont), details.width, detailsFont->line_height);
        detailsX_ = details.x; detailsWidth_ = details.width;
        host_.meterSummary().origin(rows.x);
        lv_obj_set_style_text_font(line, detailsFont, 0);
        lv_obj_set_style_text_align(line, LV_TEXT_ALIGN_LEFT, 0);
        // The digits and their unit share the theme's reading box.
        // The same place on every digital display (primary, statistics, trend).
        readingBox_ = {reading.x, reading.y + dy + ReadingDrop, reading.x + reading.width - 1, reading.y + dy + ReadingDrop + reading.height + grown - 1};
        lv_obj_set_hidden(value, !reading.visible);
        host_.buttons(digitalSpans_[unsigned(DigitalBlock::Buttons)].y);
    }
    host_.dial().visible(analog);
#if OPENOSC_PLUGINS
    if (banded()) lv_obj_invalidate(host_.meterPanel()); // The band goes with the sign row.
#endif
    char shown[64]; // Its own copy: the label's text changes with the font.
    utf8::copy(shown, sizeof shown, MeterReading::text(value));
    this->reading(shown, shownState_, standalone_); // The row in its new box (an order changes no reading).
}
// The sign row's texts: the jacks SideGap after the sign's own ink (DC, AC, a symbol: its width), the
// meta group (AUTO/MANUAL, range) at the right, against the reading's right edge, or SideGap left of
// the unit's text when the large reading puts the unit there; the jacks' line ends MetaClear before it.
// Digital: the digits' ink (the font in use: its '8'), with the AC frequency's line under them when
// shown, centred between the sign row and the reading block's end; the frequency follows them.
void MeterScreen::centre() {
    if (analog_) return;
    auto &elements = host_.elements();
    auto *label = elements.get(ElementId::Reading), *unit = elements.get(ElementId::Unit);
    auto &summary = host_.meterSummary();
    const auto *font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
    lv_font_glyph_dsc_t glyph;
    const bool ink = lv_font_get_glyph_dsc(font, &glyph, '8', 0) && glyph.box_h;
    const int top = ink ? readingBaseline_ - (glyph.ofs_y + glyph.box_h) : readingBaseline_ - baseline(font);
    int bottom = ink ? readingBaseline_ - glyph.ofs_y : readingBaseline_;
    auto *secondary = summary.secondary();
#if defined(OPENOSC_LITE)
    if (*lv_label_get_text(secondary))
#else
    if (*lv_label_get_text(secondary) || *lv_label_get_text(summary.dbm()))
#endif
        bottom = readingBaseline_ + SecondaryGap + baseline(lv_obj_get_style_text_font(secondary, LV_PART_MAIN));
    const int from = signY_ + FunctionIcon::Height, to = readingBottom_;
    const int shift = (from + to - top - bottom) / 2;
    if (lv_obj_get_style_y(label, LV_PART_MAIN) != readingY_ + shift) lv_obj_set_y(label, readingY_ + shift);
    if (unitMoves_ && lv_obj_get_style_y(unit, LV_PART_MAIN) != unitY_ + shift) lv_obj_set_y(unit, unitY_ + shift);
    // Screen coordinates over the trend, under the digits.
    summary.secondaryRow(readingBox_.x1, readingBox_.x2 + 1, readingBaseline_ + shift + SecondaryGap, !largeReading_);
}
int MeterScreen::signBaseline() const { return signY_ + signLine() + baseline(signFont()); }
void MeterScreen::meta() {
    if (analog_) return;
    auto &elements = host_.elements();
    const auto &theme = host_.theme().elements[Mode];
    auto *unit = elements.get(ElementId::Unit);
    int right = readingBox_.x2 + 1;
    const char *suffix = lv_label_get_text(unit);
    if (largeReading_ && !standalone_ && !lv_obj_is_hidden(unit) && suffix && *suffix) {
        // Above the digits the unit fills the theme's badge, right-aligned (MeterReading::showRow).
        const auto &badge = theme[unsigned(ElementId::Unit)];
        lv_point_t size;
        lv_text_get_size(&size, suffix, lv_obj_get_style_text_font(unit, LV_PART_MAIN), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        right = std::min<int>(right, badge.x + badge.width - int(size.x) - SideGap);
    }
    auto &summary = host_.meterSummary();
    summary.metaRow(signY_ - ScreenLayout::Top, FunctionIcon::Height, signBaseline() - ScreenLayout::Top, right);
    const auto &details = theme[unsigned(ElementId::Details)];
    const int jacksX = theme[unsigned(ElementId::Reading)].x + host_.functionIcon().ink() + SideGap;
    const int width = std::clamp(summary.metaLeft() - MetaClear - jacksX, 1, std::max(1, int(details.x + details.width) - jacksX));
    auto *line = elements.get(ElementId::Details);
    if (jacksX != detailsX_) { detailsX_ = jacksX; lv_obj_set_x(line, jacksX); }
    if (width != detailsWidth_) { detailsWidth_ = width; lv_obj_set_width(line, width); }
    // The jacks' line ("VFC  MEAN  RMS  COM+V") in the theme's size, else smaller (12, then the
    // condensed 11) when the meta group leaves it too little room; on the sign's baseline in any.
    const lv_font_t *const sizes[] = {look_.text(MeterRole::Details, details.font), look_.text(MeterRole::Details, 12), Elements::font(11)};
    const char *text = lv_label_get_text(line);
    const lv_font_t *font = sizes[0];
    for (const auto *size : sizes) {
        font = size;
        lv_point_t extent;
        lv_text_get_size(&extent, text, size, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (extent.x <= width) break;
    }
    if (lv_obj_get_style_text_font(line, LV_PART_MAIN) != font) lv_obj_set_style_text_font(line, font, 0);
    const int y = signBaseline() - baseline(font);
    if (lv_obj_get_style_y(line, LV_PART_MAIN) != y) lv_obj_set_y(line, y);
    if (lv_obj_get_style_height(line, LV_PART_MAIN) != font->line_height) lv_obj_set_height(line, font->line_height);
}
void MeterScreen::arrangement(const DigitalArrangement &digital, const AnalogArrangement &analog, bool shown) {
    if (!digital.valid() || !analog.valid() || (digital == digital_ && analog == analogOrder_)) return;
    digital_ = digital; analogOrder_ = analog;
    if (shown) layout(analog_);
}
#if defined(OPENOSC_LITE)
void MeterScreen::cards(dmm::Function function, bool beeper, bool currentInput, unsigned focus, const char *unit) {
#else
void MeterScreen::cards(dmm::Function function, bool beeper, bool currentInput, unsigned focus, const char *unit, MeterF4 f4) {
#endif
    // The zones stand over F1..F4: their signs say the functions, the selected one its unit; no key names.
    auto &bar = host_.parameters();
    for (unsigned i = 0; i < ParameterBar::Count; ++i) bar.item(i, "", i == focus ? unit : "");
    bar.select(focus);
#if defined(OPENOSC_LITE)
    host_.meterCards().show(function, beeper, currentInput, look_.color(MeterRole::CardActive), look_.color(MeterRole::CardInactive));
#else
    host_.meterCards().show(function, beeper, currentInput, look_.color(MeterRole::CardActive), look_.color(MeterRole::CardInactive),
                            currentInput ? f4.currentLoop : f4.temperature);
#endif
    host_.meterCards().visible(true);
}
void MeterScreen::reading(const char *text, DataStatus state, bool standalone) {
    const auto &theme = host_.theme().elements[Mode];
    const auto &box = theme[unsigned(ElementId::Reading)];
    const auto &unit = theme[unsigned(ElementId::Unit)];
    auto &elements = host_.elements();
    auto *label = elements.get(ElementId::Reading);
    // The theme's default Digits takes the block's size (digitsFor); a larger Reading font is kept up to it.
    const int font = analog_ ? box.font : box.font == ScreenLayout::Digits ? digits_ : std::min<int>(box.font, digits_);
#if OPENOSC_PLUGINS
    const auto fonts = pluginFace_.reading(look_.face, unsigned(font), text);
    if (pluginFace_.takeChange()) lv_obj_refresh_style(label, LV_PART_ANY, LV_STYLE_TEXT_FONT);
#else
    const auto fonts = MeterStyles::reading(look_.face, unsigned(font));
#endif
    const bool centred = standalone || state == DataStatus::Overload;
    shownState_ = state;
    standalone_ = centred;
    // The digital badge on the sign row (the function sign's top and height), in any order.
    const int unitY = analog_ ? readingBox_.y1 + unit.y - box.y : signY_;
    const lv_area_t unitBadge{unit.x, unitY, unit.x + unit.width - 1, unitY + unit.height - 1};
    using Placement = MeterReading::UnitPlacement;
    const auto placement = analog_ ? Placement::CentredRow : largeReading_ ? Placement::Above : Placement::Inline;
    const bool changed = MeterReading::showRow(label, elements.get(ElementId::Unit), text, fonts, readingBox_, unitBadge, placement,
#if defined(OPENOSC_LITE)
                                               UnitGap, centred);
#else
                                               UnitGap, centred, mark_);
#endif
    readingY_ = lv_obj_get_style_y(label, LV_PART_MAIN); unitY_ = lv_obj_get_style_y(elements.get(ElementId::Unit), LV_PART_MAIN); // As showRow set them.
    readingBaseline_ = readingBox_.y1 + baseline(fonts.fonts[0]);
    unitMoves_ = placement == Placement::Inline || centred; // Above: the unit in the sign row.
    centre();
    meta();
    // The 64 px digits redraw beyond their box (LVGL's extra draw margin of the face). Where that
    // reaches the soft keys next to the reading block, the keys are redrawn whole with it: a card
    // cut by the margin's edge would not repaint exactly as a whole redraw (its sign lines).
    if (!changed) return;
    static constexpr int DrawMargin = 20; // Over the faces' extra draw size at 80 px.
    lv_obj_update_layout(label);
    lv_area_t reach, keys;
    lv_obj_get_coords(label, &reach);
    auto *bar = elements.get(ElementId::Parameters);
    lv_obj_get_coords(bar, &keys);
    const bool reaches = reach.y2 + DrawMargin >= keys.y1 && reach.y1 - DrawMargin <= keys.y2 &&
                         reach.x2 + DrawMargin >= keys.x1 && reach.x1 - DrawMargin <= keys.x2;
    if (!lv_obj_is_hidden(bar) && reaches) lv_obj_invalidate(bar);
}
void MeterScreen::feed(const dmm::Result &result, DataStatus status, const dmm::RelativeReading *relative) {
    if (analog_) {
#if defined(OPENOSC_LITE)
        const auto bar = dmm::BarReading::from(result, status, relative);
#else
        const auto bar = dmm::BarReading::from(result, status, relative, &temperatureAxis_, currentLoop_ ? &loopSettings_ : nullptr);
#endif
        auto &dial = host_.dial();
        const auto decimals = bar.decimals(result);
#if defined(OPENOSC_LITE)
        if (decimals != 255) dial.scale(decimals, MeterText::unit(bar.unit(result)), bar.scale);
        dial.reading(bar, held_);
#else
        const bool scaleChanged = decimals != 255 && dial.scale(decimals, MeterText::unit(bar.unit(result)), bar.scale);
        dial.reading(bar, held_, bar.temperature && scaleChanged);
#endif
    }
#if defined(OPENOSC_LITE)
    else if (bar_) host_.meterSummary().bar(result, status, look_.color(MeterRole::Bar), relative);
#else
    else if (bar_) host_.meterSummary().bar(result, status, look_.color(MeterRole::Bar), relative, &temperatureAxis_, currentLoop_ ? &loopSettings_ : nullptr);
#endif
}
void MeterScreen::fastBar(const dmm::Result &result, DataStatus status, const dmm::RelativeReading *relative, uint32_t now) {
    if (host_.overlayActive()) return; // Under a menu: neither the bar nor the needle (hidden) is fed.
    feed(result, status, relative);
    if (analog_) host_.dial().service(now);
}
void MeterScreen::status(const dmm::Result &result, bool held, DataStatus status, bool relative, const char *mode) {
    const bool armed = mode && *mode; // A hold mode's cycle: its word, never "LIVE" for a held reading.
    const char *word = armed ? mode : "HOLD";
    // The link's state (NO DATA, STALE) first, else the shown reading's own (MeterText::caption):
    // the DMM's "no number yet" (NoReading) is neutral, only an overload or an unreadable reading alerts.
    const bool link = status == DataStatus::Stale || status == DataStatus::NoData;
    const auto reading = MeterText::state(result);
    const char *state = held ? (status == DataStatus::Stale ? MeterText::caption(status) : "")
                        : link ? MeterText::caption(status)
                        : armed ? ""
                        : reading == DataStatus::Overload ? tr(TextId::MeterOverload)
                        : reading == DataStatus::Ok ? tr(TextId::MeterLive) : MeterText::caption(reading);
    const bool alert = reading == DataStatus::Overload || (!link && MeterText::alert(reading));
    const auto tone = held || (!armed && alert) ? StatusTone::Alert
                      : link ? StatusTone::Warning
                      : armed || reading == DataStatus::NoReading ? StatusTone::Neutral // Waiting over live readings.
                      : StatusTone::Good;
    const bool prefix = held || armed;
    char text[96];
    std::snprintf(text, sizeof text, "%s%s%s%s%s", prefix ? word : "", prefix && *state ? " / " : "", state,
#if defined(OPENOSC_LITE)
                  relative || result.peerRelative ? " REL" : "", ""); // "HOLD / STALE REL".
#else
                  relative || result.peerRelative ? " REL" : "", recording_ ? " REC" : ""); // "HOLD / STALE REL", "LIVE REC".
#endif
    host_.status(text, tone);
}
void MeterScreen::update(const dmm::Result &result, bool held, DataStatus status,
                         const MeterContext &context) {
    // A menu over the DMM: only the state pill follows the readings. The body (its look, places,
    // reading, cards) waits for the DMM to show again, so nothing hidden comes back over the menu
    // and the menu's soft keys stay where it put them; the session and its statistics run on.
#if !defined(OPENOSC_LITE)
    recording_ = context.recording;
#endif
#if OPENOSC_PLUGINS
    pluginFace_.picture(context.pluginFace, context.pluginFaceRevision); // Also under a menu: the last picture may be gone.
#endif
    if (host_.overlayActive()) {
#if defined(OPENOSC_LITE)
        this->status(result, held, status, context.relative && context.relative->matches(result));
#else
        this->status(result, held, status, context.relative && context.relative->matches(result), context.hold);
#endif
        return;
    }
    auto &elements = host_.elements();
    held_ = held;
    largeReading_ = context.largeReading;
#if defined(OPENOSC_LITE)
    style(context.face, context.palette, MeterAppearance());
#else
    const bool loopActive = context.currentLoop && dmm::Functions::identify(result) == dmm::Function::MilliampsDc;
    currentLoop_ = loopActive;
    loopSettings_ = context.loopSettings;
    style(context.face, context.palette, context.appearance ? *context.appearance : MeterAppearance());
#endif
    // The measurements block's rows: MIN/MAX/AVG when shown (Statistics On, the statistics page) or
    // the trend; without them it shrinks (digital) or is absent (analog) and the rest closes up.
#if defined(OPENOSC_LITE)
    const bool statisticsRows = context.showStatistics || context.display == 1;
    if ((context.display == AnalogDisplay) != analog_ || statisticsRows != statistics_ || context.showBar != bar_) {
        statistics_ = statisticsRows;
        bar_ = context.showBar;
        layout(context.display == AnalogDisplay);
    }
#else
    const bool statisticsRows = context.display == 2 || context.showStatistics || context.display == 1;
    // The trend takes the whole measurements block: no bar graph there.
    const bool showBar = context.showBar && context.display != 2;
    const bool browsing = context.display == 2 && context.archive;
    // QC check's band goes where the bar is: shown with the bar off, it takes the bar's rows (or its own).
    const bool plugin = context.plugin && !context.qcActive; // Its result in the check's place.
    const bool qcBand = (context.qcActive || plugin) && context.display != AnalogDisplay && context.display != 2;
    if (browsing != browsing_ || (context.display == AnalogDisplay) != analog_ || statisticsRows != statistics_ || showBar != bar_ || (context.display == 2) != trend_ ||
        qcBand != qcBand_) {
        statistics_ = statisticsRows;
        bar_ = showBar;
        qcBand_ = qcBand;
        trend_ = context.display == 2;
        browsing_ = browsing;
        layout(context.display == AnalogDisplay);
    }
#if OPENOSC_PLUGINS
    // The user put a plugin's number in the large digits: its band names it, the reading goes under them.
    const bool pluginDigits = plugin && context.pluginDigits && qcBand && !loopActive && MeterText::state(result) == DataStatus::Ok;
    indicate(context.pluginIndicator, context.pluginBand); // The sign row's place and what is on it are known.
#else
    constexpr bool pluginDigits = false;
#endif
#endif
    const bool relative = context.relative && context.relative->matches(result);
#if defined(OPENOSC_LITE)
    this->status(result, held, status, relative);
#else
    this->status(result, held, status, relative, context.hold);
#endif
    host_.meterSummary().barUnit(context.showBarUnit); // Also over a held or no reading.
#if !defined(OPENOSC_LITE)
    {   // QC check: the verdict band over the bar's place (digital displays, not the trend).
        MeterQcBanner::View qc;
        qc.active = (context.qcActive || plugin) && !analog_ && context.display != 2;
        qc.verdict = context.qcVerdict;
        qc.label = pluginDigits ? "" : plugin ? context.pluginValue : context.qcLabel;
        qc.limits = plugin ? context.plugin : context.qcLimits ? context.qcLimits : "";
        qc.counts = plugin ? context.pluginStatus : context.qcCounts ? context.qcCounts : "";
        qc.plain = plugin;
        host_.meterSummary().qc(qc);
        // On every view (digital, analog, trend): a pill after LIVE / HOLD says that the check is on and its
        // method, in the verdict's colours (ScreenHost::qc).
        const bool tagged = context.qcActive && context.qcTag && *context.qcTag;
        if (plugin) host_.qc(qc.active ? "" : context.pluginValue, MeterQcBanner::NoneBand, MeterQcBanner::Plain);
        else host_.qc(tagged ? context.qcTag : "", MeterQcBanner::band(context.qcVerdict), MeterQcBanner::color(context.qcVerdict));
    }
#endif
#if defined(OPENOSC_LITE)
    feed(result, status, context.relative);
#else
    feed(context.gauge ? *context.gauge : result, status, context.relative);
#endif
    const double reference = relative ? context.relative->reference().si : 0;
    const auto *statistics = context.statistics;
    // The digits and their unit (MeterText::shown: a resistance or capacitance in the prefix of its
    // magnitude, GitHub #168), the same for the digital and analog faces, a held reading and REL. The
    // Statistics display shows the reading too (or its state, or HOLD): AVG is on the bar (GitHub #218).
    char text[128];
    const char *shownUnit = nullptr;
    if (!MeterText::shown(result, text, sizeof text, shownUnit)) std::snprintf(text, sizeof text, "----.--");
    if (relative && result.primary.valid()) {
        const double measured = result.primary.si - reference;
        // The prefixed form at the reading's quantum.
        const auto prefix = dmm::DisplayPrefix::of(result);
        const char *prefixed = nullptr;
        if (prefix.format(measured, text, sizeof text, prefixed)) shownUnit = MeterText::unit(prefixed);
        else {
            NumericValue unit;
            const double factor = UnitParser::parse("1", result.unit, unit) ? unit.si : 1;
            std::snprintf(text, sizeof text, "--");
            const unsigned decimals = dmm::Resolution::decimals(result);
            const double value = result.primary.quantity == Quantity::Temperature
                ? dmm::TemperatureUnits::display(measured, result.unit, true) : measured / factor;
            if (!Decimal::fixed(value, decimals, text, sizeof text)) Decimal::number(value, text, sizeof text, 6);
            shownUnit = MeterText::unit(result.unit);
        }
    }
#if !defined(OPENOSC_LITE)
    // 4-20 mA loop (GitHub #276): the mapped value, its state tag (LOW/HIGH/OPEN, NAMUR NE43 FAULT LO/
    // FAULT HI) and, with "Large digits: Scaled", the mapped value in the digits and the mA under them.
    const auto &loopSettings = context.loopSettings;
    const bool liveSecondary = context.selecting == dmm::Function::Unknown && (held || status == DataStatus::Ok);
    const auto loop = loopActive && liveSecondary && !relative && !result.peerRelative
                          ? dmm::CurrentLoop::evaluate(result, loopSettings) : dmm::CurrentLoopReading{};
    const char *loopTag = loopTagText(loop.state);
    char loopCurrent[64] = ""; // The mA, its unit and a tag (a translated tag is up to ~32 UTF-8 bytes).
    // With "Large digits: Scaled", show the mapped value — or "OPEN" alone on an open loop — in the
    // large digits and keep the live mA reading underneath.
    const bool loopOpenScaled = loop.open() && loopSettings.scaledPrimary();
    const bool loopScaled = loop.valid() && !loop.open() && loopSettings.scaledPrimary();
    if (loopOpenScaled) {
        std::snprintf(loopCurrent, sizeof loopCurrent, "%.16s %.8s", text, shownUnit ? shownUnit : "");
        utf8::copy(text, sizeof text, loopTag);
        shownUnit = "";
    } else if (loopScaled) {
        char number[24];
        if (dmm::CurrentLoop::formatNumber(loop, loopSettings, number, sizeof number)) {
            std::snprintf(loopCurrent, sizeof loopCurrent, "%.16s %.8s%s%.32s", text, shownUnit ? shownUnit : "", *loopTag ? " " : "", loopTag);
            std::snprintf(text, sizeof text, "%s", number);
            shownUnit = dmm::CurrentLoop::unitText(loopSettings);
        }
    }
#endif
    // OL (and an open loop shown in the large digits) stands alone, centred (GitHub #185); the card keeps the range's unit.
    const auto state = MeterText::state(result);
    const char *readingUnit = shownUnit; // The reading's own: its card, and MIN/MAX/AVG under it.
#if OPENOSC_PLUGINS
    if (pluginDigits) { // As with a scaled loop's mA.
        std::snprintf(loopCurrent, sizeof loopCurrent, "%.16s %.8s", text, shownUnit ? shownUnit : "");
        utf8::copy(text, sizeof text, context.pluginDigits);
        shownUnit = context.pluginUnit;
    }
#endif
#if defined(OPENOSC_LITE)
    elements.text(ElementId::Unit, state == DataStatus::Overload ? "" : shownUnit);
    const auto function = context.selecting != dmm::Function::Unknown ? context.selecting : dmm::Functions::identify(result);
#else
    elements.text(ElementId::Unit, state == DataStatus::Overload || loopOpenScaled ? "" : shownUnit);
    const auto function = context.selecting != dmm::Function::Unknown ? context.selecting
                        : loopActive ? dmm::Function::CurrentLoop : dmm::Functions::identify(result);
#endif
    // The high-voltage warning (GitHub #327): the W012 sign after the function sign, in its own colours on
    // every look (meta() places the jacks after it), and the digits and their unit in the warning colour
    // (Default: their own).
    const bool warning = context.voltageWarning;
    const auto warningColor = ColorValue::named(context.warningColor);
    const uint32_t digits = look_.color(MeterRole::Reading), unitColor = look_.color(MeterRole::Unit);
#if defined(OPENOSC_LITE)
    const uint32_t shownDigits = warning ? warningColor.resolve(digits) : digits;
    const uint32_t shownUnitColor = warning ? warningColor.resolve(unitColor) : unitColor;
#else
    // QC check: PASS and FAIL colour the digits too (a high-voltage warning keeps its own colour).
    const bool qcColored = context.qcActive && context.qcVerdict != dmm::QcVerdict::None;
    const uint32_t qcColor = MeterQcBanner::color(context.qcVerdict);
    uint32_t shownDigits = warning ? warningColor.resolve(digits) : qcColored ? qcColor : digits;
    uint32_t shownUnitColor = warning ? warningColor.resolve(unitColor) : qcColored ? qcColor : unitColor;
#endif
#if OPENOSC_PLUGINS
    if (indicator_.kind) { // On a bright body or, the unit, on the band: the same colours, dark enough.
        const uint32_t bright = indicator_.rgb;
        if (!banded()) shownDigits = MeterStyles::readable(shownDigits, bright);
        if (!banded() || indicator_.unitAbove) shownUnitColor = MeterStyles::readable(shownUnitColor, bright);
    }
#endif
    Elements::textColor(elements.get(ElementId::Reading), shownDigits);
    Elements::textColor(elements.get(ElementId::Unit), shownUnitColor);
    host_.functionIcon().warning(warning);
    const char *terminals = dmm::Terminals::forFunction(function);
    // The function as its sign; the row says only what the sign cannot: RMS, the jacks.
#if defined(OPENOSC_LITE)
    host_.functionIcon().show(function, result.kind == dmm::Kind::DiodeWithBeeper, look_.color(MeterRole::Function));
    reading(text, state);
#else
    host_.functionIcon().show(function, result.kind == dmm::Kind::DiodeWithBeeper, look_.color(MeterRole::Function),
                              function == dmm::Function::CurrentLoop && loopSettings.zeroBased());
    mark_ = pluginDigits ? 0 : relative || result.peerRelative ? '+' : markOf(function);
    reading(text, state, loopOpenScaled);
#endif
    // AC V.F.C. (the ZT706S's third F1 position) is V AC with its mark, as on the factory screen:
    // "VFC" first on the sign row (digital) or before the jacks at the top right (analog), and on the
    // F1 card's value line.
    const bool vfc = dmm::Functions::vfc(result);
#if defined(OPENOSC_LITE)
    const char *gap = analog_ ? " " : "  ";
    char details[64];
    // Analog: at the top right; the dial draws the AC frequency under them.
    std::snprintf(details, sizeof details, "%s%s%s%s%s", vfc ? "VFC" : "", vfc ? gap : "", result.trueRms ? "RMS" : "",
                  result.trueRms ? gap : "", terminals);
#else
    // A current clamp's marking before the jacks: why a voltage input reads amperes.
    const char *clamp = dmm::CurrentClamp::name(result.clamp.scale), *gap = analog_ ? " " : "  ";
    const bool rms = result.trueRms && !(vfc && *clamp); // The three marks do not fit beside the jacks together.
    char details[64];
    // Analog: at the top right; the dial draws the AC frequency under them.
    std::snprintf(details, sizeof details, "%s%s%s%s%s%s%s", vfc ? "VFC" : "", vfc ? gap : "", rms ? "RMS" : "",
                  rms ? gap : "", clamp, *clamp ? gap : "", terminals);
#endif
    elements.text(ElementId::Details, details);
    // The card of the recognised function's key group (the diode is F2 Ohm / C although it reads
    // volts); an unrecognised function selects none.
    static constexpr unsigned groups[] = {0, 1, 2, 3, 3}; // Voltage, ResistanceGroup, Current, Millivolts, Milliamps.
    const auto group = dmm::Functions::group(function);
    const unsigned focus = function == dmm::Function::Unknown || unsigned(group) >= sizeof groups / sizeof *groups
                               ? ParameterBar::Count : groups[unsigned(group)];
    char value[24];
#if defined(OPENOSC_LITE)
    std::snprintf(value, sizeof value, "%s%s", readingUnit, vfc ? " VFC" : "");
    cards(function, result.kind == dmm::Kind::DiodeWithBeeper, result.currentInput, focus, value);
#else
    std::snprintf(value, sizeof value, "%s%s", (loopScaled || loopOpenScaled) && *loopCurrent ? "mA" : readingUnit, vfc ? " VFC" : "");
    cards(function, result.kind == dmm::Kind::DiodeWithBeeper, result.currentInput || function == dmm::Function::CurrentLoop, focus, value, context.f4);
#endif
    elements.text(ElementId::Measurements, "");
    host_.meterSummary().visible(true);
#if defined(OPENOSC_LITE)
    // MIN/MAX/AVG may leave out a unit the live reading shows beside its digits.
    const char *sharedUnit = state == DataStatus::Ok && !lv_obj_is_hidden(elements.get(ElementId::Unit)) ? shownUnit : nullptr;
    host_.meterSummary().update(result, statisticsRows ? statistics : nullptr, look_.color(MeterRole::Mode), reference, relative,
                                result.peerRelative, sharedUnit);
#else
    host_.meterTrend().visible(context.display == 2);
    if (context.display == 2) host_.meterTrend().update(context.history, context.nowUs, result.primary.quantity, reference, relative, result.peerRelative, result.unit, context.archive);
    // Secondary readout under the digits: in 4-20 mA mode the mapped value and its tag (or, with the
    // mapped value in the digits, the loop current and its tag), and for a custom span the input
    // span's percentage on the right; otherwise DC current shows Ah.
    char secondaryLeft[64] = "", secondaryRight[32] = "";
    const bool showLiveSecondary = liveSecondary;
    if (pluginDigits) std::memcpy(secondaryLeft, loopCurrent, sizeof secondaryLeft);
    else if (loopActive) {
        if (loopOpenScaled && *loopCurrent) {
            std::memcpy(secondaryLeft, loopCurrent, sizeof secondaryLeft);
        } else if (loop.open()) {
            std::snprintf(secondaryLeft, sizeof secondaryLeft, "%s", loopTag); // "OPEN" alone: no value, no percentage.
        } else if (loop.valid()) {
            if (loopScaled && *loopCurrent) std::memcpy(secondaryLeft, loopCurrent, sizeof secondaryLeft);
            else dmm::CurrentLoop::formatMapped(loop, loopSettings, loopTag, secondaryLeft, sizeof secondaryLeft);
            if (!loopSettings.isDefaultPercent()) dmm::CurrentLoop::formatPercent(loop, secondaryRight, sizeof secondaryRight);
        }
    } else if (context.charge && dmm::ChargeCounter::counts(function)) {
        dmm::ChargeCounter::format(context.charge->ampereHours(), secondaryLeft, sizeof secondaryLeft);
    }
    // MIN/MAX/AVG may leave out a unit the live reading shows beside its digits.
    // With the mapped loop value in the digits, MIN/MAX/AVG stay in mA: the mA line right above them
    // carries that unit for them (as the unit beside the digits does otherwise).
    const char *sharedUnit = state != DataStatus::Ok ? nullptr : (loopScaled || loopOpenScaled) ? "mA" : pluginDigits ? readingUnit
                           : !lv_obj_is_hidden(elements.get(ElementId::Unit)) ? shownUnit : nullptr;
    host_.meterSummary().update(result, context.display != 2 && (context.showStatistics || context.display == 1) ? statistics : nullptr,
                                look_.color(MeterRole::Mode), reference, relative, result.peerRelative, secondaryLeft, sharedUnit,
                                context.gauge, showLiveSecondary ? context.dbmOhms : 0, secondaryRight);
#endif
    centre(); // With the secondary readings now known.
    meta(); // Its texts may have changed width.
    if (analog_) { // The range mode and the range under the dial's unit.
        auto &summary = host_.meterSummary();
        host_.dial().range(lv_label_get_text(summary.rangeMode()), look_.color(MeterRole::Mode),
                           lv_label_get_text(summary.reference()), look_.color(MeterRole::Range),
                           lv_label_get_text(summary.relativeReference()));
#if defined(OPENOSC_LITE)
        host_.dial().marking(lv_label_get_text(summary.secondary()), look_.color(MeterRole::Secondary));
#else
        host_.dial().marking(lv_label_get_text(summary.secondary()), look_.color(MeterRole::Secondary), lv_label_get_text(summary.dbm()));
#endif
        host_.dial().holdPlace(host_.theme().elements[Mode][unsigned(ElementId::Reading)].x + host_.functionIcon().ink() + SideGap, holdY_);
    }
}
} // namespace openosc::ui
