// The main screens in every language of locales/languages.json, drawn by the real views
// (scripts/test_ui_screens.py builds and runs this). Coverage includes Scope, FFT, FFT waterfall, Trigger and
// Analyze panels, DMM digital, analog, live trend and menus, the generator and its panels, the Bode plot, results
// and table, the decoder's panels, table and strip with decoded events, and a long notice.
// Gate for each language: no critical overflow (a setting, value, reading, state or warning that does
// not fit: ui::TextDiagnostics), no label clipped (one ending in an ellipsis is a name and allowed) or
// outside its parent or the screen, no text shortened by its buffer (i18n::truncations).
// argv[1]: the output directory (report.tsv; with --screenshots, <code>-<screen>.bmp).
#include "channel_filters.hpp"
#include "cursor_values.hpp"
#include <cassert>
#include "openosc/ui/components/recorder_view.hpp"
#include "openosc/ui/editors/meter_qc_properties.hpp"
#include "openosc/ui/format/qc_statistics_view.hpp"
#include "openosc/decode/protocols/midi.hpp"
#include "openosc/decode/protocols/types.hpp"
#include "openosc/decode/result.hpp"
#include "openosc/decode/table_history.hpp"
#include "openosc/generator/capabilities.hpp"
#include "openosc/generator/waveform.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/ui/application_view.hpp"
#include "openosc/ui/components/menu_row.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/ui/components/tube_digits.hpp"
#include "openosc/ui/editors/decoder_properties.hpp"
#include "openosc/ui/editors/generator_editor.hpp"
#include "openosc/ui/editors/meter_menu.hpp"
#include "openosc/ui/editors/scope_actions.hpp"
#include "openosc/ui/editors/waveform_clone_properties.hpp"
#include "openosc/ui/scope/display_properties.hpp"
#include "openosc/ui/editors/meter_current_loop_properties.hpp"
#include "openosc/ui/editors/meter_voltage_warning_properties.hpp"
#include "openosc/ui/editors/property_navigator.hpp"
#include "openosc/ui/editors/trigger_editor.hpp"
#include "openosc/ui/editors/theme_list.hpp"
#include "openosc/ui/editors/scope_appearance_properties.hpp"
#include "openosc/ui/editors/scope_editor.hpp"
#include "openosc/ui/editors/cutoff_keypad.hpp"
#include "openosc/ui/screens/meter_screen.hpp"
#include "openosc/ui/scope/controls.hpp"
#include "openosc/ui/scope/display_properties.hpp"
#include <random>
#include "src/display/lv_display_private.h" // The display's invalidated areas (the waterfall's repaint).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include <random>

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
    ui::TextDiagnostics::screen(screen.c_str()); // It keeps the pointer.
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
    // Y-T + FFT reserves the trigger strip even when the delay label is hidden.
    const bool overlay = view.waveform().options().mode == plot::Mode::SpectrumOverlay;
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
        return note.y1 == area.y1 + (overlay ? plot::PlotFrame::TriggerHeight + 1 : 0) && note.y2 <= area.y2 && note.x1 >= area.x1 && note.x2 <= area.x2 &&
               ui::TextFit::width(expected, lv_obj_get_style_text_font(child, LV_PART_MAIN)) <= lv_obj_get_content_width(child);
    }
    return false;
}
// Channel > Filter's tags (Painter::filterTags): both channels, with and without Show filter details, a refusal,
// AVG, Swap CH1/CH2, cursors, and the views that filter nothing. Leaves the filters on.
bool channelFilterTags(ApplicationView &view, lv_display_t *display, const scope::FrameView &frame) {
    auto &wave = view.waveform();
    const auto &model = wave.model();
    const Theme &theme = Theme::builtin();
    const auto options = [&](plot::Mode mode, unsigned averaging, bool cursors = false, plot::Math math = plot::Math::Off) {
        auto o = wave.options();
        o.mode = mode; o.averaging = uint8_t(averaging); o.math = math;
        o.cursors.time = o.cursors.voltage = cursors;
        wave.configure(o);
        wave.setFrame(frame);
    };
    const auto filter = [&](plot::FilterKind one, double hz1, plot::FilterKind two, double hz2, bool details) {
        plot::ChannelFilters f;
        f.channels[0].kind(one); f.channels[0].cutoffHz(hz1);
        f.channels[1].kind(two); f.channels[1].cutoffHz(hz2);
        f.details(details);
        wave.filters(f);
        wave.setFrame(frame);
    };
    // The tag row `row` from the plot's bottom: the pixels of `colour` in its first `width` columns.
    const auto count = [&](unsigned row, uint32_t colour, int width) {
        const auto area = wave.plotArea();
        const uint16_t wanted = lv_color_to_u16(lv_color_hex(colour));
        unsigned n = 0;
        for (int y = area.y2 + 1 - 14 * int(row + 1); y <= area.y2 - 14 * int(row); ++y)
            for (int x = area.x1 + 8; x < area.x1 + 8 + width; ++x) n += front[y * 320 + x] == wanted;
        return n;
    };
    constexpr int Tag = 40; // Within the shortest tag.
    constexpr unsigned Fill = 14 * Tag / 2; // Refused: more than half is the colour. Applied: glyphs only.
    const auto draw = [&](const char *name) { begin(name); shot(display); };
    const auto applied = [&](unsigned row, uint32_t colour) { const auto n = count(row, colour, Tag); return n > 5 && n < Fill; };
    const auto refused = [&](unsigned row, uint32_t colour) { return count(row, colour, Tag) > Fill; };
    const auto reason = [&](unsigned row, uint32_t colour) { return count(row, colour, 3 * Tag) > 3 * Fill; }; // Far wider than "CH1 RAW".
    const auto check = [](bool ok, const char *what) { if (!ok) std::printf("Channel filter tags FAILED: %s, %s\n", language.c_str(), what); return ok; };
    using K = plot::FilterKind;
    using S = plot::FilterState;
    bool ok = true;
    options(plot::Mode::Time, 1);
    for (const bool details : {true, false}) {
        filter(K::LowPass, 5000, K::HighPass, 2000, details);
        draw(details ? "scope-channel-filters" : "scope-channel-filters-short");
        ok &= check(model.filterState(0) == S::Applied && model.filterState(1) == S::Applied, "both applied");
        ok &= check(applied(1, theme.channel1) && applied(0, theme.channel2), "CH1 above CH2");
        filter(K::HighPass, 2e6, K::LowPass, 2000, details); // CH1 above half the rate, CH2 filtered.
        draw(details ? "scope-channel-filters-refused" : "scope-channel-filters-refused-short");
        ok &= check(model.filterState(0) == S::Refused && model.filterState(1) == S::Applied, "one refused");
        ok &= check(refused(1, theme.channel1) && applied(0, theme.channel2), "a refusal is filled, details or not");
    }
    // Both reasons on a full plot, on one for the short texts and on one too narrow for a reason ("CH1 RAW") and a
    // filter's name ("CH2 LPF").
    auto *box = view.element(ElementId::Waveform);
    const int full = lv_obj_get_width(box);
    for (const int width : {full, 230, 130}) {
        lv_obj_set_width(box, width);
        const std::string size = width == full ? "" : width == 230 ? "-short" : "-narrow";
        filter(K::Notch50, 1000, K::LowPass, 2000, true); // The record is shorter than a mains period.
        draw(("scope-channel-filters-period" + size).c_str());
        ok &= check(model.filterIssue(0) == plot::MathIssue::Period && refused(1, theme.channel1) && applied(0, theme.channel2), "no mains period");
        if (width == full) ok &= check(reason(1, theme.channel1), "the period's reason fits the plot");
        filter(K::HighPass, 2e6, K::LowPass, 2000, true);
        draw(("scope-channel-filters-cutoff" + size).c_str());
        ok &= check(model.filterIssue(0) == plot::MathIssue::Cutoff && refused(1, theme.channel1) && applied(0, theme.channel2), "above half the rate");
        if (width == full) ok &= check(reason(1, theme.channel1), "the sample rate's reason fits the plot");
    }
    lv_obj_set_width(box, full);
    filter(K::HighPass, 2e6, K::LowPass, 2000, false);
    options(plot::Mode::Time, 4); // AVG keeps the bottom row.
    draw("scope-channel-filters-avg");
    ok &= check(refused(2, theme.channel1) && applied(1, theme.channel2), "over AVG");
    options(plot::Mode::Time, 1, true); // The cursors' readouts go above the tags.
    draw("scope-channel-filters-cursors");
    ok &= check(refused(1, theme.channel1) && applied(0, theme.channel2), "under the cursor readouts");
    options(plot::Mode::Time, 1);
    wave.channelView({true}); // Input 2 is the on-screen CH1.
    draw("scope-channel-filters-swapped");
    ok &= check(applied(1, theme.channel1) && refused(0, theme.channel2), "swapped");
    wave.channelView({});
    // MATH draws the raw inputs: the same columns with the channels filtered and not.
    for (const auto math : {plot::Math::Add, plot::Math::Multiply, plot::Math::LowPass}) {
        options(plot::Mode::Time, 1, false, math);
        filter(K::Off, 1000, K::Off, 1000, false);
        const auto raw = model.storage().traces[plot::MathView::TraceIndex];
        const auto channel = model.storage().traces[0];
        filter(K::LowPass, 5000, K::HighPass, 2000, false);
        const auto &traces = model.storage().traces;
        const size_t bytes = model.viewport().width * sizeof raw.columns[0];
        ok &= check(raw.enabled && !std::memcmp(raw.columns, traces[plot::MathView::TraceIndex].columns, bytes), "MATH of the raw inputs");
        ok &= check(std::memcmp(channel.columns, traces[0].columns, bytes) != 0, "CH1 filtered beside MATH");
    }
    // Views that filter nothing, and a hidden channel, claim nothing.
    for (const auto mode : {plot::Mode::XY, plot::Mode::Spectrum, plot::Mode::Waterfall, plot::Mode::Eye}) {
        options(mode, 1);
        ok &= check(model.filterState(0) == S::Off && model.filterState(1) == S::Off, "no filter in this view");
    }
    options(plot::Mode::Time, 1);
    auto hidden = wave.options();
    hidden.channels[0].visible = false;
    wave.configure(hidden);
    wave.setFrame(frame);
    ok &= check(model.filterState(0) == S::Off && model.filterState(1) == S::Applied, "a hidden channel");
    hidden.channels[0].visible = true;
    wave.configure(hidden);
    wave.setFrame(frame);
    return ok;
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
// QC check's rows in both methods: Beep only where the board has tones (GitHub #752), Results and Statistics
// only while the check is on, every other row always, each found again by its index.
bool qcRows(dmm::QcSettings settings) {
    using Row = ui::MeterQcProperties::Row;
    for (const auto mode : {dmm::QcMode::Tolerance, dmm::QcMode::Limits}) {
        settings.mode = mode;
        const bool limits = mode == dmm::QcMode::Limits;
        const ui::MeterQcProperties list(settings);
        unsigned index = 0;
        for (const Row row : {Row::Method, limits ? Row::Low : Row::Nominal, limits ? Row::High : Row::Tolerance, Row::Beep, Row::Display,
                              Row::CpkOnScreen, Row::Results, Row::Statistics, Row::Reset, Row::Files}) {
            if (row == Row::Beep && !board::Current::Features.diodeTones) continue;
            if ((row == Row::Results || row == Row::Statistics) && !settings.enabled) continue;
            if (list.row(index) != row || list.index(row) != index) {
                std::printf("QC check FAILED: row %u, method %u, check %s\n", index, unsigned(mode), settings.enabled ? "on" : "off");
                return false;
            }
            ++index;
        }
        if (list.count() != index || list.row(index) != Row::Count) {
            std::printf("QC check FAILED: %u rows, expected %u\n", list.count(), index);
            return false;
        }
    }
    return true;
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
    controls.adjust(plot::Controls::View, -1); // Y-T steps back to the last view (Eye), then the one before.
    controls.adjust(plot::Controls::View, -1);
    char name[32];
    controls.choiceName(plot::Controls::View, controls.choice(plot::Controls::View), name, sizeof name);
    if (controls.options.mode != plot::Mode::Waterfall || controls.choices(plot::Controls::View) != 6 ||
        std::strcmp(name, tr(TextId::ControlsWaterfall)) != 0)
        fail("View does not list Waterfall before Eye");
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

// The eye diagram's records (docs/EYE_DIAGRAM.md): bits with Gaussian edges (10-90 % `rise`), timing
// jitter and noise, as ADC codes of one channel; a pattern, or PRBS7.
std::vector<int16_t> eyeSignal(double rate, double fs, double rise, double jitter, double noise, unsigned samples, uint32_t seed,
                               const std::vector<uint8_t> *pattern = nullptr, double shift = 0) {
    std::mt19937 rng(seed);
    std::normal_distribution<double> gauss(0, 1);
    std::vector<uint8_t> bits;
    if (pattern) bits = *pattern;
    else {
        unsigned r = 0x5a;
        for (unsigned i = 0; i < unsigned(samples / fs * rate) + 16; ++i) { const unsigned b = ((r >> 6) ^ (r >> 5)) & 1; r = ((r << 1) | b) & 0x7f; bits.push_back(uint8_t(b)); }
    }
    const double T = 1 / rate, sigma = rise / 2.563, low = -60, high = 60;
    std::vector<double> times, steps;
    for (size_t i = 1; i < bits.size(); ++i)
        if (bits[i] != bits[i - 1]) { times.push_back(i * T + shift + jitter * gauss(rng)); steps.push_back(bits[i] ? high - low : low - high); }
    std::vector<int16_t> codes(samples);
    double base = bits[0] ? high : low;
    size_t settled = 0;
    for (unsigned k = 0; k < samples; ++k) {
        const double t = k / fs;
        while (settled < times.size() && times[settled] < t - 6 * sigma) base += steps[settled++];
        double v = base;
        for (size_t e = settled; e < times.size() && times[e] < t + 6 * sigma; ++e) v += steps[e] * 0.5 * (1 + std::erf((t - times[e]) / (std::sqrt(2.0) * sigma)));
        codes[k] = int16_t(std::clamp(std::lround(v + noise * gauss(rng)), -128L, 127L));
    }
    return codes;
}
struct EyeRecord {
    std::vector<uint16_t> words;
    scope::FrameMetadata metadata;
    const uint16_t *banks[4]{};
    EyeRecord(const std::vector<int16_t> &ch1, const std::vector<int16_t> *ch2, uint32_t fs) : words(ch1.size()) {
        for (size_t i = 0; i < ch1.size(); ++i) words[i] = uint16_t(uint8_t(ch1[i]) | (ch2 ? uint16_t(uint8_t((*ch2)[i])) << 8 : 0));
        metadata.samples = metadata.ring = uint32_t(words.size());
        metadata.samplesPerSecond = {fs, 1};
        metadata.layout = scope::Layout::Linear;
        metadata.timebaseNs = 20000;
        metadata.sequence = 1;
        metadata.triggered = true;
        for (auto &c : metadata.channels) { c.enabled = c.calibrated = true; c.voltsPerCode = .025; c.millivoltsPerDivision = 500; }
        metadata.channels[1].enabled = ch2 != nullptr;
        banks[0] = words.data();
    }
    scope::FrameView view() const { return scope::FrameView(metadata, banks, words.size()); }
};
// The eye diagram through the real Scope view: a record a fold and none for a repaint or a held repaint
// (a Single adds its own); the plot drawn from the eye's palette; the footer's eye pages; Clear and
// another threshold start again, the mask keeps the eye; the bitmap it borrowed is zero again in Y-T;
// the View list ends with it and its page has its rows.
// The FFT's harmonic markers (GitHub #709) as drawn: a tone with H2 to H5 every 3.2 kHz up to 16 kHz, in the full
// FFT and in the split Y-T+FFT with the filters' tags and the cursors' readouts, zoomed and panned.
bool harmonicMarkers(ApplicationView &view, lv_display_t *display, const Theme &theme, scope::FrameMetadata m) {
    constexpr unsigned Samples = 4096;
    static uint16_t tone[Samples], quiet[Samples];
    for (unsigned i = 0; i < Samples; ++i) {
        const double phase = i * 2 * 3.141592653589793 / 32;
        tone[i] = uint8_t(std::lround(80 * std::sin(phase) + 8 * std::sin(2 * phase) + 4 * std::sin(3 * phase) +
                                      2 * std::sin(4 * phase) + std::sin(5 * phase)));
        quiet[i] = i % 7 == 0;
    }
    m.samplesPerSecond = {102400, 1};
    bool ok = true;
    const uint16_t ink = lv_color_to_u16(lv_color_hex(theme.foreground));
    for (const bool split : {false, true}) {
        view.build(theme);
        view.measurement(ApplicationState{});
        view.decoder(split, decoding::View::Split);
        auto &wave = view.waveform();
        const auto &model = wave.model();
        auto options = wave.options();
        options.mode = split ? plot::Mode::SpectrumOverlay : plot::Mode::Spectrum;
        options.spectrum.thd = options.spectrum.fullRate = true;
        options.cursors.time = split;
        // The marked harmonics, by their columns; any other marker fails.
        const auto expect = [&](const char *what, const uint16_t *samples, std::initializer_list<unsigned> harmonics) {
            const uint16_t *banks[] = {samples, nullptr, nullptr, nullptr};
            wave.configure(options);
            plot::ChannelFilters filters;
            filters.channels[0].kind(split ? plot::FilterKind::LowPass : plot::FilterKind::Off);
            wave.filters(filters);
            ++m.sequence;
            view.capture(scope::FrameView(m, banks, Samples), true, 0, DataStatus::Ok);
            if (!std::strcmp(what, "gap")) const_cast<plot::Trace &>(model.storage().fft).columns[int(model.spectrumColumn(192))] = {};
            lv_obj_invalidate(lv_screen_active());
            lv_refr_now(display);
            const auto plot = wave.plotArea();
            const auto inked = [&](int x, int y) { return front[y * 320 + x] == ink; };
            std::string found, wanted;
            for (int x = plot.x1 + 3; x <= plot.x2 - 3; ++x)
                for (int y = plot.y1; y + 2 <= plot.y2; ++y) { // Smoothed: 4 and 2 whole pixels left in its first two rows.
                    bool marker = true;
                    for (int i = -3; i <= 2; ++i) marker &= inked(x + i, y) == (i >= -2 && i <= 1) && inked(x + i, y + 1) == (i == -1 || !i);
                    if (marker) { found += std::to_string(x - plot.x1) + " "; break; }
                }
            for (const unsigned h : harmonics) wanted += std::to_string(int(model.spectrumColumn(64 * h))) + " ";
            if (found != wanted) {
                std::printf("Harmonic markers FAILED: %s, %s, at %sfor %s\n", split ? "Y-T+FFT" : "FFT", what, found.c_str(), wanted.c_str());
                ok = false;
            }
            if (screenshots) bmp(directory + "/harmonics-" + (split ? "ytfft-" : "fft-") + what + ".bmp");
        };
        expect("thd", tone, {2, 3, 4, 5});
        expect("gap", tone, {2, 4, 5});
        expect("noise", quiet, {});
        options.spectrum.distortion = uint8_t(scope::SpectrumDistortion::ThdN);
        m.samplesPerSecond = {204800, 1}; // H4 is at 25.6 kHz, past the band.
        expect("band", tone, {2, 3});
        m.samplesPerSecond = {102400, 1};
        options.zoom = 4;
        options.panPpb = 250000000; // Bins 192 to 448 of 1025.
        expect("zoom", tone, {4, 5});
        options.zoom = 1;
        options.spectrum.thd = false;
        expect("off", tone, {});
    }
    view.decoder(false, decoding::View::Split);
    if (ok) std::puts("FFT harmonic markers: H2 to H5 on the trace, the measured band, zoom and pan, a gap, no reading");
    return ok;
}
bool eyeView(ApplicationView &view, lv_display_t *display, const Theme &theme, const EyeRecord &record) {
    bool ok = true;
    const auto fail = [&](const char *what) { std::printf("Eye FAILED: %s\n", what); ok = false; };
    view.build(theme);
    view.measurement(ApplicationState{});
    auto &widget = view.waveform();
    const auto &model = widget.model();
    auto m = record.metadata;
    const auto capture = [&](uint32_t sequence, bool held) {
        m.sequence = sequence;
        view.capture(scope::FrameView(m, record.banks, record.words.size()), held, 0, DataStatus::Ok);
        return model.eye().records();
    };
    plot::Controls controls;
    controls.options = widget.options();
    controls.adjust(plot::Controls::View, -1);
    char name[32];
    controls.choiceName(plot::Controls::View, controls.choice(plot::Controls::View), name, sizeof name);
    if (controls.options.mode != plot::Mode::Eye || std::strcmp(name, tr(TextId::ControlsEye)) != 0) fail("View does not list Eye last");
    auto options = controls.options;
    widget.configure(options);
    if (capture(1, false) != 1 || capture(1, false) != 1 || capture(2, false) != 2) fail("a record folded no or twice");
    if (capture(2, true) != 2 || capture(3, true) != 3) fail("HOLD folded a repaint or no Single");
    const auto result = model.eyeResult();
    if (result.status != plot::EyeStatus::Locked || std::fabs(result.bitRate - 10e6) > 2e3) fail("the record did not lock at 10 Mb/s");
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(display);
    const auto plot = widget.plotArea();
    const auto planes = model.eye().planes();
    unsigned drawn = 0, palette = 0;
    for (unsigned y = 0; planes.data && y < planes.height; ++y)
        for (unsigned x = 0; x < planes.shown; ++x)
            if (const unsigned level = planes.level(planes.column(x), y)) {
                ++drawn;
                const uint16_t pixel = front[(plot.y1 + int(y)) * 320 + plot.x1 + int(x)];
                for (unsigned l = 1; l < plot::EyeHistory::DataLevels; ++l)
                    if (pixel == plot::WaterfallPalette[10 + (l - 1) * 46 / 14]) { ++palette; break; }
                (void)level;
            }
    if (drawn < 1000 || palette < drawn * 9 / 10) fail("the eye is not drawn from its palette");
    char text[256];
    view.scopeFooter().describe(text, sizeof text);
    if (!std::strstr(text, "H|") || !std::strstr(text, "J|")) fail("the footer does not show the eye's first page");
    view.scopeFooterPage();
    view.scopeFooter().describe(text, sizeof text);
    if (!std::strstr(text, "tr|") || !std::strstr(text, "X|")) fail("the footer's second page does not show the edges");
    auto eye = options.eye();
    eye.mask = plot::EyeMask::Medium;
    options.eye(eye);
    widget.configure(options);
    if (capture(4, false) != 4 || !model.eyeResult().mask || model.eyeResult().maskFailed()) fail("the mask cleared the eye or failed a clean one");
    eye.threshold = 60;
    options.eye(eye);
    widget.configure(options);
    if (capture(5, false) != 1) fail("another threshold kept the old fold");
    widget.clearHistory();
    if (!model.eye().empty() || capture(6, false) != 1) fail("Clear kept the eye");
    // Panning, another FFT window or a Y-T persistence kept in the settings leave what the eye counted.
    options.panPpb = 250000000;
    options.spectrum.window = scope::SpectrumWindow::Blackman;
    options.persistenceMs = plot::InfinitePersistence;
    widget.configure(options);
    if (model.eye().records() != 1) fail("panning, the FFT or the persistence cleared the eye");
    // A Y-T record's traces, still enabled when the view becomes the eye, draw no trail into its counts.
    options.mode = plot::Mode::Time;
    widget.configure(options);
    capture(7, false);
    options.mode = plot::Mode::Eye;
    widget.configure(options);
    if (capture(8, false) != 1 || capture(9, false) != 2 || model.storage().persistence.hasPixels())
        fail("a Y-T trail was drawn into the eye's bitmap");
    // Roll: a snapshot overlapping the one folded last adds nothing; one past its end, or a new Roll
    // history, folds; without a phase only an empty eye takes one.
    const uint32_t points = m.samples;
    m.rolling = true;
    m.triggered = false;
    m.rollPhase = 0;
    if (capture(10, false) != 1) fail("the first Roll snapshot did not start a new eye");
    m.rollPhase = points / 2;
    if (capture(11, false) != 1) fail("an overlapping Roll snapshot was folded again");
    m.rollPhase = points;
    if (capture(12, false) != 2) fail("a Roll snapshot past the last one was not folded");
    m.rollPhase = 0;
    if (capture(13, false) != 3) fail("a new Roll history was not folded");
    m.rollPhase = scope::FrameMetadata::NoRollPhase;
    if (capture(14, false) != 3) fail("a Roll snapshot without a phase was folded into a full eye");
    m = record.metadata;
    options.panPpb = 0;
    options.spectrum.window = plot::Options{}.spectrum.window;
    options.persistenceMs = 0;
    options.mode = plot::Mode::Time;
    widget.configure(options);
    const auto &bitmap = model.storage().persistence;
    if (std::any_of(bitmap.bytes(), bitmap.bytes() + bitmap.byteCount(), [](uint8_t b) { return b != 0; })) fail("Y-T inherited eye bytes");
    controls.options = options;
    controls.open(plot::Controls::EyeClockSource);
    if (controls.group != plot::Controls::Group::Eye || controls.count() != 9 || controls.row(8) != plot::Controls::Clear)
        fail("the eye's page lacks its rows");
    for (unsigned i = 0; i < controls.count(); ++i) {
        char value[48];
        controls.value(controls.row(i), value, sizeof value);
        if (!value[0] && controls.row(i) != plot::Controls::Clear) fail("an eye row has no value");
    }
    if (ok) std::puts("Eye: a fold a record, HOLD, palette, footer pages, mask, clears on its fold, keeps on pan/FFT/persistence, no Y-T trail, Roll once, Y-T clean, its page");
    return ok;
}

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
    if (!filteredClipWindow() || !filteredColumns()) return 1;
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
    // The same record with a current probe at 100 mV/A on CH1 (GitHub #324), the widest sensitivity label.
    auto currentMetadata = metadata;
    currentMetadata.channels[0].probeKind = scope::ProbeKind::Current;
    currentMetadata.channels[0].probeNumerator = 10;
    const scope::FrameView currentFrame(currentMetadata, banks, Samples);
    ScopeRequest currentRequest;
    currentRequest.setProbeKind(0, scope::ProbeKind::Current);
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
    { // #673: 16 MHz at 100 MS/s and 25 ns/div. Only 25 ADC samples fall in this window.
        static uint16_t sine[Samples];
        for (unsigned i = 0; i < Samples; ++i)
            sine[i] = uint8_t(std::lround(80 * std::sin(2 * 3.141592653589793 * i * 16 / 100)));
        const uint16_t *input[] = {sine, nullptr, nullptr, nullptr};
        auto fast = metadata;
        fast.channels[1].enabled = false;
        fast.channels[0].millivoltsPerDivision = 200;
        fast.channels[0].voltsPerCode = .005;
        fast.samplesPerSecond = {100000000, 1};
        fast.timebaseNs = 25;
        fast.triggerIndex = Samples / 2;
        const scope::FrameView record(fast, input, Samples);
        view.build(theme);
        view.measurement(ApplicationState{});
        view.scopeSettings(fast, 0);
        auto options = view.waveform().options();
        options.interpolation = plot::Interpolation::Linear;
        options.lockTrigger = true;
        options.centerHeldTrigger = true;
        const auto &model = view.waveform().model();
        for (auto style : {plot::Style::Vectors, plot::Style::Points, plot::Style::Envelope}) {
            options.style = style;
            if (!view.waveform().configure(options)) return 1;
            view.capture(record, true, 0, DataStatus::Ok);
            lv_refr_now(display);
            const auto &window = model.viewport();
            const auto &trace = model.storage().traces[0];
            unsigned count = 0;
            for (unsigned x = 0; x < window.width; ++x) count += trace.columns[x].first != plot::Missing;
            if (!model.hasFrame() || count != (style == plot::Style::Points ? 25u : window.width)) {
                std::printf("16 MHz trace style %u FAILED: %u occupied columns\n", unsigned(style), count);
                return 1;
            }
            if (style == plot::Style::Points) {
                for (unsigned i = Samples / 2 - 12; i <= Samples / 2 + 12; ++i) {
                    const int x = window.sampleX(i);
                    if (x < 0 || unsigned(x) >= window.width ||
                        trace.columns[x].last != model.axis(0).pixel(int8_t(sine[i]) * 256)) {
                        std::printf("16 MHz Points FAILED at sample %u, x=%d\n", i, x);
                        return 1;
                    }
                }
            }
            if (screenshots) bmp(directory + "/scope-16MHz-" +
                (style == plot::Style::Points ? "points" : style == plot::Style::Vectors ? "vectors" : "envelope") + ".bmp");
        }
    }
    if (!waterfallView(view, display, theme, metadata, banks, Samples)) return 1;
    if (!harmonicMarkers(view, display, theme, metadata)) return 1;
    if (!cursorValues(view, theme)) return 1;
    // The eye diagram's records: NRZ at 10 Mb/s (280 MS/s), SPI with its clock on CH2 (140 MS/s each), UART frames.
    const EyeRecord eyeNrz(eyeSignal(10e6, 280e6, 9e-9, 0.35e-9, 1.5, 65536, 1), nullptr, 280000000);
    const auto spiData = eyeSignal(8e6, 140e6, 12e-9, 0.6e-9, 1.5, 65536, 2);
    std::vector<uint8_t> clockBits(2 * unsigned(65536 / 140e6 * 8e6) + 16);
    for (size_t i = 0; i < clockBits.size(); ++i) clockBits[i] = uint8_t(i & 1 ? 0 : 1);
    const auto spiClock = eyeSignal(16e6, 140e6, 7e-9, 0.1e-9, 1, 65536, 3, &clockBits, -1 / 16e6 - 30e-9);
    const EyeRecord eyeSpi(spiData, &spiClock, 140000000);
    std::vector<uint8_t> uartBits;
    std::mt19937 uartRng(4);
    while (uartBits.size() < 1400) {
        for (unsigned i = 0, idle = 1 + uartRng() % 4; i < idle; ++i) uartBits.push_back(1);
        const unsigned byte = uartRng() & 0xff;
        uartBits.push_back(0);
        for (unsigned b = 0; b < 8; ++b) uartBits.push_back(uint8_t(byte >> b & 1));
        uartBits.push_back(1);
    }
    const EyeRecord eyeUart(eyeSignal(1.015e6, 50e6, 25e-9, 3e-9, 2, 65536, 5, &uartBits), nullptr, 50000000);
    if (!eyeView(view, display, theme, eyeNrz)) return 1;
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
        begin("scope-trigger-holdoff");
        auto held = trigger.settings();
        held.holdoffUs = 1200;
        trigger.begin(held);
        view.properties(trigger, trigger.row(ui::TriggerEditor::Holdoff));
        shot(display);
        // A current probe on CH1: its scale, probe and readouts in amperes, the channel menu's Type and Probe,
        // and the notice of a tool that measures volts.
        fresh();
        begin("scope-current");
        view.measurement(state);
        view.scopeSettings(currentMetadata, 0); // The next capture's, as the device passes it.
        view.capture(currentFrame, false, 0, DataStatus::Ok);
        shot(display);
        begin("scope-channel-current");
        ui::ChannelEditor currentChannel;
        currentChannel.begin(currentRequest, view.waveform().options(), 0);
        view.properties(currentChannel, ui::ChannelEditor::Probe);
        shot(display);
        begin("notice-current-probe");
        view.notify(Tooltip::Unavailable, tr(TextId::MsgNeedsVoltageProbe), lv_tick_get());
        shot(display);
        view.service(lv_tick_get() + 10000);
        fresh();
        view.measurement(state);
        view.scopeSettings(metadata, 0);
        view.capture(frame, false, 0, DataStatus::Ok);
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
        if (options.delayLabel != plot::DelayLabel::Auto || options.panPpb) {
            std::printf("%s FAILED: expected Auto delay at zero pan\n", language.c_str());
            return 1;
        }
        // REL turns the footer to its page of this kind.
        const auto turnTo = [&](ui::FooterPages::Kind kind) {
            const auto &pages = view.scopeFooter().pages();
            for (unsigned i = 0; i < pages.count() && pages.kind() != kind; ++i) view.scopeFooterPage();
        };
        // The FFT page of the footer with its peak level, then, REL turned on, the level cursors' page.
        const auto fftPages = [&](const std::string &name, const char *peak, const char *levels) {
            using Kind = ui::FooterPages::Kind;
            for (const auto kind : {Kind::Spectrum, Kind::Cursors}) {
                begin((kind == Kind::Spectrum ? name : name + "-cursors").c_str());
                turnTo(kind);
                shot(display);
                const char *expected = kind == Kind::Spectrum ? peak : levels;
                char footer[128];
                view.scopeFooter().describe(footer, sizeof footer);
                if (!std::strstr(footer, expected)) {
                    std::printf("%s %s FAILED: expected %s in %s\n", language.c_str(), screen.c_str(), expected, footer);
                    return false;
                }
            }
            return true;
        };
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
            turnTo(ui::FooterPages::Kind::Spectrum);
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
        // dBV and dBu (SpectrumLevel): the scale ends in volts at the tip and the footer's peak level.
        for (const auto scale : {scope::SpectrumScale::Dbv, scope::SpectrumScale::Dbu}) {
            options.mode = plot::Mode::Spectrum;
            options.squareGrid = false;
            options.cursors.voltage = true;
            options.spectrum.scale = scale;
            view.waveform().configure(options);
            view.capture(frame, true, 0, DataStatus::Ok);
            if (!(scale == scope::SpectrumScale::Dbv ? fftPages("scope-fft-dbv", "-11.0dBV", "a|-20.9dBV|b|-60.9dBV|")
                                                     : fftPages("scope-fft-dbu", "-8.7dBu", "a|-18.6dBu|b|-58.6dBu|"))) return 1;
        }
        // THD+N and SINAD over the audio band, in the readout's place, on the dBV scale.
        // Give the sine an explicit second harmonic so the audio band contains
        // a measurable residual even when the fundamental is centered on a bin.
        auto audio = metadata;
        audio.samplesPerSecond = {102400, 1};
        ++audio.sequence;
        static uint16_t audioSamples[Samples];
        for (unsigned i = 0; i < Samples; ++i) {
            const double phase = i * 2 * 3.141592653589793 / 64;
            audioSamples[i] = uint8_t(std::lround(80 * std::sin(phase) + 2 * std::sin(2 * phase)));
        }
        const uint16_t *audioBanks[] = {audioSamples, nullptr, nullptr, nullptr};
        const scope::FrameView audioFrame(audio, audioBanks, Samples);
        options.spectrum.scale = scope::SpectrumScale::Dbv;
        options.spectrum.thd = true;
        for (const auto readout : {scope::SpectrumDistortion::ThdN, scope::SpectrumDistortion::Sinad}) {
            options.spectrum.distortion = uint8_t(readout);
            view.waveform().configure(options);
            view.capture(audioFrame, true, 0, DataStatus::Ok);
            if (!fftPages(readout == scope::SpectrumDistortion::ThdN ? "scope-fft-thdn" : "scope-fft-sinad",
                          "-4.9dBV", "a|-20.9dBV|b|-60.9dBV|")) return 1;
            if (!view.waveform().model().spectrumThd().noiseValid()) {
                std::printf("%s %s FAILED: expected a measured tone\n", language.c_str(), screen.c_str());
                return 1;
            }
        }
        options.spectrum.thd = false;
        options.spectrum.distortion = 0;
        options.spectrum.scale = scope::SpectrumScale::Dbfs;
        options.mode = plot::Mode::SpectrumOverlay;
        options.squareGrid = true;
        options.cursors.voltage = false;
        // Always on retains D 0 alongside GEN, even on the narrower split plot.
        begin("scope-ytfft-gen-decoder");
        view.decoder(true, decoding::View::Split);
        options.delayLabel = plot::DelayLabel::Always;
        options.spectrum.window = scope::SpectrumWindow::Blackman;
        view.waveform().configure(options);
        view.capture(frame, true, 0, DataStatus::Ok);
        view.scopeGenerator(fftOutput, true);
        shot(display);
        char splitNote[96];
        const char *shapeName = tr(TextId::ShapePositiveSine);
        constexpr auto prefix = "D 0  ";
        const int room = view.waveform().noteRoom() - ui::Elements::textWidth(prefix, 12);
        i18n::format<TextId::GeneratorNoteHalved>(splitNote, sizeof splitNote, shapeName, "1kHz");
        if (ui::Elements::textWidth(splitNote, 12) > room)
            i18n::format<TextId::GeneratorNoteShape>(splitNote, sizeof splitNote, shapeName, "1kHz");
        if (ui::Elements::textWidth(splitNote, 12) > room)
            i18n::format<TextId::GeneratorNote>(splitNote, sizeof splitNote, "1kHz");
        const auto expectedSplit = std::string(prefix) + splitNote;
        if (!spectrumNote(view, expectedSplit.c_str()) || view.waveform().model().viewport().width != 181) {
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
        // The eye diagram: NRZ with the recovered clock and a mask; SPI clocked by CH2; UART frames against
        // the rate set; a clock mode without its clock; its Display page.
        const auto eyeShot = [&](const char *screen, const EyeRecord &record, plot::EyeOptions eye, unsigned records) {
            fresh();
            begin(screen);
            view.measurement(state);
            auto shown = view.waveform().options();
            shown.mode = plot::Mode::Eye;
            shown.eye(eye);
            shown.channels[1].positionPermille = eye.clocked() ? 160 : 500; // The clock's trace under the data's eye.
            view.waveform().configure(shown);
            auto m = record.metadata;
            for (unsigned i = 0; i < records; ++i, ++m.sequence)
                view.capture(scope::FrameView(m, record.banks, record.words.size()), false, 0, DataStatus::Ok);
            while (view.scopeFooter().pages().page() != 0) view.scopeFooterPage(); // The eye's first page.
            shot(display);
        };
        plot::EyeOptions eyeOptions;
        eyeOptions.mask = plot::EyeMask::Medium;
        eyeShot("scope-eye", eyeNrz, eyeOptions, 6);
        eyeOptions = {};
        eyeOptions.clock = plot::EyeClock::Rising;
        eyeShot("scope-eye-clock", eyeSpi, eyeOptions, 4);
        eyeOptions = {};
        eyeOptions.clock = plot::EyeClock::Uart;
        eyeOptions.bitRate = 1000000;
        eyeShot("scope-eye-uart", eyeUart, eyeOptions, 4);
        begin("scope-eye-overlay");
        view.waveform().note("GEN Square 10kHz", 0xff9900);
        view.waveform().counter("10.00kHz", 0x00ffff);
        shot(display);
        view.waveform().note("", 0);
        view.waveform().counter("", 0);
        view.scopeFooterPage(); // The edges, the crossing and the line's rate against the one set.
        begin("scope-eye-uart-page2");
        shot(display);
        eyeOptions = {};
        eyeOptions.clock = plot::EyeClock::Falling;
        eyeShot("scope-eye-no-clock", eyeNrz, eyeOptions, 1);
        {
            plot::Controls eyeControls;
            eyeControls.options = view.waveform().options();
            eyeControls.open(plot::Controls::EyeClockSource);
            panel("display-eye", ui::DisplayProperties(eyeControls));
        }
        // Advanced MATH (docs/SCOPE_MATH.md): a noisy 1 kHz sine on CH1 cleaned by the low-pass; CH1 x CH2;
        // units on the scale card, unavailable filters, and operation-specific rows.
        {
            static std::vector<uint16_t> noisy(Samples);
            std::mt19937 rng(11);
            std::normal_distribution<double> noise(0, 9);
            for (unsigned i = 0; i < Samples; ++i) {
                const double t = i / 1e6;
                const int a = int(std::lround(std::clamp(45 * std::sin(2 * 3.14159265358979 * 1000 * t) + noise(rng), -128.0, 127.0)));
                const int b = int(std::lround(std::clamp(30 * std::sin(2 * 3.14159265358979 * 2000 * t), -128.0, 127.0)));
                noisy[i] = uint16_t(uint8_t(int8_t(a)) | uint16_t(uint8_t(int8_t(b))) << 8);
            }
            auto m = metadata;
            m.samplesPerSecond = {1000000, 1};
            m.layout = scope::Layout::Linear;
            const uint16_t *lane[4] = {noisy.data()};
            const auto mathShot = [&](const char *screen, plot::Math op, unsigned cutoff) {
                fresh();
                begin(screen);
                view.measurement(state);
                auto shown = view.waveform().options();
                shown.mode = plot::Mode::Time;
                shown.math = op;
                shown.mathInput = 0;
                shown.mathCutoff(cutoff);
                view.waveform().configure(shown);
                view.scopeContext(0, plot::Focus::Scale, false, true);
                view.capture(scope::FrameView(m, lane, Samples), true, 0, DataStatus::Ok);
                shot(display);
            };
            mathShot("scope-math-lowpass", plot::Math::LowPass, 7);
            mathShot("scope-math-multiply", plot::Math::Multiply, 7);
            mathShot("scope-math-integral", plot::Math::Integral, 7);
            mathShot("scope-math-derivative", plot::Math::Derivative, 7);
            mathShot("scope-math-notch-short", plot::Math::Notch50, 7);
            view.waveform().held(true);
            begin("scope-math-notch-gen");
            view.scopeGenerator(fftOutput, true);
            shot(display);
            if (!*view.waveform().note() || view.waveform().model().mathIssue() != plot::MathIssue::Period) return 1;
            view.waveform().held(false);
            mathShot("scope-math-cutoff", plot::Math::HighPass, plot::MathFilter::CutoffCount - 1);
            view.scopeContext(0, plot::Focus::Scale);
            plot::Controls mathControls;
            mathControls.options = view.waveform().options();
            mathControls.options.math = plot::Math::LowPass;
            mathControls.open(plot::Controls::MathTrace);
            if (mathControls.count() != 4 || mathControls.row(1) != plot::Controls::MathInput ||
                mathControls.row(2) != plot::Controls::MathCutoff || mathControls.row(3) != plot::Controls::MathCoupling) return 1;
            panel("display-math-lowpass", ui::DisplayProperties(mathControls));
            mathControls.options.math = plot::Math::Average;
            if (mathControls.count() != 4 || mathControls.row(2) != plot::Controls::MathPoints) return 1;
            panel("display-math-average", ui::DisplayProperties(mathControls));
            mathControls.options.math = plot::Math::Integral;
            if (mathControls.count() != 3 || mathControls.row(1) != plot::Controls::MathInput) return 1;
            mathControls.options.math = plot::Math::Multiply;
            if (mathControls.count() != 2 || mathControls.row(1) != plot::Controls::MathCoupling) return 1;
            // Channel > Filter: CH1's own low-pass over the same record and its tag, a cutoff it cannot take,
            // the Channel menu's Filter and Cutoff rows and the cutoff keypad.
            const auto filterShot = [&](const char *screen, plot::FilterKind kind, double hz) {
                fresh();
                begin(screen);
                view.measurement(state);
                auto shown = view.waveform().options();
                shown.mode = plot::Mode::Time;
                shown.math = plot::Math::Off;
                view.waveform().configure(shown);
                plot::ChannelFilters filters;
                filters.channels[0].kind(kind);
                filters.channels[0].cutoffHz(hz);
                view.waveform().filters(filters);
                view.scopeContext(0, plot::Focus::Scale, false, true);
                view.capture(scope::FrameView(m, lane, Samples), true, 0, DataStatus::Ok);
                shot(display);
            };
            filterShot("scope-channel-filter", plot::FilterKind::LowPass, 5000);
            if (!view.waveform().model().filters().channels[0].on() || view.waveform().model().filterIssue(0) != plot::MathIssue::None) return 1;
            filterShot("scope-channel-filter-cutoff", plot::FilterKind::HighPass, 2e6);
            if (view.waveform().model().filterIssue(0) != plot::MathIssue::Cutoff) return 1;
            plot::Controls filterControls;
            filterControls.filters = view.waveform().filters();
            const ui::DisplayProperties displayList(filterControls);
            const unsigned detailsRow = unsigned(ui::DisplayProperties::Entry::FilterDetails);
            if (displayList.row(detailsRow) != plot::Controls::FilterDetails || displayList.option(detailsRow) != 1) return 1;
            filterControls.adjust(plot::Controls::FilterDetails, 1, true);
            if (filterControls.filters.details() || !filterControls.filters.sameFiltering(view.waveform().filters())) return 1;
            begin("scope-channel-filter-no-details"); // Show filter details off: the refusal keeps its reason.
            view.waveform().filters(filterControls.filters);
            shot(display);
            if (!channelFilterTags(view, display, scope::FrameView(m, lane, Samples))) return 1;
            panel("display-filter-details", displayList);
            view.waveform().filters({});
            ui::ChannelEditor channelEditor;
            channelEditor.begin(ScopeRequest{}, view.waveform().options(), 0);
            plot::ChannelFilters lowPass;
            lowPass.channels[0].kind(plot::FilterKind::LowPass);
            lowPass.channels[0].cutoffHz(12500);
            channelEditor.filters(lowPass);
            const ui::ChannelMenu channelMenu(channelEditor, ui::ChannelMenu::Page::Root);
            if (channelMenu.count() != 12 || channelMenu.map(8) != ui::ChannelEditor::Filter || channelMenu.map(9) != ui::ChannelEditor::Cutoff) return 1;
            panel("channel-filter", channelMenu);
            for (const unsigned row : {8U, 9U}) { // Selected, each says over the rows what the filter reaches.
                ui::PropertyNavigator onFilter;
                onFilter.reset(row);
                const ui::ChannelMenu selected(channelEditor, ui::ChannelMenu::Page::Root, &onFilter);
                if (selected.notice() != tr(TextId::ChannelFilterHint)) return 1;
                begin(row == 8 ? "channel-filter-hint" : "channel-filter-hint-cutoff");
                view.properties(selected, onFilter);
                shot(display);
            }
            channelEditor.filters({});
            if (channelMenu.count() != 11 || channelMenu.map(9) != ui::ChannelMenu::TracePage) return 1;
            ui::CutoffKeypad keypad;
            keypad.begin(12500);
            begin("channel-filter-keypad");
            char keypadTitle[64];
            i18n::format<TextId::ChannelFilterCutoffTitle>(keypadTitle, sizeof keypadTitle, i18n::Integer(1));
            view.cutoffKeypad(keypadTitle, keypad);
            shot(display);
        }
        // Settings > Display > Appearance > Theme: Built-in, a theme pack's folders (one in force, one not a
        // theme), a theme file of its own, then Reload theme JSON.
        {
            static ThemeCatalog themes; // Off the stack.
            themes.clear();
            const auto add = [&](const char *name, bool folder, bool valid) {
                ThemeCatalog::Entry entry;
                std::snprintf(entry.name, sizeof entry.name, "%s", name);
                entry.folder = folder; entry.valid = valid;
                themes.add(entry);
            };
            add("16_Tokyo_Night", true, true);
            add("07_Solarized_dark", true, true);
            add("Broken.json", false, false);
            add("12_Nord", true, true);
            add("My_theme_1", true, true);
            if (themes.count() != 5 || std::strcmp(themes.entry(0).name, "07_Solarized_dark")) return 1;
            const ui::ThemeList list(themes, ui::ThemeList::First + 1); // Nord in force.
            if (list.count() != 7 || list.reloadRow() != 6 || !list.theme(5) || list.theme(6)) return 1;
            panel("themes", list);
            // Save colors as new theme under Reset all in Scope colors.
            const ui::ScopeAppearanceProperties scopeColors(Theme::builtin());
            if (scopeColors.at(scopeColors.count() - 1) != ui::ScopeAppearanceProperties::SaveTheme) return 1;
            panel("scope-colors", scopeColors);
            begin("themes-loading"); // Opening: the themes read under a gauge.
            view.themesLoading(tr(TextId::PageTheme), 12, 34);
            shot(display);
        }
        // Waveform clone: one period of the eye's UART record made a waveform (its preview, points and rate),
        // and a part that is refused (no whole period at this span).
        {
            fresh();
            view.measurement(state);
            static ui::CloneDraft clone; // 2 KiB of codes: off the stack.
            clone = ui::CloneDraft{};
            clone.request.first = 0; clone.request.last = 4000;
            clone.request.maximumPoints = generator::ArbitraryLimits::MaximumPoints;
            clone.request.minimumPoints = generator::ArbitraryLimits::MinimumPoints;
            clone.request.maximumRate = generator::ArbitraryLimits::maximumSamplesPerSecond();
            clone.result = scope::WaveformClone::make(scope::FrameView(metadata, banks, Samples), clone.request, clone.codes);
            clone.preview.shape = generator::Shape::Arbitrary;
            clone.preview.arbitrarySamplesPerSecond = clone.result.rate;
            ++clone.revision;
            clone.cursors = true;
            panel("waveform-clone", ui::WaveformCloneProperties(&clone));
            clone.request.last = 20;
            clone.result = scope::WaveformClone::make(scope::FrameView(metadata, banks, Samples), clone.request, clone.codes);
            ++clone.revision;
            panel("waveform-clone-no-period", ui::WaveformCloneProperties(&clone));
        }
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
        auto cjtagPanel = swdPanel;
        cjtagPanel.protocol = decoding::Protocol::Cjtag;
        panel("decoder-cjtag", ui::DecoderProperties(cjtagPanel));
        panel("decoder-cjtag-options", ui::DecoderProperties(cjtagPanel, DecoderPage::Protocol));
        panel("decoder-cjtag-thresholds", ui::DecoderProperties(cjtagPanel, DecoderPage::Thresholds));
        auto i3cPanel = uartPanel;
        i3cPanel.protocol = decoding::Protocol::I3c;
        i3cPanel.i2c.sdaChannel = 1;
        panel("decoder-i3c", ui::DecoderProperties(i3cPanel));
        panel("decoder-i3c-options", ui::DecoderProperties(i3cPanel, DecoderPage::Protocol));
        panel("decoder-i3c-thresholds", ui::DecoderProperties(i3cPanel, DecoderPage::Thresholds));
        auto midiPanel = uartPanel;
        midiPanel.protocol = decoding::Protocol::Midi;
        panel("decoder-midi", ui::DecoderProperties(midiPanel));
        panel("decoder-midi-options", ui::DecoderProperties(midiPanel, DecoderPage::Protocol));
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
        { // MIDI in the Table: a synthetic 31250 Bd line at 1 MS/s decoded by MidiDecoder.
            std::vector<uint8_t> line(640, 1);
            const auto put = [&](uint8_t v) {
                line.insert(line.end(), 32, 0);
                for (unsigned b = 0; b < 8; ++b) line.insert(line.end(), 32, uint8_t(v >> b & 1));
                line.insert(line.end(), 32 + 64, 1);
            };
            for (uint8_t v : {0xB0, 7, 100, 0xC0, 5, 0x90, 60, 100, 0xF8, 64, 90, 67, 80, 0xE0, 0, 0x48,
                              0x80, 60, 64, 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7, 0xFA})
                put(uint8_t(v));
            line.insert(line.end(), 640, 1);
            auto midiSets = std::make_unique<decoding::ResultSets>();
            auto &set = midiSets->building();
            set.reset({}, 1, decoding::Protocol::Midi);
            set.samplesPerSecond = {1000000, 1}; set.samples = set.processed = uint32_t(line.size());
            set.status = decoding::DecodeStatus::Done;
            decoding::protocols::MidiDecoder midi;
            midi.configure({}, set.samplesPerSecond);
            midi.start(set, 1);
            std::vector<decoding::Transition> edges;
            for (uint32_t i = 1; i < line.size(); ++i) if (line[i] != line[i - 1]) edges.push_back({i, line[i], 0});
            midi.feed(edges.data(), unsigned(edges.size()), set);
            midi.finish(uint32_t(line.size()), set);
            midiSets->publish();
            fresh();
            begin("decoder-midi-table");
            view.measurement(state);
            view.decoder(true, decoding::View::Table);
            ui::DecodeTable::Content midiTable;
            midiTable.set = midiSets->published(); midiTable.sets = midiSets.get(); midiTable.revision = midiSets->revision();
            midiTable.selected = 2;
            char status[24];
            std::snprintf(status, sizeof status, "DONE %u ev", midiTable.set->count());
            view.decoderResults(midiTable, status, nullptr);
            shot(display);
            view.decoder(false, decoding::View::Table);
        }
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
        // The gas-discharge digits (GitHub #732): the Nixie's indicator takes the minus's place, so the
        // digits do not move with it, and the screens below get the plain digits back.
        for (const unsigned face : {unsigned(ui::MeterStyles::Panaplex), unsigned(ui::MeterStyles::Nixie)}) {
            struct { const char *name; dmm::Kind kind; Quantity quantity; const char *unit; double si; const char *text, *shown; } readings[] = {
                {"minus", dmm::Kind::Dc, Quantity::Voltage, "V", -12.345, "-12.345", "-12.345"},
                {"plus", dmm::Kind::Dc, Quantity::Voltage, "V", 12.345, "12.345", "+12.345"},
                {"ac", dmm::Kind::Ac, Quantity::Voltage, "V", 23.047, "23.047", "~23.047"},
                {"ohm", dmm::Kind::Resistance, Quantity::Resistance, "kOhm", 15670, "15.670", "15.670"}};
            const bool nixie = face == ui::MeterStyles::Nixie;
            auto *label = view.element(ElementId::Reading);
            for (const bool full : {false, true}) {
                int left = -1;
                for (const auto &r : readings) {
                    dmm::Result tube;
                    tube.kind = r.kind; tube.range = dmm::RangeMode::Auto; tube.primary = {r.si, r.quantity, DataStatus::Ok};
                    std::strcpy(tube.mainText, r.text); tube.rawMagnitude = 12345; tube.decimals = 3; std::strcpy(tube.unit, r.unit);
                    ui::MeterContext context{&statistics};
                    context.face = face; context.showStatistics = context.showBar = full; context.largeReading = !full;
                    begin((std::string("dmm-") + (nixie ? "nixie-" : "panaplex-") + r.name + (full ? "-full" : "")).c_str());
                    view.multimeter(tube, false, DataStatus::Ok, context);
                    shot(display);
                    lv_area_t area;
                    lv_obj_get_coords(label, &area);
                    const auto *font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
                    if (left < 0) left = area.x1;
                    if (std::strcmp(lv_label_get_text(label), nixie ? r.shown : r.text) || area.x1 != left || !ui::TubeDigits::glows(font)) {
                        std::printf("%s %s FAILED: shows \"%s\" from x %d (expected %d)\n", language.c_str(), screen.c_str(), lv_label_get_text(label), int(area.x1), left);
                        ++failed;
                    }
                }
            }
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
        {   // The dBm reference (GitHub #747): the widest reading and the user's widest ohms beside the frequency.
            auto quiet = mains;
            quiet.primary = {0.0001, Quantity::Voltage, DataStatus::Ok};
            std::strcpy(quiet.unit, "mV"); std::strcpy(quiet.mainText, "0.100"); quiet.rawMagnitude = 100; quiet.decimals = 3;
            quiet.secondary = {999.99, Quantity::Frequency, DataStatus::Ok};
            std::strcpy(quiet.secondaryText, "999.99Hz");
            ui::MeterContext context;
            context.dbmOhms = dmm::DbmReference::Maximum;
            begin("dmm-dbm-reference");
            view.multimeter(quiet, false, DataStatus::Ok, context);
            shot(display);
            context.display = 3;
            begin("dmm-dbm-reference-analog");
            view.multimeter(quiet, false, DataStatus::Ok, context);
            shot(display);
        }
        {   // A current clamp on the V jack (GitHub #741): amperes on the voltage function, the clamp named by the jacks.
            using Clamp = dmm::CurrentClamp;
            auto clamp = result;
            clamp.kind = dmm::Kind::Dc;
            clamp.primary = {12.345, Quantity::Current, DataStatus::Ok};
            std::strcpy(clamp.unit, "A"); std::strcpy(clamp.mainText, "12.345"); clamp.rawMagnitude = 12345; clamp.decimals = 3;
            clamp.clamp = {Clamp::MillivoltsPerAmpere100, uint8_t(dmm::Function::VoltageDc), 0};
            dmm::Statistics amperes;
            for (const double si : {11.902, 12.345, 12.871}) amperes.push({si, Quantity::Current, DataStatus::Ok});
            ui::MeterContext context;
            context.statistics = &amperes;
            begin("dmm-current-clamp");
            view.multimeter(clamp, false, DataStatus::Ok, context);
            shot(display);
            // The longest line: VFC or RMS, the clamp and the jacks, beside a manual range.
            clamp.kind = dmm::Kind::Ac; clamp.trueRms = true; clamp.range = dmm::RangeMode::Manual;
            clamp.vfc = dmm::Functions::VfcModel;
            clamp.clamp.function = uint8_t(dmm::Function::VoltageAc);
            clamp.secondary = {50, Quantity::Frequency, DataStatus::Ok};
            std::strcpy(clamp.secondaryText, "50.00Hz");
            begin("dmm-current-clamp-ac");
            view.multimeter(clamp, false, DataStatus::Ok, context);
            shot(display);
            context.display = 3;
            begin("dmm-current-clamp-analog");
            view.multimeter(clamp, false, DataStatus::Ok, context);
            shot(display);
        }
        {   // QC check: PASS, FAIL and "no limits", with the statistics shown and off.
            auto part = result;
            part.kind = dmm::Kind::Resistance;
            part.primary = {1012, Quantity::Resistance, DataStatus::Ok};
            std::strcpy(part.unit, "Ohm"); std::strcpy(part.mainText, "1.012"); part.rawMagnitude = 1012; part.decimals = 3;
            ui::MeterContext qc;
            qc.statistics = &statistics;
            qc.qcActive = true;
            qc.qcVerdict = dmm::QcVerdict::Pass;
            qc.qcLimits = "950.0 \xCE\xA9 .. 1.050 k\xCE\xA9";
            char counts[64];
            std::snprintf(counts, sizeof counts, "%s 12  %s 3", tr(TextId::QcPass), tr(TextId::QcFail));
            qc.qcCounts = counts;
            qc.qcTag = "QC \xC2\xB1" "5%"; // The pill after LIVE.
            begin("dmm-qc-pass");
            view.multimeter(part, false, DataStatus::Ok, qc);
            shot(display);
            {   // Statistics > Cpk on DMM: Cpk after the counts, in the band's width past the verdict.
                char cpk[80];
                std::snprintf(cpk, sizeof cpk, "%s 1234  %s 56  Cpk 1.42", tr(TextId::QcPass), tr(TextId::QcFail));
                ui::MeterContext withCpk = qc;
                withCpk.qcCounts = cpk;
                begin("dmm-qc-cpk");
                view.multimeter(part, false, DataStatus::Ok, withCpk);
                shot(display);
            }
            {   // QC check > Statistics: 1 kOhm +-5 % parts, off-centre, a few beyond the limits; then too few parts, none.
                static dmm::QcStatistics parts; // Off the stack.
                parts.reset(950, 1050);
                for (int i = 0; i < 120; ++i) {
                    const double v = 1012 + 9 * std::sin(i * 1.7) + 4 * std::cos(i * 0.3) + (i % 40 == 0 ? 45 : 0);
                    parts.add(v, v >= 950 && v <= 1050);
                }
                const auto summary = parts.summary(50);
                if (summary.count != 50 || !summary.capable) return 1;
                char source[48];
                i18n::format<TextId::QcLastParts>(source, sizeof source, i18n::Integer(50));
                begin("qc-statistics");
                view.qcStatistics(ui::QcStatisticsView::make(summary, dmm::Function::Resistance, false, tr(TextId::QcStatistics), source, true));
                ui::SoftKeys statsKeys; // As ApplicationController::qcStatisticsSoftKeys(): F1 the parts, F2 Cpk on DMM, F4 Back.
                statsKeys.keys[0] = {TextId::QcParts, "50", true};
                char cp[12], cpk[12];
                std::snprintf(cp, sizeof cp, "%s", ui::QcStatisticsView::make(summary, dmm::Function::Resistance, false, "", "", true).cp);
                std::snprintf(cpk, sizeof cpk, "%s", ui::QcStatisticsView::make(summary, dmm::Function::Resistance, false, "", "", true).cpk);
                const auto grade = [](dmm::QcStatistics::Capability c) { // As qcStatisticsSoftKeys().
                    using C = dmm::QcStatistics::Capability;
                    return c == C::Capable ? 0x15803du : c == C::Marginal ? 0xa16207u : c == C::Poor ? 0xb91c1cu : ui::SoftKey::NoFill;
                };
                statsKeys.keys[1] = {"Cp", cp, false, ui::SoftSign::None, grade(summary.cpCapability())};
                statsKeys.keys[2] = {"Cpk", cpk, false, ui::SoftSign::None, grade(summary.capability())};
                statsKeys.keys[3] = {TextId::Back, "", true};
                view.softKeys(&statsKeys);
                shot(display);
                view.softKeys(nullptr);
                dmm::QcStatistics few;
                few.reset(4.5e-9, 4.9e-9);
                for (double v : {4.62e-9, 4.71e-9, 4.68e-9, 4.95e-9}) few.add(v, v <= 4.9e-9);
                begin("qc-statistics-few");
                view.qcStatistics(ui::QcStatisticsView::make(few.summary(), dmm::Function::Capacitance, false, "Statistics: QC00012.CSV",
                                                              tr(TextId::QcAllParts), false));
                ui::SoftKeys logKeys; // A saved log's page: F1 the parts, F4 Back (the arrows: the next log).
                logKeys.keys[0] = {TextId::QcParts, TextId::MsgAll, true};
                logKeys.keys[1] = {"Cp", "0.46", false, ui::SoftSign::None, 0xb91c1c};
                logKeys.keys[2] = {"Cpk", "0.37", false, ui::SoftSign::None, 0xb91c1c};
                logKeys.keys[3] = {TextId::Back, "", true};
                view.softKeys(&logKeys);
                shot(display);
                view.softKeys(nullptr);
                begin("qc-statistics-none");
                view.qcStatistics(ui::QcStatisticsView::make(dmm::QcStatistics::Summary{}, dmm::Function::Resistance, false,
                                                              tr(TextId::QcStatistics), tr(TextId::QcAllParts), true));
                shot(display);
                {   // A 5 V supply +-2 %: readings, not parts; a spread wider than the tolerance (the longest verdicts scroll).
                    dmm::QcStatistics supply;
                    supply.reset(4.9, 5.1);
                    for (int i = 0; i < 40; ++i) { const double v = 5.03 + 0.06 * std::sin(i * 2.3); supply.add(v, v >= 4.9 && v <= 5.1); }
                    const auto volts = supply.summary();
                    if (volts.verdict() != dmm::QcStatistics::Verdict::Wide) return 1;
                    char all[48];
                    std::snprintf(all, sizeof all, "%s", tr(TextId::QcAllReadings));
                    const auto page = ui::QcStatisticsView::make(volts, dmm::Function::VoltageDc, false, tr(TextId::QcStatistics), all, true);
                    if (!page.comment || std::strcmp(page.comment, tr(TextId::QcVerdictWideReadings))) return 1;
                    begin("qc-statistics-readings");
                    view.qcStatistics(page);
                    ui::SoftKeys voltKeys;
                    voltKeys.keys[0] = {TextId::QcReadings, TextId::MsgAll, true};
                    voltKeys.keys[1] = {"Cp", page.cp, false, ui::SoftSign::None, 0xb91c1c};
                    voltKeys.keys[2] = {"Cpk", page.cpk, false, ui::SoftSign::None, 0xb91c1c};
                    voltKeys.keys[3] = {TextId::Back, "", true};
                    view.softKeys(&voltKeys);
                    shot(display);
                    view.softKeys(nullptr);
                }
                dmm::QcSettings on;
                on.enabled = true; on.function = dmm::Function::Resistance; on.nominal = 1000; on.nominalSet = true;
                dmm::QcSettings off = on;
                off.enabled = false;
                if (!qcRows(on) || !qcRows(off)) return 1;
                const ui::MeterQcProperties menu(on), offMenu(off);
                panel("qc-menu-statistics", menu);
                panel("qc-menu-off", offMenu);
                fresh();
                view.measurement(state); // The menus closed: the band again.
            }
            begin("dmm-qc-fail");
            qc.qcVerdict = dmm::QcVerdict::Fail;
            view.multimeter(part, false, DataStatus::Ok, qc);
            shot(display);
            begin("dmm-qc-direction");
            qc.qcLabel = tr(TextId::LevelHigh);
            view.multimeter(part, false, DataStatus::Ok, qc);
            shot(display);
            qc.qcLabel = nullptr;
            begin("dmm-qc-nolimits");
            qc.qcVerdict = dmm::QcVerdict::None;
            qc.qcLimits = tr(TextId::QcNoLimits);
            view.multimeter(part, false, DataStatus::Ok, qc);
            shot(display);
            begin("dmm-qc-nostats");
            qc.showStatistics = false;
            qc.qcVerdict = dmm::QcVerdict::Pass;
            qc.qcLimits = "950.0 \xCE\xA9 .. 1.050 k\xCE\xA9";
            view.multimeter(part, false, DataStatus::Ok, qc);
            shot(display);
            {   // The bar off (DMM appearance): the band keeps the bar's place, over the buttons' row never.
                ui::MeterContext noBar = qc;
                noBar.showStatistics = true;
                noBar.showBar = false;
                noBar.qcVerdict = dmm::QcVerdict::Fail;
                noBar.qcLabel = tr(TextId::LevelHigh);
                begin("dmm-qc-nobar");
                view.multimeter(part, false, DataStatus::Ok, noBar);
                shot(display);
                noBar.showStatistics = false;
                begin("dmm-qc-nobar-nostats");
                view.multimeter(part, false, DataStatus::Ok, noBar);
                shot(display);
            }
            {   // The trend view: no band, the pill after LIVE.
                ui::MeterContext trend = qc;
                trend.display = 2;
                trend.qcVerdict = dmm::QcVerdict::Fail;
                begin("dmm-qc-trend");
                view.multimeter(part, false, DataStatus::Ok, trend);
                shot(display);
            }
            {   // The analog dial: the pill after LIVE (or HOLD) says the check is on and its method, in the verdict's colours.
                ui::MeterContext analog{&statistics, nullptr, nullptr, 3, true, 0, 0};
                analog.qcActive = true;
                analog.qcVerdict = dmm::QcVerdict::Pass;
                analog.qcTag = "QC \xC2\xB1" "5%";
                begin("dmm-qc-analog-pass");
                view.multimeter(part, false, DataStatus::Ok, analog);
                shot(display);
                analog.qcVerdict = dmm::QcVerdict::Fail;
                analog.qcTag = tr(TextId::QcLow) ? "QC Min-Max" : "";
                begin("dmm-qc-analog-fail");
                view.multimeter(part, false, DataStatus::Ok, analog);
                shot(display);
                analog.qcVerdict = dmm::QcVerdict::None;
                begin("dmm-qc-analog-hold");
                view.multimeter(part, true, DataStatus::Ok, analog);
                shot(display);
            }
            dmm::QcSettings settings;
            settings.enabled = true;
            settings.function = dmm::Function::Resistance;
            settings.nominal = 1000; settings.nominalSet = true;
            ui::MeterQcProperties editor(settings);
            editor.counts(12, 3);
            ui::PropertyNavigator navigator;
            begin("dmm-qc-menu");
            view.properties(editor, navigator);
            shot(display);
            { // The cursor on Nominal: the hint how to take it from the probes.
                ui::PropertyNavigator onNominal;
                onNominal.reset(editor.index(ui::MeterQcProperties::Row::Nominal));
                editor.focus(onNominal.row());
                begin("dmm-qc-hint");
                view.properties(editor, onNominal);
                shot(display);
                editor.focus(0);
            }
            if (board::Current::Features.diodeTones) { // No Wireless Module buzzer: said beside the Beep switch, which still works.
                using Row = ui::MeterQcProperties::Row;
                ui::MeterQcProperties silent(settings);
                silent.tonesSilent(true);
                const unsigned beep = silent.index(Row::Beep);
                const auto expected = std::string(tr(TextId::QcBeep)) + ": " + tr(TextId::MeterTonesNoModule);
                begin("dmm-qc-beep-silent");
                view.properties(silent, beep);
                shot(display);
                auto *name = findLabel(view.menu(), expected.c_str());
                const bool said = name && visible(name) && silent.kind(beep) == ui::PropertyKind::Toggle;
                if (!said || !silent.choose(beep, 0) || silent.settings().beep || silent.nameId(beep) != TextId::QcBeep ||
                    !silent.choose(beep, 1) || !silent.settings().beep) {
                    std::printf("%s %s FAILED: expected a working switch named %s\n", language.c_str(), screen.c_str(), expected.c_str());
                    return 1;
                }
            }
            ui::MeterQcProperties live(settings);
            live.counts(12, 3).capture(ui::MeterQcProperties::Row::Nominal, true, 1003.5);
            begin("dmm-qc-capture");
            view.properties(live, navigator);
            shot(display);
            settings.mode = dmm::QcMode::Limits;
            settings.low = 900; settings.lowSet = true;
            ui::MeterQcProperties limits(settings);
            begin("dmm-qc-menu-limits");
            view.properties(limits, navigator);
            shot(display);
            settings.enabled = false;
            ui::MeterQcProperties off(settings);
            begin("dmm-qc-menu-off"); // Its last page: the first is the same with the check on.
            view.properties(off, off.index(ui::MeterQcProperties::Row::Files));
            shot(display);
            begin("dmm-qc-files");
            ui::ImageList list;
            static const char *names[] = {"QC00007.CSV", "QC00006.CSV", "QC00004.CSV"};
            static const char *none[] = {"", "", ""};
            for (unsigned i = 0; i < 3; ++i) { list.names[i] = names[i]; list.values[i] = none[i]; }
            list.visible = 3; list.total = 3; list.location = "/openosc/LOGS";
            view.sessions(list, tr(TextId::QcFilesTitle));
            shot(display);
            begin("dmm-qc-log");
            static const char *checks[] = {"#0 \xC2\xB1" "5.0%", "#1 PASS", "#2 FAIL", "#3 PASS"}; // Line 0: the parameters.
            static const char *values[] = {"950.0 \xCE\xA9..1.050 k\xCE\xA9", "1.003 k\xCE\xA9", "1.113 k\xCE\xA9", "998.0 \xCE\xA9"};
            for (unsigned i = 0; i < 4; ++i) { list.names[i] = checks[i]; list.values[i] = values[i]; }
            list.visible = 4; list.total = 14; list.first = 0; list.selected = 1; list.location = "";
            view.sessions(list, "QC00007.CSV");
            shot(display);
            view.measurement(state); // The list closed: the DMM again.
        }
        begin("dmm-high-voltage-analog"); // The default: the sign only.
        if (view.overlayActive()) { // It would stand in for this and the DMM screens after it (GitHub #750).
            std::printf("%s %s FAILED: a menu is still open over the DMM\n", language.c_str(), screen.c_str());
            return 1;
        }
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
        {
            ui::RecorderView recorder;
            recorder.create(theme);
            ui::RecorderFrame f;
            f.status = dmm::LogStatus::Ok;
            f.low = f.high = 3.314;
            TrendGraph graph;
            graph.begin(0, 60000000);
            for (unsigned i = 0; i < 60; ++i)
                graph.hold(i * 1000000, (i + 1) * 1000000, i < 20 ? 2.75 : i < 40 ? 3.141 : 3.314,
                           i == 26 ? dmm::LogStatus::Overload : i == 36 ? dmm::LogStatus::NoData : dmm::LogStatus::Ok);
            f.graph = &graph;
            begin("recorder-ready"); recorder.show(f); shot(display);
            auto paused = f;
            paused.phase = ui::RecorderFrame::Phase::SourceHeld;
            paused.graph = nullptr;
            paused.message = tr(TextId::RecorderReleaseHold);
            begin("recorder-source-held"); recorder.show(paused); shot(display);
            f.file = "REC00001.CSV";
            f.count = 180;
            f.elapsed = 60000000;
            f.phase = ui::RecorderFrame::Phase::Recording;
            begin("recorder-recording"); recorder.show(f); shot(display);
            // The 20 s step crosses the middle row in one column. Neither OL nor
            // a missing reading may have a trace running through its interval.
            const auto trace = lv_color_to_u16(lv_color_hex(theme.channel1));
            const auto column = [&](uint64_t us) { return 6 + graph.columnOf(us) * 308 / TrendGraph::Columns; };
            const auto ink = [&](unsigned x) {
                unsigned count = 0;
                for (int y = 51; y <= 163; ++y) count += front[y * 320 + x] == trace;
                return count;
            };
            // A full-height transition must stay out of both scale labels.
            for (unsigned x = 6; x <= 313; ++x) {
                for (int y = 52; y < 66; ++y) {
                    if (front[y * 320 + x] == trace || front[(214 - y) * 320 + x] == trace) {
                        std::puts("Recorder trace overlaps scale labels");
                        return 1;
                    }
                }
            }
            const unsigned step = column(20000000);
            if (ink(6) != 1 || ink(313) != 1 || ink(step - 1) != 1 || ink(step) < 50 || ink(step + 1) != 1 ||
                ink(column(26500000)) || ink(column(36500000))) {
                std::puts("Recorder step or missing-data rendering FAILED");
                return 1;
            }
            f.phase = ui::RecorderFrame::Phase::Held;
            f.cursor = 128;
            f.cursorTime = 30000000;
            f.low = f.high = 3.141;
            begin("recorder-held"); recorder.show(f); shot(display);
            const auto marker = lv_color_to_u16(lv_color_hex(theme.cursor));
            if (front[49 * 320 + 160] != marker) return 1;
            f.cursor = 0;
            f.cursorTime = 0;
            f.low = f.high = 2.75;
            begin("recorder-left"); recorder.show(f); shot(display);
            if (front[49 * 320 + 6] != marker || ink(313) != 1) {
                std::puts("Recorder cursor or last step missing at plot edge");
                return 1;
            }
            f.phase = ui::RecorderFrame::Phase::Recording;
            f.meter = f.returnToMeter = f.warning = true;
            f.input = "DMM";
            f.field = "DC";
            f.low = f.high = -121.3;
            graph.begin(0, 60000000);
            graph.hold(0, 60000000, f.low, dmm::LogStatus::Ok);
            begin("recorder-dmm-warning"); recorder.show(f); shot(display);
            // #681: HOLD freezes the graph of a recording under a cursor. The header then holds the most
            // it ever does: two badges, the warning, a long count and elapsed time, the battery at 100%.
            f.frozen = true;
            f.cursor = 200;
            f.cursorTime = 46875000;
            f.count = 349999;
            f.elapsed = uint64_t(123 * 3600 + 45 * 60 + 59) * 1000000;
            f.battery.valid = f.battery.measured = true;
            f.battery.percent = 100;
            f.battery.bars = 5;
            begin("recorder-frozen-warning"); recorder.show(f); shot(display);
            if (front[49 * 320 + 6 + 200 * 308 / 256] != marker) {
                std::puts("Recorder cursor missing on a frozen recording");
                return 1;
            }
            f.warning = false;
            f.battery.percent = 7;
            f.battery.bars = 1;
            f.battery.low = true;
            begin("recorder-frozen-low-battery"); recorder.show(f); shot(display);
            f.battery.low = false;
            f.battery.external = true; // Charging: a plus in the icon, no percentage.
            f.phase = ui::RecorderFrame::Phase::Ready;
            begin("recorder-frozen-charging"); recorder.show(f); shot(display);
            f.frozen = false;
            f.battery = {};
            f.phase = ui::RecorderFrame::Phase::Recording;
            using Browser = ui::RecorderFrame::Browser;
            f.phase = ui::RecorderFrame::Phase::Ready;
            f.browser = Browser::List;
            f.warning = false;
            f.count = 2;
            f.files[0] = "REC00001.CSV";
            f.files[1] = "REC00002.TMP";
            f.selected = 1;
            begin("recorder-files"); recorder.show(f); shot(display);
            f.browser = Browser::Delete;
            begin("recorder-delete"); recorder.show(f); shot(display);
            f.browser = Browser::DeleteAll;
            begin("recorder-delete-all"); recorder.show(f); shot(display);
            f.browser = Browser::Clearing;
            f.progress = 1;
            begin("recorder-clearing"); recorder.show(f); shot(display);
            recorder.destroy();
        }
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
        meter.clamp(dmm::CurrentClamp::MillivoltsPerAmpere100);
        meterMenu.page(MeterPage::Root);
        begin("dmm-current-clamp-row");
        view.properties(meterMenu, meterMenu.row(ui::MeterProperties::CurrentClamp));
        shot(display);
        meter.dbm({dmm::DbmReference::Maximum, dmm::DbmReference::Maximum});
        begin("dmm-dbm-reference-row");
        view.properties(meterMenu, meterMenu.row(ui::MeterProperties::DbmReference));
        shot(display);
        begin("dmm-dbm-reference-choices");
        {
            ui::PropertyNavigator choices;
            choices.reset(meterMenu.row(ui::MeterProperties::DbmReference));
            choices.keys(Keypad::Menu, meterMenu);
            view.properties(meterMenu, choices);
        }
        shot(display);
        begin("dmm-dbm-custom-row");
        view.properties(meterMenu, meterMenu.row(ui::MeterProperties::DbmCustom));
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
        // A platinum RTD (GitHub #641): the sensor and its lead resistance, without the thermocouple's rows.
        auto rtd = automatic;
        rtd.sensor = dmm::TemperatureSensor::Pt1000;
        rtd.leadCentiOhms = 35;
        meter.temperature(rtd);
        begin("dmm-rtd-sensor");
        view.properties(meterMenu, meterMenu.row(ui::MeterProperties::TemperatureSensor));
        shot(display);
        begin("dmm-rtd-lead");
        view.properties(meterMenu, meterMenu.row(ui::MeterProperties::LeadResistance));
        shot(display);
        // The reading offset (GitHub #608) being edited, and the reading with it over the rows.
        dmm::Result celsius;
        celsius.primary = {1234.5, Quantity::Temperature, DataStatus::Ok};
        std::strcpy(celsius.unit, "degC");
        meter.reading(celsius, DataStatus::Ok, 0);
        {
            ui::PropertyNavigator offset;
            offset.reset(meterMenu.row(ui::MeterProperties::TemperatureOffset));
            offset.keys(Keypad::Menu, meterMenu);
            offset.keys(Keypad::Down, meterMenu);
            begin("dmm-temperature-offset");
            view.properties(meterMenu, offset);
        }
        shot(display);
        // The generator and its Wave panel.
        fresh();
        begin("generator");
        state.mode = MeasurementMode::Generator;
        view.measurement(state);
        generator::Snapshot output;
        output.status = DataStatus::Ok; output.applied.actualHz = {1000, 1};
        view.generator(output);
        shot(display);
        { // The preview as the waveform plays: a long table's one-sample spike and its end's jump back to the
          // start, a short table's held steps, and (ZT703S) a built shape at a small level drawn small.
            using Limits = generator::ArbitraryLimits;
            static uint16_t ramp[Limits::MaximumPoints], steps[Limits::MinimumPoints < 20 ? 20 : Limits::MinimumPoints];
            for (unsigned i = 0; i < Limits::MaximumPoints; ++i) ramp[i] = uint16_t(i * 2000 / Limits::MaximumPoints);
            ramp[Limits::MaximumPoints / 3] = Limits::MaximumCode;
            constexpr unsigned stepCount = sizeof steps / sizeof *steps;
            for (unsigned i = 0; i < stepCount; ++i) steps[i] = uint16_t(i * Limits::MaximumCode / (stepCount - 1));
            generator::Snapshot table = output;
            table.requested.shape = generator::Shape::Arbitrary;
            table.arbitrarySource = generator::ArbitrarySource::File;
            table.arbitrarySamples = ramp; table.arbitraryPoints = Limits::MaximumPoints; table.arbitraryRevision = 1;
            begin("generator-preview-spike");
            view.generator(table);
            shot(display);
            table.arbitrarySamples = steps; table.arbitraryPoints = stepCount; table.arbitraryRevision = 2;
            begin("generator-preview-steps");
            view.generator(table);
            shot(display);
            // Keep the selected waveform unchanged while navigating the list and replacing a table.
            ui::GeneratorEditor picker;
            picker.begin(output.requested, ui::GeneratorEditor::Page::Wave);
            ui::PropertyNavigator nav;
            nav.keys(Keypad::Menu, picker);
            begin("generator-choice");
            view.properties(picker, nav);
            shot(display);
            nav.keys(Keypad::Up, picker);
            assert(nav.draft() == unsigned(generator::Shape::Arbitrary));
            begin("generator-choice-empty");
            view.properties(picker, nav);
            shot(display);
            picker.arbitrary({steps, stepCount, 2, "Steps.csv"});
            begin("generator-choice-steps");
            view.properties(picker, nav);
            shot(display);
            nav.keys(Keypad::F4, picker);
            assert(picker.settings().same(output.requested));
            begin("generator-choice-cancel");
            view.properties(picker, nav);
            shot(display);
            ui::ImageList files; files.location = "/openosc/AWG/Signals";
            files.total = files.visible = 3;
            files.names[0] = "Sweep_8.192kSps.csv"; files.values[0] = "5 KiB";
            files.names[1] = "Square.csv"; files.values[1] = "124 B";
            files.names[2] = "Bad.csv"; files.values[2] = "32 B";
            char note[96];
            i18n::format<TextId::GeneratorPoints>(note, sizeof note, i18n::Integer(long(stepCount)));
            files.waveform = {true, files.names[files.selected], steps, stepCount, note};
            begin("generator-browser");
            view.awgFiles(files);
            shot(display);
            files.selected = 2;
            files.waveform = {true, files.names[files.selected], nullptr, 0, tr(TextId::MsgFileLargerThan64Kib)};
            begin("generator-browser-invalid");
            view.awgFiles(files);
            shot(display);
            view.measurement(state);
            if (generator::Capabilities::Levels) {
                generator::Snapshot square = output;
                square.requested.shape = generator::Shape::Square;
                begin("generator-preview-pwm");
                view.generator(square);
                shot(display);
                generator::Snapshot small = output;
                small.requested.level = generator::Level::Custom;
                small.requested.minimumCode = 1800; small.requested.maximumCode = 2300;
                begin("generator-preview-level");
                view.generator(small);
                shot(display);
            }
            if (board::Current::Features.generator == board::GeneratorDriver::Dac) {
                // A burst's whole group (its cycles, then the idle ones) and a sweep's chirp up and down.
                using Program = generator::Program;
                generator::Snapshot program = output;
                program.requested.program.mode = Program::Mode::Burst;
                program.requested.program.cycles = 3; program.requested.program.idle = 5;
                begin("generator-preview-burst");
                view.generator(program);
                shot(display);
                program.requested.program.cycles = Program::MaximumCycles;
                program.requested.program.idle = 0;
                begin("generator-preview-full-burst");
                view.generator(program);
                shot(display);
                program.requested.program.mode = Program::Mode::Log;
                program.requested.program.direction = Program::Direction::UpDown;
                begin("generator-preview-sweep");
                view.generator(program);
                shot(display);
            }
            view.generator(output);
        }
        begin("generator-wave");
        ui::GeneratorEditor wave;
        wave.begin(output.requested, ui::GeneratorEditor::Page::Wave);
        view.properties(wave, 0);
        shot(display);
        begin("generator-parameters");
        wave.begin(output.requested, ui::GeneratorEditor::Page::Parameters);
        view.properties(wave, 0);
        shot(display);
        const auto optionList = [&](ui::GeneratorEditor::Row row, const char *name) {
            ui::PropertyNavigator nav;
            nav.reset(wave.index(row));
            nav.keys(Keypad::Menu, wave);
            assert(nav.mode() == ui::PropertyNavigator::Mode::Choice);
            begin(name);
            view.properties(wave, nav);
            shot(display);
        };
        optionList(ui::GeneratorEditor::Row::Preset, "generator-choice-preset");
        if (generator::Capabilities::Levels && !generator::PwmOnly) {
            auto settings = output.requested;
            optionList(ui::GeneratorEditor::Row::Level, "generator-choice-level");
            settings.shape = generator::Shape::Square;
            wave.begin(settings, ui::GeneratorEditor::Page::Parameters);
            optionList(ui::GeneratorEditor::Row::Drive, "generator-choice-drive");
            settings.shape = generator::Shape::Sine;
            settings.level = generator::Level::Custom;
            settings.program.mode = generator::Program::Mode::Linear;
            wave.begin(settings, ui::GeneratorEditor::Page::Parameters);
            constexpr const char *pages[] = {"generator-dac", "generator-limits", "generator-program", "generator-calibration"};
            for (unsigned row = 0; row < wave.count(); row += 3) {
                assert(row / 3 < sizeof pages / sizeof *pages);
                begin(pages[row / 3]);
                view.properties(wave, row);
                shot(display);
            }
            wave.begin(settings, ui::GeneratorEditor::Page::Program, 200000000);
            begin("generator-sweep");
            view.properties(wave, 0);
            shot(display);
            for (unsigned i = 0; i < generator::Program::Bounds; ++i)
                wave.adjust(wave.index(ui::GeneratorEditor::Row::SweepStop), 1);
            begin("generator-sweep-limit");
            view.properties(wave, wave.index(ui::GeneratorEditor::Row::SweepStop));
            shot(display);
            begin("generator-direction");
            view.properties(wave, wave.index(ui::GeneratorEditor::Row::Direction));
            shot(display);
            optionList(ui::GeneratorEditor::Row::Sweep, "generator-choice-sweep");
            optionList(ui::GeneratorEditor::Row::Direction, "generator-choice-direction");
            settings.program.mode = generator::Program::Mode::Burst;
            wave.begin(settings, ui::GeneratorEditor::Page::Program);
            begin("generator-burst");
            view.properties(wave, 1);
            shot(display);
        }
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
