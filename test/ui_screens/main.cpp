// The main screens in every language of locales/languages.json, drawn by the real views
// (scripts/test_ui_screens.py builds and runs this). Coverage includes Scope, FFT, FFT waterfall, Trigger and
// Analyze panels, DMM digital, analog, live trend and menus, the generator and its panels, the Bode plot, results
// and table, the decoder's panels, table and strip with decoded events, and a long notice.
// Gate for each language: no critical overflow (a setting, value, reading, state or warning that does
// not fit: ui::TextDiagnostics), no label clipped (one ending in an ellipsis is a name and allowed) or
// outside its parent or the screen, no text shortened by its buffer (i18n::truncations).
// argv[1]: the output directory (report.tsv; with --screenshots, <code>-<screen>.bmp).
#include "openosc/decode/protocols/types.hpp"
#include "openosc/decode/result.hpp"
#include "openosc/decode/table_history.hpp"
#include "openosc/generator/waveform.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/application_view.hpp"
#include "openosc/ui/components/menu_row.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/ui/editors/decoder_properties.hpp"
#include "openosc/ui/editors/generator_editor.hpp"
#include "openosc/ui/editors/meter_menu.hpp"
#include "openosc/ui/editors/scope_actions.hpp"
#include "openosc/ui/editors/meter_current_loop_properties.hpp"
#include "openosc/ui/editors/meter_voltage_warning_properties.hpp"
#include "openosc/ui/editors/trigger_editor.hpp"
#include "openosc/ui/screens/meter_screen.hpp"
#include "openosc/ui/scope/controls.hpp"
#include "src/display/lv_display_private.h" // The display's invalidated areas (the waterfall's repaint).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace openosc;

namespace {
uint16_t screens[2][320 * 240];
const uint16_t *front = screens[0];
void flush(lv_display_t *display, const lv_area_t *, uint8_t *data) {
    front = reinterpret_cast<const uint16_t *>(data);
    lv_display_flush_ready(display);
}
std::string directory;
bool screenshots = false;
std::string language, screen;
struct Finding { std::string language, screen, component, reason, text; int boxWidth, width; };
std::vector<Finding> findings;
unsigned clipped = 0;

// A physical menu row can go from a switch to a slider to a text value as the user
// changes pages. Keep only the current control, even after revisiting each page.
bool menuRowReuse(lv_display_t *display) {
    using Row = ui::MenuRow;
    auto *panel = lv_obj_create(lv_screen_active());
    lv_obj_set_size(panel, 320, 240);
    ui::MenuPalette palette;
    Row row;
    const auto count = [&](const lv_obj_class_t *type) { return lv_obj_get_child_count_by_type(row.root(), type); };
    row.update(panel, 12, 24, "Action", "", true, palette);
    bool ok = count(&lv_label_class) == 1;
    for (unsigned i = 0; i < 8; ++i) {
        row.update(panel, 12, 24, "Enabled", "", true, palette, Row::X, 290, {Row::ToggleWidth});
        row.toggle(i % 2);
        ok &= count(&lv_switch_class) == 1 && !count(&lv_slider_class);
        row.update(panel, 12, 24, "Brightness", "", false, palette, Row::X, 290, {Row::SliderWidth});
        row.slider(50, 0, 100);
        ok &= !count(&lv_switch_class) && count(&lv_slider_class) == 1;
        row.update(panel, 12, 24, "Channel", "CH1", true, palette);
        lv_refr_now(display);
        auto *value = lv_obj_get_child_by_type(row.root(), 1, &lv_label_class);
        ok &= !count(&lv_switch_class) && !count(&lv_slider_class) && count(&lv_label_class) == 2
              && value && lv_obj_is_visible(value) && !std::strcmp(lv_label_get_text(value), "CH1");
    }
    lv_obj_delete(panel);
    return ok;
}

bool menuGlyphs(lv_display_t *display) {
    auto *panel = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, 320, 240);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    ui::MenuPalette palette;
    palette.text = 0xffffff;
    ui::MenuRow row;
    const auto drawsAboveLine = [&](int child) {
        lv_area_t bounds;
        lv_obj_get_coords(lv_obj_get_child(row.root(), child), &bounds);
        for (int y = bounds.y1 - 3; y < bounds.y1; ++y)
            for (int x = bounds.x1; x <= bounds.x2; ++x)
                if (front[y * 320 + x]) return true;
        return false;
    };
    const auto language = i18n::language();
    i18n::select(i18n::find("ru"));
    row.update(panel, 16, 22, "Й", "", false, palette);
    lv_refr_now(display);
    const bool accentVisible = drawsAboveLine(0);
    i18n::select(i18n::find("zh-CN"));
    row.update(panel, 16, 22, "", "制", false, palette);
    lv_refr_now(display);
    const bool cjkVisible = drawsAboveLine(1);
    i18n::select(language);
    lv_obj_delete(panel);
    return accentVisible && cjkVisible;
}

void bmp(const std::string &path) { // 24-bit, bottom-up rows.
    auto *file = std::fopen(path.c_str(), "wb");
    if (!file) return;
    const uint32_t size = 54 + 320 * 3 * 240;
    const uint8_t header[54] = {'B', 'M', uint8_t(size), uint8_t(size >> 8), uint8_t(size >> 16), 0, 0, 0, 0, 0, 54, 0, 0, 0,
                                40, 0, 0, 0, 0x40, 1, 0, 0, 240, 0, 0, 0, 1, 0, 24, 0};
    std::fwrite(header, 1, sizeof header, file);
    for (int y = 239; y >= 0; --y)
        for (int x = 0; x < 320; ++x) {
            const uint16_t p = front[y * 320 + x];
            const uint8_t bgr[3] = {uint8_t((p & 0x1F) << 3), uint8_t(((p >> 5) & 0x3F) << 2), uint8_t((p >> 11) << 3)};
            std::fwrite(bgr, 1, 3, file);
        }
    std::fclose(file);
}
bool visible(lv_obj_t *o) {
    for (; o; o = lv_obj_get_parent(o)) if (lv_obj_is_hidden(o)) return false;
    return true;
}
// Every visible label: its text within its box (wrapped within its height), the box within its parent
// (unless that lets children out) and the screen.
void labels(lv_obj_t *object) {
    if (!visible(object)) return;
    if (lv_obj_check_type(object, &lv_label_class)) {
        const char *text = lv_label_get_text(object);
        lv_area_t area, parent;
        lv_obj_get_coords(object, &area);
        lv_obj_get_coords(lv_obj_get_parent(object), &parent);
        const auto *font = lv_obj_get_style_text_font(object, LV_PART_MAIN);
        const auto mode = lv_label_get_long_mode(object);
        const bool wraps = mode == LV_LABEL_LONG_MODE_WRAP;
        const int w = lv_obj_get_content_width(object), h = lv_obj_get_content_height(object);
        if (text && *text && lv_obj_get_style_width(object, LV_PART_MAIN) != LV_SIZE_CONTENT) {
            const auto size = ui::TextFit::measure(text, font, wraps ? w : LV_COORD_MAX);
            if (size.x > w || (wraps && size.y > h)) {
                const bool dots = mode == LV_LABEL_LONG_MODE_DOTS;
                findings.push_back({language, screen, "label", dots ? "ellipsis" : "clipped", text, w, int(size.x)});
                clipped += !dots;
            }
        }
        const bool outside = area.x1 < 0 || area.y1 < 0 || area.x2 >= 320 || area.y2 >= 240;
        const bool escapes = !lv_obj_is_overflow_visible(lv_obj_get_parent(object)) &&
                             (area.x1 < parent.x1 || area.y1 < parent.y1 || area.x2 > parent.x2 || area.y2 > parent.y2);
        if (outside || escapes) {
            findings.push_back({language, screen, "label", outside ? "outside screen" : "outside parent", text ? text : "", 0, 0});
            ++clipped;
        }
    }
    for (unsigned i = 0; i < lv_obj_get_child_count(object); ++i) labels(lv_obj_get_child(object, int32_t(i)));
}
// The rows just above the soft keys stay one colour: nothing drawn within MeterScreen::MinGap of them.
bool clearAboveKeys(lv_display_t *display) {
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(display);
    const int keys = ui::ScreenLayout::MenuKeysY, first = keys - ui::MeterScreen::MinGap;
    for (int y = first; y < keys; ++y)
        for (int x = 0; x < 320; ++x)
            if (front[y * 320 + x] != front[first * 320]) return false;
    return true;
}
void begin(const char *name) {
    screen = name;
    ui::TextDiagnostics::screen(name);
}
void shot(lv_display_t *display) {
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(display);
    labels(lv_screen_active());
    labels(lv_layer_top());
    if (screenshots) bmp(directory + "/" + language + "-" + screen + ".bmp");
}
// The translated GEN note must stay above the graticule even when the plot is square.
bool spectrumNote(ApplicationView &view, const char *expected) {
    auto *wave = view.element(ElementId::Waveform);
    const auto area = view.waveform().plotArea();
    const auto &model = view.waveform().model();
    if (!model.hasFrame() || !model.spectrum().valid || model.viewport().width != lv_area_get_width(&area) ||
        model.viewport().height != lv_area_get_height(&area)) return false;
    for (unsigned i = 0; i < lv_obj_get_child_count(wave); ++i) {
        auto *child = lv_obj_get_child(wave, int32_t(i));
        if (!visible(child) || !lv_obj_check_type(child, &lv_label_class) ||
            std::strcmp(lv_label_get_text(child), expected)) continue;
        lv_area_t note;
        lv_obj_get_coords(child, &note);
        return note.y1 == area.y1 && note.y2 <= area.y2 && note.x1 >= area.x1 && note.x2 <= area.x2 &&
               ui::TextFit::width(expected, lv_obj_get_style_text_font(child, LV_PART_MAIN)) <= lv_obj_get_content_width(child);
    }
    return false;
}
std::string cell(const char *text) {
    std::string out;
    for (const char *p = text; *p; ++p) out += *p == '\n' ? "\\n" : *p == '\t' ? "\\t" : std::string(1, *p);
    return out;
}
bool trendOverloads() {
    dmm::History history;
    history.push(1000, 1000000);
    history.overload(1300000);
    history.overload(1600000);
    history.push(3000, 1620000);
    const auto check = [&](bool expectEmptyGap) {
        bool emptyGap = false, mixed = false, low = false, high = false;
        for (unsigned i = 0; i < dmm::History::Columns; ++i) {
            dmm::History::Column column;
            if (!history.column(i, 1620000, column)) continue;
            if (column.empty()) {
                emptyGap |= column.overload;
                continue;
            }
            if (column.minimum < 1000 || column.maximum > 3000) return false;
            low |= column.minimum == 1000;
            high |= column.maximum == 3000;
            mixed |= column.overload;
        }
        return low && high && mixed && emptyGap == expectEmptyGap;
    };
    return check(true) &&
        history.span(dmm::History::DefaultSpan - 1) && check(true) &&
        history.span(dmm::History::DefaultSpan + 1) && check(false);
}
// The DMM's Base colors on the shell (GitHub #342): the top bar (its background as styled and as
// drawn, the FPS counter) and the F1-F4 cards on show.
uint32_t rgb(lv_color_t c) { return lv_color_to_int(c) & 0xffffff; }
double luminance(uint32_t c) {
    const auto channel = [](uint32_t v) { const double s = v / 255.0; return s <= .03928 ? s / 12.92 : std::pow((s + .055) / 1.055, 2.4); };
    return .2126 * channel(c >> 16 & 0xff) + .7152 * channel(c >> 8 & 0xff) + .0722 * channel(c & 0xff);
}
double contrast(uint32_t a, uint32_t b) {
    const double x = luminance(a), y = luminance(b);
    return (std::max(x, y) + .05) / (std::min(x, y) + .05);
}
lv_obj_t *findLabel(lv_obj_t *object, const char *text) {
    if (lv_obj_check_type(object, &lv_label_class) && !std::strcmp(lv_label_get_text(object), text)) return object;
    for (unsigned i = 0; i < lv_obj_get_child_count(object); ++i)
        if (auto *found = findLabel(lv_obj_get_child(object, int32_t(i)), text)) return found;
    return nullptr;
}
constexpr const char *Counter = "12 fps";
struct ShellLook {
    struct Card { bool shown; uint32_t fill, title, value; };
    uint32_t top = 0, counter = 0; // The counter: 0 while hidden.
    uint16_t drawn = 0;            // The bar's row 0 left of the counter: nothing else is drawn there.
    unsigned selected = 0;
    Card cards[ui::ParameterBar::Count]{};
    bool operator==(const ShellLook &o) const {
        if (top != o.top || drawn != o.drawn || counter != o.counter || selected != o.selected) return false;
        for (unsigned i = 0; i < ui::ParameterBar::Count; ++i) {
            const auto &a = cards[i], &b = o.cards[i];
            if (a.shown != b.shown || (a.shown && (a.fill != b.fill || a.title != b.title || a.value != b.value))) return false;
        }
        return true;
    }
    void print(const char *name) const {
        std::printf("  %s: top %06lx drawn %04x counter %06lx selected %u cards", name, (unsigned long)top, drawn, (unsigned long)counter, selected);
        for (const auto &c : cards)
            if (c.shown) std::printf(" [%06lx t%06lx v%06lx]", (unsigned long)c.fill, (unsigned long)c.title, (unsigned long)c.value);
            else std::printf(" [-]");
        std::puts("");
    }
};
ShellLook shellLook(ApplicationView &view, lv_display_t *display) {
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(display);
    ShellLook look;
    look.top = rgb(lv_obj_get_style_bg_color(lv_obj_get_parent(view.element(ElementId::Status)), LV_PART_MAIN));
    look.drawn = front[ui::StatusBarLayout::Fps.x - 4];
    auto *counter = findLabel(lv_screen_active(), Counter);
    look.counter = counter && visible(counter) ? rgb(lv_obj_get_style_text_color(counter, LV_PART_MAIN)) : 0;
    const auto &keys = view.softKeys();
    look.selected = keys.selected();
    for (unsigned i = 0; i < ui::ParameterBar::Count; ++i)
        look.cards[i] = {visible(keys.card(i)), keys.fill(i), rgb(lv_obj_get_style_text_color(keys.title(i), LV_PART_MAIN)),
                         rgb(lv_obj_get_style_text_color(keys.value(i), LV_PART_MAIN))};
    return look;
}
// Dark keeps the theme's shell. Amber and Paper colour the top bar and the cards, readable; a menu
// over the DMM keeps its own surface over that shell; the Scope and the generator show nothing of
// the palette, and the DMM shows it again on return. Card roles the user set stay theirs, and a
// Background override recolours the body only. Leaves the view as the screens after it expect:
// Dark, no overrides, the counter hidden, no generator output shown (GeneratorScreen keeps one).
bool meterPalettes(ApplicationView &view, lv_display_t *display, const Theme &theme) {
    using Styles = ui::MeterStyles;
    dmm::Result result;
    result.kind = dmm::Kind::Dc; result.range = dmm::RangeMode::Auto;
    result.primary = {-12.345, Quantity::Voltage, DataStatus::Ok};
    std::strcpy(result.mainText, "-12.345"); result.rawMagnitude = 12345; result.decimals = 3; std::strcpy(result.unit, "V");
    const ui::MeterProperties properties(result);
    unsigned palette = Styles::Dark;
    const MeterAppearance *appearance = nullptr;
    const auto reading = [&] {
        ui::MeterContext context;
        context.palette = palette;
        context.appearance = appearance;
        view.multimeter(result, false, DataStatus::Ok, context);
        view.multimeterStatus(result, false, DataStatus::Ok);
        return shellLook(view, display);
    };
    const auto open = [&](MeasurementMode mode) {
        ApplicationState state;
        state.mode = mode;
        view.measurement(state);
        return mode == MeasurementMode::Multimeter ? reading() : shellLook(view, display);
    };
    const auto menu = [&] {
        view.properties(properties, 0);
        return rgb(lv_obj_get_style_bg_color(view.menu(), LV_PART_MAIN));
    };
    bool ok = true;
    const auto fail = [&](const char *what, const ShellLook &look, const ShellLook *expected = nullptr) {
        std::printf("DMM Base colors on the shell FAILED: %s (palette %s)\n", what, Styles::paletteName(palette));
        look.print("shown");
        if (expected) expected->print("expected");
        ok = false;
    };
    const auto same = [&](const char *what, const ShellLook &look, const ShellLook &expected) {
        if (!(look == expected)) fail(what, look, &expected);
    };
    const uint32_t highlight = theme.elements[unsigned(MeasurementMode::Multimeter)][unsigned(ElementId::Parameters)].color;
    const auto drawn = [](uint32_t color) { return lv_color_to_u16(lv_color_hex(color)); };

    view.build(theme);
    view.counter(true, Counter);
    const auto dark = open(MeasurementMode::Multimeter);
    if (dark.top != theme.background || dark.drawn != drawn(theme.background) || dark.counter != theme.muted) fail("Dark top bar", dark);
    for (unsigned i = 0; i < ui::ParameterBar::Count; ++i) {
        const uint32_t fill = dark.cards[i].fill;
        if (dark.cards[i].shown && (i == dark.selected ? fill != highlight : fill != theme.panel && fill != theme.grid)) {
            fail("Dark cards", dark); break;
        }
    }
    const uint32_t surface = menu(); // The menu's own surface over the Dark DMM.

    for (const unsigned scheme : {unsigned(Styles::Amber), unsigned(Styles::Paper)}) {
        palette = scheme; appearance = nullptr;
        const auto shown = open(MeasurementMode::Multimeter);
        const auto look = view.meterLook();
        const auto &p = look.palette;
        if (shown.top != p.background || shown.drawn != drawn(p.background)) fail("the top bar is not in the palette's background", shown);
        if (!shown.counter || contrast(shown.counter, shown.top) < 3)
            fail("the top bar's counter is missing or not readable on it", shown);
        if (look.color(MeterRole::CardSelection) == highlight) fail("the card selection kept the theme's highlight", shown);
        if (shown.cards[shown.selected].fill != look.color(MeterRole::CardSelection)) fail("the selected card is not in Card selection", shown);
        for (const auto &card : shown.cards) {
            if (!card.shown) continue;
            if (card.fill == theme.panel || card.fill == theme.grid) { fail("a card kept the theme's fill", shown); break; }
            if (contrast(card.title, card.fill) < 3 || contrast(card.value, card.fill) < 3) { fail("a card's text is not readable", shown); break; }
        }
        // A menu: its own surface; the top bar and the cards stay the DMM's, under it and after it.
        if (menu() != surface) fail("the menu's surface follows the palette", shellLook(view, display));
        same("the shell under a menu", shellLook(view, display), shown);
        same("the DMM after a menu", open(MeasurementMode::Multimeter), shown);
        // The Scope and the generator: the theme's bar, no palette colour on a card; the DMM again: the palette.
        const uint32_t own[] = {p.background, p.panel, p.line, p.ink, p.muted, p.accent};
        const auto palettes = [&](uint32_t c) { return std::find(std::begin(own), std::end(own), c) != std::end(own); };
        for (const auto mode : {MeasurementMode::Oscilloscope, MeasurementMode::Generator}) {
            const auto other = open(mode);
            bool foreign = other.top != theme.background || other.drawn != drawn(theme.background) || other.counter != theme.muted;
            for (const auto &card : other.cards) foreign |= card.shown && (palettes(card.fill) || palettes(card.title) || palettes(card.value));
            if (foreign) fail(mode == MeasurementMode::Oscilloscope ? "the Scope after the DMM" : "the generator after the DMM", other);
            same("the DMM on return", open(MeasurementMode::Multimeter), shown);
        }

        // The user's card roles stay theirs; Background recolours the body, never the top bar.
        MeterAppearance custom;
        const uint32_t selection = 0xd03050, text = scheme == Styles::Paper ? 0x101010 : 0xf0f0f0;
        const uint32_t active = 0x30a0d0, inactive = 0x708090, body = 0x405060;
        const auto set = [&](MeterRole role, uint32_t c) {
            custom[role].setColor(ColorValue{ColorValue::Custom, uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)});
        };
        set(MeterRole::CardSelection, selection); set(MeterRole::CardText, text);
        set(MeterRole::CardActive, active); set(MeterRole::CardInactive, inactive); set(MeterRole::Background, body);
        appearance = &custom;
        const auto overridden = reading();
        const auto &mine = view.meterLook();
        if (mine.color(MeterRole::CardSelection) != selection || mine.color(MeterRole::CardText) != text ||
            mine.color(MeterRole::CardActive) != active || mine.color(MeterRole::CardInactive) != inactive ||
            mine.color(MeterRole::Background) != body)
            fail("a role the user set gave way to the palette", overridden);
        if (overridden.top != shown.top || overridden.drawn != shown.drawn || overridden.counter != shown.counter)
            fail("overrides moved the top bar", overridden, &shown);
        if (overridden.cards[overridden.selected].fill != selection) fail("the selected card is not in the user's Card selection", overridden);
        for (unsigned i = 0; i < ui::ParameterBar::Count; ++i) { // Card text where the cards keep it readable.
            const auto &card = overridden.cards[i];
            if (card.shown && i != overridden.selected && card.value != ui::ParameterBar::readable(text, card.fill)) {
                fail("a card's text is not in the user's Card text", overridden); break;
            }
        }
        // Dark: the theme's top bar, the user's selection kept; without the overrides, Dark exactly.
        palette = Styles::Dark;
        const auto back = reading();
        if (back.top != dark.top || back.drawn != dark.drawn || back.counter != dark.counter) fail("Dark after the palette", back, &dark);
        if (back.cards[back.selected].fill != selection) fail("Dark lost the user's Card selection", back);
        appearance = nullptr;
        same("Dark after the overrides", reading(), dark);
    }
    view.counter(false, "");
    if (ok) std::puts("DMM Base colors: Amber and Paper colour the top bar and cards; Dark, overrides, menus, Scope and GEN keep theirs");
    return ok;
}
// Check the generator's localized output state (#403) before the first snapshot, after an update,
// and after switching languages. The top badge also shows communication and hardware status.
bool generatorStates(ApplicationView &view, const Theme &theme) {
    const auto badge = [&] { return lv_label_get_text(view.element(ElementId::Status)); };
    const auto output = [&] { return lv_label_get_text(view.softKeys().value(3)); };
    bool ok = true;
    const auto expect = [&](const char *what, const char *shown, TextId id) {
        const char *expected = tr(id);
        if (std::strcmp(shown, expected) == 0) return;
        std::printf("Generator state FAILED: %s shows \"%s\", expected \"%s\"\n", what, shown, expected);
        ok = false;
    };
    ApplicationState state;
    state.mode = MeasurementMode::Generator;
    const auto open = [&](const char *code) { // Settings > Language rebuilds the view.
        i18n::select(i18n::find(code));
        view.build(theme);
        view.measurement(state);
    };
    const auto language = i18n::language();
    open("de");
    expect("the placeholder badge", badge(), TextId::Off);
    expect("the placeholder Output card", output(), TextId::Off);
    generator::Snapshot snapshot;
    snapshot.status = DataStatus::Ok;
    snapshot.enabled = true;
    view.generator(snapshot);
    expect("the badge", badge(), TextId::On);
    expect("the Output card", output(), TextId::On);
    open("fr");
    expect("the badge after a language switch", badge(), TextId::On);
    expect("the Output card after a language switch", output(), TextId::On);
    const struct { DataStatus status; TextId text; } exchangeStates[] = {
        {DataStatus::Busy, TextId::GeneratorSending},
        {DataStatus::Timeout, TextId::GeneratorNoAck},
        {DataStatus::HardwareError, TextId::GeneratorOutputError},
    };
    for (const auto &exchange : exchangeStates) {
        snapshot.status = exchange.status;
        view.generatorStatus(snapshot);
        expect("the badge's exchange state", badge(), exchange.text);
    }
    snapshot.status = DataStatus::Ok;
    snapshot.enabled = false;
    view.generator(snapshot);
    expect("the badge", badge(), TextId::Off);
    expect("the Output card", output(), TextId::Off);
    i18n::select(language);
    if (ok) std::puts("Generator state: localized badge and Output card, including communication and hardware status");
    return ok;
}
// The FFT waterfall (GitHub #571) through the real Scope view: one row per record and none for a repaint
// or a held repaint; a new row repaints its band and the sweep marker only; the waterfall's own settings
// and another frequency axis clear it, a trace's settings keep it; rows are drawn from its palette; the
// trails it borrowed are zero again in Y-T.
bool waterfallView(ApplicationView &view, lv_display_t *display, const Theme &theme, scope::FrameMetadata m,
                   const uint16_t *const *banks, unsigned samples) {
    bool ok = true;
    const auto fail = [&](const char *what) { std::printf("Waterfall FAILED: %s\n", what); ok = false; };
    view.build(theme);
    view.measurement(ApplicationState{});
    auto &widget = view.waveform();
    const auto &model = widget.model();
    const auto record = [&](uint32_t sequence, bool held) {
        m.sequence = sequence;
        widget.trigger(scope::Channel::Ch1, 12); // The controller passes the level with every frame (showTrigger).
        view.capture(scope::FrameView(m, banks, samples), held, 0, DataStatus::Ok);
        return model.waterfall().count();
    };
    auto options = widget.options();
    options.persistenceMs = plot::InfinitePersistence; // Y-T trails first, in the bitmap the waterfall borrows.
    widget.configure(options);
    record(1, false);
    if (!model.storage().persistence.hasPixels()) fail("Y-T drew no trail");
    plot::Controls controls;
    controls.options = options;
    controls.adjust(plot::Controls::View, -1); // Y-T steps back to the last view.
    char name[32];
    controls.choiceName(plot::Controls::View, controls.choice(plot::Controls::View), name, sizeof name);
    if (controls.options.mode != plot::Mode::Waterfall || controls.choices(plot::Controls::View) != 5 ||
        std::strcmp(name, tr(TextId::ControlsWaterfall)) != 0)
        fail("View does not list Waterfall last");
    options = controls.options;
    widget.configure(options);
    if (record(1, false) != 1 || model.storage().persistence.hasPixels()) fail("the shown record did not make the first row");
    if (record(2, false) != 2 || record(2, false) != 2) fail("a record added no row, or a repaint added one");
    const auto plot = widget.plotArea();
    const unsigned first = model.waterfall().head();
    lv_refr_now(display);
    if (record(3, false) != 3) fail("the third record added no row");
    bool repainted = false;
    for (uint32_t i = 0; i < display->inv_p; ++i) {
        const auto &a = display->inv_areas[i];
        if (a.x2 < plot.x1 || a.x1 > plot.x2 || a.y2 < plot.y1 || a.y1 > plot.y2) continue;
        repainted = true;
        if (a.y1 < plot.y1 + int(first) || a.y2 > plot.y1 + int(first) + 1) fail("a new row repainted more than its band and the marker");
    }
    if (!repainted) fail("a new row repainted nothing");
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(display);
    // The 16 kHz tone at 1 kHz bins, 300 columns over 1024 bins: a bright column near x = 5, a dark floor.
    const uint8_t *row = model.waterfall().row(0);
    const unsigned width = model.viewport().width;
    const auto peak = row ? std::max_element(row, row + width) - row : -1;
    if (!row || peak < 3 || peak > 7 || row[peak] < 48 || row[width / 2] > 8) fail("the first row's levels do not show the tone");
    bool palette = true;
    for (unsigned x = 0; row && x < width; ++x)
        palette &= front[(plot.y1) * 320 + plot.x1 + int(x)] == plot::WaterfallPalette[row[x]];
    if (!palette) fail("the first row is not drawn from the palette");
    const auto readout = widget.palette().readout;
    const uint16_t ink = uint16_t(((readout >> 8) & 0xf800) | ((readout >> 5) & 0x07e0) | ((readout >> 3) & 0x001f));
    if (front[(plot.y1 + int(model.waterfall().head())) * 320 + plot.x1 + int(width / 2)] != ink) fail("no sweep marker under the newest row");
    // A trace's scale keeps the rows; the waterfall's zoom and grid shape clear them, and the shown record
    // makes the first row again.
    options.channels[1].gainPercent = 200;
    widget.configure(options);
    if (record(3, false) != 3) fail("a CH2 gain change cleared the rows");
    options.zoom = 2;
    widget.configure(options);
    if (record(3, false) != 1) fail("zoom kept rows of another frequency axis");
    options.squareGrid = true;
    widget.configure(options);
    if (record(3, false) != 1 || model.waterfall().width() != model.viewport().width) fail("the square grid kept the old rows");
    // The analog gain changes the meaning of the levels even with the same frequency bins.
    record(4, false);
    const double spacing = model.spectrum().binHz;
    m.channels[0].millivoltsPerDivision *= 2;
    m.channels[0].voltsPerCode *= 2;
    if (record(5, false) != 1 || model.spectrum().binHz != spacing)
        fail("another input range with the same bins kept the old rows");
    // Another sample rate is another axis: its first record starts again.
    record(6, false);
    m.samplesPerSecond = {1024000, 1};
    if (record(7, false) != 1) fail("another sample rate kept the rows");
    // HOLD: a held repaint adds nothing; a Single (a new held record) adds its row.
    if (record(8, false) != 2 || record(8, true) != 2 || record(9, true) != 3) fail("HOLD added a row or Single did not");
    widget.clearHistory();
    if (model.waterfall().count() || record(10, false) != 1) fail("Clear kept rows");
    // Back to Y-T: the borrowed bitmap is zero before any trail.
    options.mode = plot::Mode::Time;
    widget.configure(options);
    const auto &bitmap = model.storage().persistence;
    if (std::any_of(bitmap.bytes(), bitmap.bytes() + bitmap.byteCount(), [](uint8_t b) { return b != 0; }))
        fail("Y-T inherited waterfall bytes");
    if (ok) std::puts("Waterfall: a row a record, band repaints, palette, clears on its own settings and axis, HOLD, Y-T trails clean");
    return ok;
}

// Decoder annotation strip insets: all bottom-aligned plot overlays and Y-T+FFT stay above
// DecodeStrip in Time and SpectrumOverlay modes, while Spectrum, XY and Waterfall hide the strip.
bool decodeAnnotationInsets(ApplicationView &view, lv_display_t *display, const Theme &theme,
                            const scope::FrameView &sineFrame, const scope::FrameMetadata &sineMetadata) {
    const auto render = [&] {
        lv_obj_invalidate(lv_screen_active());
        lv_refr_now(display);
    };
    const auto drawn = [](uint32_t color) { return lv_color_to_u16(lv_color_hex(color)); };
    const auto hasColor = [&](int x1, int y1, int x2, int y2, uint32_t color) {
        const uint16_t want = drawn(color);
        for (int y = y1; y <= y2; ++y)
            for (int x = x1; x <= x2; ++x)
                if (front[y * 320 + x] == want) return true;
        return false;
    };

    static uint16_t zeros[4096]{};
    const uint16_t *zeroBanks[] = {zeros, nullptr, nullptr, nullptr};
    auto zeroMeta = sineMetadata;
    zeroMeta.channels[1].enabled = false;
    zeroMeta.sequence = 10;
    const scope::FrameView zeroFrame(zeroMeta, zeroBanks, 4096);

    view.build(theme);
    view.measurement(ApplicationState{});
    auto options = view.waveform().options();
    options.mode = plot::Mode::Time;
    options.squareGrid = false;
    options.averaging = 1;
    options.cursors = {};
    view.waveform().inlineScales(false);
    view.waveform().configure(options);
    view.decoder(true, decoding::View::Annotations);
    view.capture(zeroFrame, false, 0, DataStatus::Ok);
    render();

    const auto area = view.waveform().plotArea();
    lv_area_t strip;
    lv_obj_get_coords(view.decodeStrip().object(), &strip);
    const int stripTop = area.y2 - ui::ScreenLayout::AnnotationStrip + 1;

    bool ok = true;
    const auto report = [&](const char *name, bool passed) {
        std::printf("  decodeAnnotationInsets[%s]: %s\n", name, passed ? "PASS" : "FAIL");
        ok &= passed;
    };
    const auto snap = [&](const char *name) {
        if (screenshots) bmp(directory + "/decode-inset-" + std::string(name) + ".bmp");
    };

    // 1. Strip visibility by plot mode.
    const bool timeShown = view.decodeStrip().visible() && strip.y2 == area.y2 &&
                           lv_area_get_height(&strip) == ui::ScreenLayout::AnnotationStrip;
    options.mode = plot::Mode::Spectrum;
    view.waveform().configure(options);
    view.decoder(true, decoding::View::Annotations);
    const bool fftHidden = !view.decodeStrip().visible();
    options.mode = plot::Mode::XY;
    view.waveform().configure(options);
    view.decoder(true, decoding::View::Annotations);
    const bool xyHidden = !view.decodeStrip().visible();
    options.mode = plot::Mode::Waterfall;
    view.waveform().configure(options);
    view.decoder(true, decoding::View::Annotations);
    const bool waterfallHidden = !view.decodeStrip().visible();
    options.mode = plot::Mode::SpectrumOverlay;
    view.waveform().configure(options);
    view.decoder(true, decoding::View::Annotations);
    const bool overlayShown = view.decodeStrip().visible();
    report("mode_visibility", timeShown && fftHidden && xyHidden && waterfallHidden && overlayShown);

    // 2. Cursor readouts above strip.
    options.mode = plot::Mode::Time;
    options.averaging = 1;
    options.cursors.time = true;
    options.cursors.voltage = true;
    options.cursors.xA = 350;
    options.cursors.xB = 650;
    options.cursors.yA = 250;
    options.cursors.yB = 450;
    view.waveform().configure(options);
    view.decoder(true, decoding::View::Annotations);
    view.capture(zeroFrame, false, 0, DataStatus::Ok);
    render();
    snap("cursor_readouts");
    const bool dtAbove = hasColor(area.x1 + 4, stripTop - 15, area.x1 + 60, stripTop - 1, theme.cursor);
    const bool dvAbove = hasColor(area.x1 + 4, stripTop - 29, area.x1 + 60, stripTop - 16, theme.cursor);
    report("cursor_readouts", dtAbove && dvAbove);

    // 3. Bottom-edge level cursor 'a' tag flipped above strip.
    options.cursors.time = false;
    options.cursors.voltage = true;
    options.cursors.yA = 960;
    options.cursors.yB = 200;
    view.waveform().configure(options);
    view.capture(zeroFrame, false, 0, DataStatus::Ok);
    render();
    snap("level_cursor_tag");
    report("level_cursor_tag", hasColor(area.x2 - 14, stripTop - 15, area.x2, stripTop - 1, theme.cursor));

    // 4. AVG indicator + cursor readout stacking.
    options.averaging = 4;
    options.cursors.time = true;
    options.cursors.voltage = false;
    options.cursors.xA = 350;
    options.cursors.xB = 650;
    view.waveform().configure(options);
    view.capture(zeroFrame, false, 0, DataStatus::Ok);
    render();
    snap("avg_and_cursors");
    const bool avgShown = hasColor(area.x1 + 8, stripTop - 14, area.x1 + 38, stripTop - 1, theme.foreground);
    const bool dtStacked = hasColor(area.x1 + 4, stripTop - 29, area.x1 + 60, stripTop - 15, theme.cursor);
    report("avg_and_cursors", avgShown && dtStacked);

    // 5. Bottom clip arrow 'v' above strip.
    options.averaging = 1;
    options.cursors.time = false;
    options.cursors.voltage = false;
    options.channels[0].positionPermille = 1200;
    view.waveform().configure(options);
    view.capture(zeroFrame, false, 0, DataStatus::Ok);
    render();
    snap("clip_arrow");
    report("clip_arrow", hasColor(area.x2 - 14, stripTop - 14, area.x2, stripTop - 1, theme.channel1));

    // 6. Y-T+FFT scaled spectrum baseline & -80 label above strip.
    options.channels[0].positionPermille = 500;
    options.mode = plot::Mode::SpectrumOverlay;
    options.spectrum.window = scope::SpectrumWindow::Blackman;
    view.waveform().configure(options);
    view.decoder(true, decoding::View::Annotations);
    view.capture(sineFrame, true, 0, DataStatus::Ok);
    render();
    snap("ytfft_overlay");
    const int width = lv_area_get_width(&area);
    const bool baselineAbove = hasColor(area.x1 + width / 2, stripTop - 3, area.x2 - 40, stripTop - 1, theme.math);
    const bool dbLabelAbove = hasColor(area.x2 - 36, stripTop - 28, area.x2 - 2, stripTop - 15, theme.foreground);
    report("ytfft_overlay", baselineAbove && dbLabelAbove);

    // 7. Legacy inline scales above strip.
    options.mode = plot::Mode::Time;
    view.waveform().inlineScales(true);
    view.waveform().configure(options);
    view.decoder(true, decoding::View::Annotations);
    view.capture(zeroFrame, false, 0, DataStatus::Ok);
    render();
    snap("legacy_scales");
    const bool chScaleAbove = hasColor(area.x1 + 4, stripTop - 14, area.x1 + 60, stripTop - 1, theme.channel1);
    const bool tbScaleAbove = hasColor(area.x2 - 98, stripTop - 14, area.x2 - 4, stripTop - 1, theme.foreground);
    report("legacy_scales", chScaleAbove && tbScaleAbove);

    view.decoder(false, decoding::View::Annotations);
    view.waveform().inlineScales(false);
    std::printf("Decoder annotation strip insets: %s\n", ok ? "passed" : "FAILED");
    return ok;
}
} // namespace

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    directory = argv[1];
    screenshots = argc > 2 && !std::strcmp(argv[2], "--screenshots");
    lv_init();
    auto *display = lv_display_create(320, 240);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, screens[0], screens[1], sizeof screens[0], LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush);
    if (!menuRowReuse(display)) {
        std::puts("Menu row retained an obsolete control or lost its value");
        return 1;
    }
    if (!menuGlyphs(display)) {
        std::puts("Menu rows clip tall glyphs");
        return 1;
    }
    if (!trendOverloads()) {
        std::puts("DMM trend overload and span changes FAILED");
        return 1;
    }
    const auto theme = Theme::defaults();
    ApplicationView view;

    // A record: CH1 a sine, CH2 a square; the Bode sweep's points; decoded UART bytes.
    constexpr unsigned Samples = 4096; // At least the FFT's 2048 points.
    static uint16_t samples[Samples];
    for (unsigned i = 0; i < Samples; ++i)
        samples[i] = uint8_t(35 + std::lround(40 * std::sin(i * 32 * 3.141592653589793 / Samples))) |
                     uint16_t(uint8_t(i % 256 < 128 ? -35 : -75)) << 8;
    scope::FrameMetadata metadata;
    metadata.samples = metadata.ring = Samples;
    metadata.samplesPerSecond = {2048000, 1};
    metadata.timebaseNs = 200000;
    metadata.sequence = 1;
    metadata.triggered = true;
    metadata.layout = scope::Layout::Linear;
    for (auto &channel : metadata.channels) { channel.enabled = channel.calibrated = true; channel.voltsPerCode = .01; channel.millivoltsPerDivision = 500; }
    const uint16_t *banks[] = {samples, nullptr, nullptr, nullptr};
    const scope::FrameView frame(metadata, banks, Samples);
    static scope::BodePoint points[21];
    for (unsigned i = 0; i < 21; ++i) {
        points[i].frequencyHz = float(10 * std::pow(10, i / 5.0)); points[i].gainDb = float(-.5 * i); points[i].phaseDeg = float(-4.0 * i);
        points[i].ch1Vpp = 1; points[i].range[0] = points[i].range[1] = 5; points[i].flags = 0; // Measured.
    }
    auto sets = std::make_unique<decoding::ResultSets>();
    auto &built = sets->building();
    built.reset({}, 1, decoding::Protocol::Uart);
    built.samplesPerSecond = {1000000, 1}; built.samples = built.processed = 1000; built.status = decoding::DecodeStatus::Done;
    for (unsigned i = 0; i < 8; ++i) {
        decoding::DecodeEvent e; e.first = i * 100; e.last = e.first + 90; e.kind = decoding::protocols::UartData;
        e.format = decoding::DecodeEvent::Bytes; e.payload = built.reserve(1); e.count = 1; *built.pool(e.payload) = uint8_t('A' + i);
        built.append(e);
    }
    sets->publish();

    { // The gate sees what it gates: a notice too long for the screen is a critical overflow.
        view.build(theme);
        std::string flood;
        while (flood.size() < 1500) flood += "Calibration unavailable, approximate defaults in use. ";
        ui::TextDiagnostics::clear();
        view.notify(Tooltip::Critical, flood.c_str(), lv_tick_get());
        bool seen = false;
        for (unsigned i = 0; i < ui::TextDiagnostics::count(); ++i)
            seen |= ui::TextDiagnostics::at(i).critical && ui::TextDiagnostics::at(i).outcome == ui::TextChoice::Outcome::Overflow;
        if (!seen) { std::puts("gate self-test FAILED: an overflowing notice was not reported"); return 1; }
        view.service(lv_tick_get() + 10000);
    }
    { // Auto HD/Peak (GitHub #215): a clean Single after a noisy RUN is decided alone, graded or not, and
      // a graded one still adds to the density before the history freezes.
        static uint16_t glitch[Samples], clean[Samples];
        for (unsigned i = 35; i < Samples; i += 73) glitch[i] = 70;
        const uint16_t *noisyBanks[] = {glitch, nullptr, nullptr, nullptr}, *cleanBanks[] = {clean, nullptr, nullptr, nullptr};
        auto single = metadata;
        single.channels[1].enabled = false;
        for (const auto grade : {plot::Grade::Off, plot::Grade::Mono}) {
            view.build(theme);
            view.measurement(ApplicationState{});
            auto options = view.waveform().options();
            options.reduction = plot::Reduction::Adaptive;
            options.channels[0].grade = grade;
            const auto &model = view.waveform().model();
            single.sequence = 1;
            const bool configured = view.waveform().configure(options);
            view.capture(scope::FrameView(single, noisyBanks, Samples), false, 0, DataStatus::Ok);
            const bool peakInRun = configured && model.hasFrame() && !model.effectiveMean(0);
            const unsigned density = model.storage().persistence.peak(0);
            single.sequence = 2;
            const scope::FrameView held(single, cleanBanks, Samples);
            view.capture(held, true, 0, DataStatus::Ok);
            const bool decided = model.metadata().sequence == 2 && model.effectiveMean(0);
            const unsigned heldDensity = model.storage().persistence.peak(0);
            const bool counted = grade == plot::Grade::Off || (density && heldDensity > density);
            const auto projections = model.statistics().projections;
            view.waveform().configure(options); // Force a projection of the same held record.
            view.capture(held, true, 0, DataStatus::Ok);
            const bool repainted = model.statistics().projections > projections &&
                                   model.effectiveMean(0) && model.storage().persistence.peak(0) == heldDensity;
            if (!peakInRun || !decided || !counted || !repainted) {
                std::printf("Auto HD/Peak Single (grade %s) FAILED: aPk in RUN %d, aHD in HOLD %d, density accumulated %d, repaint %d\n",
                            grade == plot::Grade::Off ? "Off" : "Mono", peakInRun, decided, counted, repainted);
                return 1;
            }
        }
        std::puts("Auto HD/Peak: a clean Single after a noisy RUN shows aHD, graded and not, after a repaint too");
    }
    if (!waterfallView(view, display, theme, metadata, banks, Samples)) return 1;
    if (!meterPalettes(view, display, theme)) return 1;
    if (!generatorStates(view, theme)) return 1;
    if (!decodeAnnotationInsets(view, display, theme, frame, metadata)) return 1;
    auto *report = std::fopen((directory + "/report.tsv").c_str(), "w");
    if (!report) return 2;
    std::fprintf(report, "language\tscreen\tcomponent\toutcome\tcritical\tbox_w\ttext_w\ttext\n");
    unsigned failed = 0;
    for (unsigned l = 0; l < i18n::languageCount(); ++l) {
        i18n::select(uint8_t(l));
        language = i18n::code(uint8_t(l));
        ui::TextDiagnostics::clear();
        i18n::resetTruncations();
        findings.clear();
        clipped = 0;
        const auto fresh = [&] { view.build(theme); view.battery({4, true, false, false, false}); };
        ApplicationState state;
        // Scope: the record, its Trigger panel, the FFT.
        fresh();
        begin("scope");
        view.measurement(state);
        view.capture(frame, false, 0, DataStatus::Ok);
        view.generatorActive(true);
        shot(display);
        begin("scope-trigger");
        ui::TriggerEditor trigger;
        trigger.calibration(metadata);
        view.properties(trigger, 0);
        shot(display);
        const auto panel = [&](const char *name, const ui::PropertyList &list) {
            for (unsigned row = 0; row < list.count(); row += 5) {
                const auto label = std::string(name) + "-" + std::to_string(row / 5 + 1);
                begin(label.c_str());
                view.properties(list, row);
                shot(display);
            }
        };
        ui::ScopeActions actions;
        using AnalyzePage = ui::AnalyzeMenu::Page;
        panel("analyze", ui::AnalyzeMenu(actions, AnalyzePage::Root));
        panel("analyze-save", ui::AnalyzeMenu(actions, AnalyzePage::Save));
        panel("analyze-position", ui::AnalyzeMenu(actions, AnalyzePage::Position));
        fresh();
        view.measurement(state);
        auto options = view.waveform().options();
        generator::Snapshot fftOutput;
        fftOutput.enabled = true;
        fftOutput.applied.actualHz = {1000, 1};
        for (const auto mode : {plot::Mode::Spectrum, plot::Mode::SpectrumOverlay}) {
            options.mode = plot::Mode::Time;
            options.squareGrid = mode == plot::Mode::SpectrumOverlay;
            options.cursors.voltage = mode == plot::Mode::Spectrum;
            view.waveform().configure(options);
            view.capture(frame, true, 0, DataStatus::Ok);
            const auto area = view.waveform().plotArea();
            options.mode = mode;
            view.waveform().configure(options);
            view.capture(frame, true, 0, DataStatus::Ok);
            for (const auto shape : {generator::Shape::Sine, generator::Shape::PositiveSine}) {
                fftOutput.requested.shape = shape;
                const bool halved = shape == generator::Shape::PositiveSine;
                if (mode == plot::Mode::Spectrum) begin(halved ? "scope-fft-gen-long" : "scope-fft-gen");
                else begin(halved ? "scope-ytfft-gen-long" : "scope-ytfft-gen");
                view.scopeGenerator(fftOutput, halved);
                shot(display);
                const auto shown = view.waveform().plotArea();
                if (shown.x1 != area.x1 || shown.x2 != area.x2 || shown.y1 != area.y1 || shown.y2 != area.y2) {
                    std::printf("%s %s FAILED: FFT and Y-T graticules differ\n", language.c_str(), screen.c_str());
                    return 1;
                }
                const auto *shapeName = tr(generator::ShapeTexts[unsigned(shape)]);
                char expected[96];
                if (halved) i18n::format<TextId::GeneratorNoteHalved>(expected, sizeof expected, shapeName, "1kHz");
                else i18n::format<TextId::GeneratorNoteShape>(expected, sizeof expected, shapeName, "1kHz");
                if (!spectrumNote(view, expected)) {
                    std::printf("%s %s FAILED: expected a complete GEN note at the top of the plot: %s\n",
                                language.c_str(), screen.c_str(), expected);
                    return 1;
                }
            }
            fftOutput.enabled = false;
            view.scopeGenerator(fftOutput, false);
            const auto hidden = view.waveform().plotArea();
            if (*view.waveform().note() || hidden.x1 != area.x1 || hidden.x2 != area.x2 ||
                hidden.y1 != area.y1 || hidden.y2 != area.y2) {
                std::printf("%s %s FAILED: hiding GEN changed the plot or left its note visible\n", language.c_str(), screen.c_str());
                return 1;
            }
            fftOutput.enabled = true;
        }
        // The square Y-T+FFT plot above the decoder table uses the same columns as Y-T.
        begin("scope-ytfft-gen-decoder");
        view.decoder(true, decoding::View::Split);
        options.spectrum.window = scope::SpectrumWindow::Blackman;
        view.waveform().configure(options);
        view.capture(frame, true, 0, DataStatus::Ok);
        view.scopeGenerator(fftOutput, true);
        shot(display);
        char splitNote[96];
        const char *shapeName = tr(TextId::ShapePositiveSine);
        const int room = view.waveform().noteRoom();
        i18n::format<TextId::GeneratorNoteHalved>(splitNote, sizeof splitNote, shapeName, "1kHz");
        if (ui::Elements::textWidth(splitNote, 12) > room)
            i18n::format<TextId::GeneratorNoteShape>(splitNote, sizeof splitNote, shapeName, "1kHz");
        if (ui::Elements::textWidth(splitNote, 12) > room)
            i18n::format<TextId::GeneratorNote>(splitNote, sizeof splitNote, "1kHz");
        if (!spectrumNote(view, splitNote) || view.waveform().model().viewport().width != 181) {
            std::printf("%s %s FAILED: square split plot or GEN note\n", language.c_str(), screen.c_str());
            return 1;
        }
        begin("scope-ytfft-unavailable");
        auto shortRecord = metadata;
        shortRecord.samples = shortRecord.ring = 512;
        ++shortRecord.sequence;
        view.capture(scope::FrameView(shortRecord, banks, Samples), true, 0, DataStatus::Ok);
        if (!view.waveform().model().hasFrame() || view.waveform().model().spectrum().valid) {
            std::printf("%s %s FAILED: expected a held record too short for FFT\n", language.c_str(), screen.c_str());
            return 1;
        }
        shot(display);
        view.decoder(false, decoding::View::Split);
        // The FFT waterfall with a sweep of rows, its frequency strip and the Analyze card's view name.
        fresh();
        begin("scope-waterfall");
        view.measurement(state);
        auto waterfall = view.waveform().options();
        waterfall.mode = plot::Mode::Waterfall;
        view.waveform().configure(waterfall);
        auto rows = metadata;
        for (unsigned i = 0; i < 40; ++i, ++rows.sequence) view.capture(scope::FrameView(rows, banks, Samples), false, 0, DataStatus::Ok);
        shot(display);
        // The decoder over the record: its table and strip, then its panel.
        fresh();
        begin("decoder");
        view.measurement(state);
        view.capture(frame, false, 0, DataStatus::Ok);
        view.decoder(true, decoding::View::Split);
        view.capture(frame, false, 0, DataStatus::Ok); // Drawn in the split's plot.
        ui::DecodeTable::Content table;
        table.set = sets->published(); table.sets = sets.get(); table.revision = sets->revision(); table.selected = 3;
        view.decoderResults(table, "DONE 8 ev", nullptr);
        shot(display);
        begin("decoder-panel");
        view.properties(ui::DecoderProperties(), 0);
        shot(display);
        decoding::Settings uartPanel;
        uartPanel.protocol = decoding::Protocol::Uart;
        uartPanel.enabled = true;
        using DecoderPage = ui::DecoderProperties::Page;
        auto swdPanel = uartPanel;
        swdPanel.protocol = decoding::Protocol::Swd;
        swdPanel.channel = 1;
        panel("decoder-swd", ui::DecoderProperties(swdPanel));
        panel("decoder-swd-options", ui::DecoderProperties(swdPanel, DecoderPage::Protocol));
        panel("decoder-swd-thresholds", ui::DecoderProperties(swdPanel, DecoderPage::Thresholds));
        panel("decoder-uart", ui::DecoderProperties(uartPanel));
        panel("decoder-uart-options", ui::DecoderProperties(uartPanel, DecoderPage::Protocol));
        panel("decoder-thresholds", ui::DecoderProperties(uartPanel, DecoderPage::Thresholds));
        view.decoder(false, decoding::View::Split);
        // The live Table with a history whose newest burst was cut by its record (GitHub #477): its line fits.
        fresh();
        begin("decoder-table-cut");
        view.measurement(state);
        view.decoder(true, decoding::View::Table);
        decoding::TableHistory history;
        const decoding::UartSettings uart;
        history.observe(nullptr, sets->revision() - 1, uart);
        history.observe(sets->published(), sets->revision(), uart); // Its events from the record's first point: a slice.
        if (!history.cut()) { std::printf("%s %s FAILED: expected a cut burst\n", language.c_str(), screen.c_str()); return 1; }
        table.history = &history; table.historyVersion = history.version(); table.selected = 0;
        view.decoderResults(table, "DONE 8 ev", nullptr);
        shot(display);
        view.decoder(false, decoding::View::Table);
        // The DMM: digital, then the analog dial.
        fresh();
        begin("dmm");
        state.mode = MeasurementMode::Multimeter;
        view.measurement(state);
        dmm::Result result;
        result.kind = dmm::Kind::Dc; result.range = dmm::RangeMode::Auto;
        result.primary = {-12.345, Quantity::Voltage, DataStatus::Ok};
        std::strcpy(result.mainText, "-12.345"); result.rawMagnitude = 12345; result.decimals = 3; std::strcpy(result.unit, "V");
        dmm::Statistics statistics;
        statistics.push({-12.348, Quantity::Voltage, DataStatus::Ok});
        statistics.push(result.primary);
        view.multimeter(result, false, DataStatus::Ok, &statistics);
        view.multimeterStatus(result, false, DataStatus::Ok);
        shot(display);
        // GitHub #242: removing the bar lowers the reading into its rows instead of leaving a hole below.
        const auto withBar = view.meterReadingBox();
        ui::MeterContext noBar;
        noBar.statistics = &statistics;
        noBar.showBar = false;
        view.multimeter(result, false, DataStatus::Ok, noBar);
        const auto withoutBar = view.meterReadingBox();
        const bool statisticsClear = clearAboveKeys(display);
        ui::MeterContext bare;
        bare.showStatistics = false;
        bare.showBar = false;
        view.multimeter(result, false, DataStatus::Ok, bare);
        const auto withoutBarOrStatistics = view.meterReadingBox();
        ui::MeterContext barOnly;
        barOnly.showStatistics = false;
        view.multimeter(result, false, DataStatus::Ok, barOnly);
        const auto withoutStatistics = view.meterReadingBox();
        const bool barClear = clearAboveKeys(display);
        if (withoutBar.y1 <= withBar.y1 || withoutBarOrStatistics.y1 <= withBar.y1 || withoutStatistics.y1 <= withBar.y1) {
            std::printf("%s: removing the bar or statistics did not lower the DMM reading\n", language.c_str());
            ++failed;
        }
        if (!statisticsClear || !barClear) {
            std::printf("%s: the DMM's MIN/MAX/AVG or bar is within MinGap of the keys\n", language.c_str());
            ++failed;
        }
        view.multimeter(result, false, DataStatus::Ok, &statistics);
        begin("dmm-analog");
        view.multimeter(result, false, DataStatus::Ok, ui::MeterContext{&statistics, nullptr, nullptr, 3, true, 0, 0});
        shot(display);
        // The high-voltage warning (GitHub #327) at 230 V AC: the bolt after the sign, the digits and
        // their unit in red, digital and analog.
        auto mains = result;
        mains.kind = dmm::Kind::Ac; mains.trueRms = true;
        mains.primary = {230.4, Quantity::Voltage, DataStatus::Ok};
        std::strcpy(mains.mainText, "230.4"); mains.rawMagnitude = 2304; mains.decimals = 1;
        ui::MeterContext warningContext;
        warningContext.voltageWarning = dmm::VoltageWarning().warns(mains, false);
        warningContext.warningColor = ColorCatalog::Red;
        begin("dmm-high-voltage");
        view.multimeter(mains, false, DataStatus::Ok, warningContext);
        shot(display);
        begin("dmm-high-voltage-analog"); // The default: the sign only.
        warningContext.warningColor = MeterPreferences::DefaultWarningColor;
        warningContext.display = 3;
        view.multimeter(mains, false, DataStatus::Ok, warningContext);
        shot(display);
        // 4-20 mA current-loop mode (GitHub #276): default 0-100%, custom span HIGH, and analog dial.
        dmm::Result loopReading;
        loopReading.kind = dmm::Kind::Dc; loopReading.range = dmm::RangeMode::Auto; loopReading.currentInput = true;
        loopReading.primary = {0.012, Quantity::Current, DataStatus::Ok};
        std::strcpy(loopReading.mainText, "12.000"); loopReading.rawMagnitude = 12000; loopReading.decimals = 3; std::strcpy(loopReading.unit, "mA");
        dmm::Statistics loopStats;
        loopStats.push({0.004, Quantity::Current, DataStatus::Ok});
        loopStats.push({0.020, Quantity::Current, DataStatus::Ok});
        loopStats.push(loopReading.primary);
        ui::MeterContext loopContext;
        loopContext.statistics = &loopStats;
        loopContext.currentLoop = true;
        begin("dmm-current-loop");
        view.multimeter(loopReading, false, DataStatus::Ok, loopContext);
        shot(display);
        loopReading.primary = {0.021, Quantity::Current, DataStatus::Ok};
        std::strcpy(loopReading.mainText, "21.000"); loopReading.rawMagnitude = 21000;
        loopContext.loopSettings = {-400, 1000};
        begin("dmm-current-loop-custom");
        view.multimeter(loopReading, false, DataStatus::Ok, loopContext);
        shot(display);
        loopContext.display = 3;
        begin("dmm-current-loop-analog");
        view.multimeter(loopReading, false, DataStatus::Ok, loopContext);
        // Let the needle reach the reading before capturing the frame.
        for (unsigned t = 0; t < 2400; t += 16)
            view.multimeterBar(loopReading, DataStatus::Ok, nullptr, lv_tick_get() + t);
        shot(display);
        // The mapped value in the large digits, the mA and its tag under them; NAMUR NE43's fault and
        // open-loop tags; square-root flow on a wide whole-unit span.
        loopContext.display = 0;
        loopReading.primary = {0.012, Quantity::Current, DataStatus::Ok};
        std::strcpy(loopReading.mainText, "12.000"); loopReading.rawMagnitude = 12000;
        loopContext.loopSettings = {320, 2120, dmm::LoopUnit::Fahrenheit, dmm::CurrentLoopSettings::ScaledPrimary};
        begin("dmm-current-loop-scaled");
        view.multimeter(loopReading, false, DataStatus::Ok, loopContext);
        shot(display);
        loopReading.primary = {0.0215, Quantity::Current, DataStatus::Ok};
        std::strcpy(loopReading.mainText, "21.500"); loopReading.rawMagnitude = 21500;
        loopContext.loopSettings = {0, 1000, dmm::LoopUnit::Auto, dmm::CurrentLoopSettings::Namur};
        begin("dmm-current-loop-namur");
        view.multimeter(loopReading, false, DataStatus::Ok, loopContext);
        shot(display);
        loopReading.primary = {0.0002, Quantity::Current, DataStatus::Ok};
        std::strcpy(loopReading.mainText, "0.200"); loopReading.rawMagnitude = 200;
        loopContext.loopSettings = {0, 200000, dmm::LoopUnit::Cfm, uint8_t(dmm::CurrentLoopSettings::Namur |
            dmm::CurrentLoopSettings::SquareRoot | dmm::CurrentLoopSettings::ScaledPrimary | dmm::CurrentLoopSettings::WholeNumbers)};
        begin("dmm-current-loop-open");
        view.multimeter(loopReading, false, DataStatus::Ok, loopContext);
        shot(display);
        loopContext.loopSettings = {0, 1000, dmm::LoopUnit::Auto, dmm::CurrentLoopSettings::ZeroBased};
        begin("dmm-current-loop-zero");
        view.multimeter(loopReading, false, DataStatus::Ok, loopContext);
        shot(display);
        loopReading.primary = {0.008, Quantity::Current, DataStatus::Ok};
        std::strcpy(loopReading.mainText, "8.000"); loopReading.rawMagnitude = 8000;
        loopContext.loopSettings = {0, 10000, dmm::LoopUnit::Gpm,
                                    uint8_t(dmm::CurrentLoopSettings::WholeNumbers | dmm::CurrentLoopSettings::SquareRoot)};
        begin("dmm-current-loop-flow");
        view.multimeter(loopReading, false, DataStatus::Ok, loopContext);
        shot(display);
        begin("dmm-trend");
        dmm::History trend;
        const auto interval = trend.spanUs() / dmm::History::Columns;
        for (unsigned c = 0; c < dmm::History::Columns; ++c) {
            const auto time = c * interval;
            if (c >= 102 && c < 138) trend.overload(time);
            else trend.push(12000 + 1800 * std::sin(c * .07), time);
        }
        result.kind = dmm::Kind::Resistance;
        result.primary = {10600, Quantity::Resistance, DataStatus::Ok};
        std::strcpy(result.mainText, "10.600"); result.rawMagnitude = 10600; std::strcpy(result.unit, "kOhm");
        ui::MeterContext trendContext;
        trendContext.history = &trend;
        trendContext.display = 2;
        trendContext.nowUs = trend.spanUs() - interval;
        view.multimeter(result, false, DataStatus::Ok, trendContext);
        shot(display);
        lv_font_glyph_dsc_t omega{};
        if (!lv_font_get_glyph_dsc(ui::Elements::font(12), &omega, U'Ω', 0) || !omega.resolved_font) {
            std::printf("%s: Ω is missing from the DMM trend font\n", language.c_str());
            ++failed;
        }
        // Thermocouple type selection and the out-of-range junction on both source paths.
        const dmm::TemperatureSettings junction{-100, false, dmm::JunctionSource::Manual, dmm::ThermocoupleType::B};
        ui::MeterProperties meter(result);
        meter.temperature(junction);
        ui::MeterMenu meterMenu(meter);
        using MeterPage = ui::MeterMenu::Page;
        panel("dmm-measurement", meterMenu);
        meterMenu.page(MeterPage::Logging);
        panel("dmm-logging", meterMenu);
        meterMenu.page(MeterPage::Statistics);
        panel("dmm-statistics-menu", meterMenu);
        meterMenu.page(MeterPage::Appearance);
        panel("dmm-appearance", meterMenu);
        meterMenu.page(MeterPage::FunctionKeys);
        panel("dmm-function-keys", meterMenu);
        meterMenu.page(MeterPage::Alerts);
        begin("dmm-voltage-warning-row");
        view.properties(meterMenu, meterMenu.row(ui::MeterProperties::VoltageWarning));
        shot(display);
        begin("dmm-voltage-warning");
        view.properties(ui::MeterVoltageWarningProperties(), ui::MeterVoltageWarningProperties::Color);
        shot(display);
        begin("dmm-current-loop-panel");
        view.properties(ui::MeterCurrentLoopProperties({-400, 1000}), ui::MeterCurrentLoopProperties::Low);
        shot(display);
        begin("dmm-current-loop-panel-options");
        view.properties(ui::MeterCurrentLoopProperties({0, 20000, dmm::LoopUnit::Ppm, uint8_t(dmm::CurrentLoopSettings::WholeNumbers |
            dmm::CurrentLoopSettings::Namur | dmm::CurrentLoopSettings::ScaledPrimary)}), ui::MeterCurrentLoopProperties::Readout);
        shot(display);
        begin("dmm-thermocouple");
        meterMenu.page(MeterPage::Temperature);
        view.properties(meterMenu, meterMenu.row(ui::MeterProperties::ThermocoupleType));
        shot(display);
        begin("dmm-thermocouple-manual");
        view.properties(meterMenu, meterMenu.row(ui::MeterProperties::ColdJunction));
        shot(display);
        auto automatic = junction;
        automatic.source = dmm::JunctionSource::McuLive;
        meter.temperature(automatic).mcuJunction(-100);
        begin("dmm-thermocouple-mcu");
        view.properties(meterMenu, meterMenu.row(ui::MeterProperties::JunctionSource));
        shot(display);
        begin("dmm-thermocouple-warning");
        char warning[96];
        i18n::format<TextId::MsgTypeJunction>(warning, sizeof warning, "B", i18n::Integer(0), i18n::Integer(100));
        view.notify(Tooltip::Usage, warning, lv_tick_get());
        shot(display);
        view.service(lv_tick_get() + 10000);
        // The generator and its Wave panel.
        fresh();
        begin("generator");
        state.mode = MeasurementMode::Generator;
        view.measurement(state);
        generator::Snapshot output;
        output.status = DataStatus::Ok; output.applied.actualHz = {1000, 1};
        view.generator(output);
        shot(display);
        begin("generator-wave");
        ui::GeneratorEditor wave;
        wave.begin(output.requested, ui::GeneratorEditor::Page::Wave);
        view.properties(wave, 0);
        shot(display);
        begin("generator-parameters");
        wave.begin(output.requested, ui::GeneratorEditor::Page::Parameters);
        view.properties(wave, 0);
        shot(display);
        begin("generator-output");
        wave.begin(output.requested, ui::GeneratorEditor::Page::Output);
        view.properties(wave, 0);
        shot(display);
        // Bode: the plot, its results, its table.
        fresh();
        state.mode = MeasurementMode::Oscilloscope;
        view.measurement(state);
        ui::BodeViewData bode;
        bode.points = points; bode.count = bode.measured = 21; bode.cursor.point = 7;
        bode.markers.total = 21; bode.markers.lower = bode.markers.upper = bode.markers.phase0 = bode.markers.phase180 = 21;
        bode.status = "--"; bode.startHz = 10; bode.stopHz = 100000;
        begin("bode");
        view.bodePlot(bode);
        shot(display);
        begin("bode-results");
        bode.results = true; view.bodePlot(bode);
        shot(display);
        begin("bode-table");
        bode.results = false; bode.cursor.table = true; view.bodePlot(bode);
        shot(display);
        view.bode().hide();
        // A notice of several lines over the Scope.
        fresh();
        begin("notice");
        view.measurement(state);
        char longer[512];
        std::snprintf(longer, sizeof longer, "%s %s", tr(TextId::MsgFactoryCalibrationUnavailableDefaults),
                      tr(TextId::MsgBadSettingsArchivedBackupCopyRestored));
        view.notify(Tooltip::Critical, longer, lv_tick_get());
        shot(display);
        view.service(lv_tick_get() + 10000);

        unsigned critical = 0;
        for (unsigned i = 0; i < ui::TextDiagnostics::count(); ++i) {
            const auto &r = ui::TextDiagnostics::at(i);
            const char *outcome = r.outcome == ui::TextChoice::Outcome::Overflow ? "overflow" : "ellipsis";
            std::fprintf(report, "%s\t%s\t%s\t%s\t%d\t%d\t%d\t%s\n", language.c_str(), r.screen, r.component, outcome, int(r.critical),
                         r.boxWidth, r.width, cell(r.text).c_str());
            critical += r.critical && r.outcome == ui::TextChoice::Outcome::Overflow;
        }
        for (const auto &f : findings)
            std::fprintf(report, "%s\t%s\t%s\t%s\t-\t%d\t%d\t%s\n", f.language.c_str(), f.screen.c_str(), f.component.c_str(), f.reason.c_str(),
                         f.boxWidth, f.width, cell(f.text.c_str()).c_str());
        const unsigned shortened = i18n::truncations();
        for (unsigned i = 0; i < shortened && i < i18n::TruncationCapacity; ++i)
            std::fprintf(report, "%s\t-\tbuffer\tshortened\t-\t%zu\t-\t%s\n", language.c_str(), i18n::truncation(i).capacity,
                         cell(i18n::truncation(i).pattern).c_str());
        const bool ok = !critical && !clipped && !shortened;
        std::printf("%-6s %s: %u fitting reports (%u critical overflow), %u labels clipped or outside, %u texts shortened\n",
                    language.c_str(), ok ? "passed" : "FAILED", ui::TextDiagnostics::count(), critical, clipped, shortened);
        failed += !ok;
    }
    std::fclose(report);
    std::printf("Main screens (Scope, FFT, Trigger, decoder, DMM, generator, Bode, notice) in %u languages: %s; findings in %s/report.tsv\n",
                i18n::languageCount(), failed ? "FAILED" : "passed", directory.c_str());
    return failed ? 1 : 0;
}
