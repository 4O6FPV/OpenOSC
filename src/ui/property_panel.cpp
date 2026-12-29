#include "openosc/ui/application_view.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/components/property_rows.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/scope/channel_filter.hpp"
#include "openosc/ui/components/menu_row.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/ui/fonts.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace openosc {
void ApplicationView::properties(const ui::PropertyList &properties, unsigned selected) {
    ui::PropertyNavigator browse;
    browse.reset(selected);
    this->properties(properties, browse);
}
void ApplicationView::properties(const ui::PropertyList &properties, const ui::PropertyNavigator &navigator) {
    menuFrame(properties.title(), true, true);
    // The panel's own card (its role, whatever its title says in the language in force), else F4
    // (Analyze) on the Scope and F3 (Params) on the generator.
    const int key = properties.softKey();
    if (mode_ == MeasurementMode::Oscilloscope) host_.parameters().select(key >= 0 ? unsigned(key) : 3);
    else if (mode_ == MeasurementMode::Generator) host_.parameters().select(key >= 0 ? unsigned(key) : 2);
    // The panel's notice over its rows: one line in IBM Plex 12, else the condensed 11, else up to three
    // lines (the rows move down and show one fewer). Never cut; one longer still is reported.
    const auto *draft = properties.preview();
    const bool previewChoice = draft && navigator.mode() == ui::PropertyNavigator::Mode::Choice;
    int noticeHeight = 0;
    if (!previewChoice && properties.notice()) {
        constexpr int Width = 282, Line = 16;
        auto *notice = menuContent_.text(menu_, "", 10, 29);
        const auto candidates = ui::TextCandidates::of(properties.notice());
        auto policy = ui::TextPolicy::faces(font(12), font(11));
        policy.wrap = policy.critical = true;
        auto choice = ui::TextFit::choose(candidates, policy, Width, Line);
        if (!choice.fits()) choice = ui::TextFit::choose(candidates, policy, Width, 3 * Line);
        ui::TextDiagnostics::report("Panel.notice", candidates, policy, choice, Width, 3 * Line);
        ui::TextFit::apply(notice, choice);
        noticeHeight = std::max(Line, std::min(3 * Line, choice.height));
        lv_obj_set_size(notice, Width, noticeHeight);
        lv_obj_set_style_text_color(notice,lv_color_hex(menuPalette_.secondary),0);
    }
    const unsigned visible = draft ? 3 : noticeHeight > 16 ? 3 : noticeHeight ? 4 : 5;
    const ui::PropertyRows rows{noticeHeight ? 34 + noticeHeight : 30, 26, 25, visible, properties.pairedHeader()};
    char page[24];
    std::snprintf(page,sizeof page,"%u/%u",rows.page(navigator.row()) + 1, properties.count() ? rows.page(properties.count() - 1) + 1 : 1);
    auto *counter = menuContent_.text(menu_, page, 252, 7);
    lv_obj_set_size(counter, 40, 16);
    lv_obj_set_style_text_align(counter, LV_TEXT_ALIGN_RIGHT, 0);
    // A short choice list leaves space below it. Keep the old fields and "More" out of it.
    if (!previewChoice) rows.draw(menuContent_, menu_, properties, navigator, menuPalette_);
    if (draft && noticeHeight <= 16) {
        if (!draftPreviewObject_) draftPreviewObject_ = draftPreview_.create(menu_);
        // An open choice: the highlighted option's picture beside the list (placed by choice()); else
        // the strip under the rows.
        draftPreview_.compact(previewChoice);
        if (!previewChoice) {
            lv_obj_set_pos(draftPreviewObject_, 10, 130);
            lv_obj_set_size(draftPreviewObject_, 284, 36);
        }
        lv_obj_set_hidden(draftPreviewObject_, false);
        auto picture = *draft;
        if (previewChoice) properties.previewChoice(navigator.row(), navigator.draft(), picture);
        unsigned points;
        uint32_t revision;
        const auto *samples = properties.previewSamples(points, revision);
        draftPreview_.update(picture, shown().generator, samples, points, revision);
    }
    choice(properties, navigator, 24);
}
void ApplicationView::choice(const ui::PropertyList &list, const ui::PropertyNavigator &navigator, int top) {
    if (navigator.mode() != ui::PropertyNavigator::Mode::Choice) { choicePopup_.hide(); return; }
    // The generator's lists (GitHub #666): its whole page of options, the picture of the highlighted
    // one as tall as the list on its right. Every other list keeps the menu's width.
    constexpr int Inset = 4, Gap = 4, PictureWidth = 120, PictureHeight = 96;
    const bool picture = list.preview() && draftPreviewObject_ && !lv_obj_is_hidden(draftPreviewObject_);
    const auto popup = choicePopup_.show(menu_, top, list, navigator.row(), navigator.draft(), menuPalette_, picture ? PictureWidth + Gap : 0);
    if (!picture || !popup.height) return;
    const int room = lv_obj_get_height(menu_) - Inset, y = popup.y + 2;
    const int height = std::min(room - y, std::max(PictureHeight, popup.height - 4));
    lv_obj_set_pos(draftPreviewObject_, lv_obj_get_width(menu_) - Inset - PictureWidth, y);
    lv_obj_set_size(draftPreviewObject_, PictureWidth, height);
    lv_obj_move_foreground(draftPreviewObject_);
}
void ApplicationView::keyboard(ui::TextRef title, const char *target, const ui::TextKeyboard &keys) {
    using K = ui::TextKeyboard;
    menuFrame(title, true);
    auto *name = label(menu_, target, 10, 28);
    lv_obj_set_size(name, 284, 16);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(name, lv_color_hex(menuPalette_.secondary), 0);
    auto frame = [this](int x, int y, int w, int h, uint32_t color, int border) {
        auto *box = lv_obj_create(menu_);
        lv_obj_remove_style_all(box);
        lv_obj_set_pos(box, x, y);
        lv_obj_set_size(box, w, h);
        lv_obj_set_style_border_width(box, border, 0);
        lv_obj_set_style_border_color(box, lv_color_hex(color), 0);
    };
    // The field: each character hidden but the last, the tail of a long one, and the cursor.
    frame(10, 46, 284, 24, menuPalette_.frame, 1);
    constexpr int FieldLeft = 16, CountLeft = 238, FieldWidth = CountLeft - FieldLeft - 4;
    const int glyphWidth = lv_font_get_glyph_width(&openosc_mono_14, 'M', 0);
    char shown[34], count[12];
    const unsigned visible = std::min<unsigned>(sizeof shown - 2, FieldWidth / glyphWidth - 1); // One cell for the cursor.
    const unsigned length = keys.length(), first = length > visible ? length - visible : 0;
    unsigned n = 0;
    for (unsigned i = first; i < length; ++i) shown[n++] = i + 1 == length ? keys.text()[i] : '*';
    shown[n++] = '_';
    shown[n] = 0;
    auto *field = label(menu_, shown, FieldLeft, 50);
    lv_obj_set_width(field, FieldWidth);
    lv_obj_set_style_text_font(field, &openosc_mono_14, 0);
    std::snprintf(count, sizeof count, "%u/%u", length, keys.capacity());
    auto *counter = label(menu_, count, CountLeft, 52);
    lv_obj_set_size(counter, 52, 16);
    lv_obj_set_style_text_font(counter, font(12), 0);
    lv_obj_set_style_text_align(counter, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(counter, lv_color_hex(menuPalette_.secondary), 0);
    constexpr int Top = 78, Pitch = 24, KeyLeft = 22, Space = 13;
    for (unsigned row = 0; row < K::CharacterRows; ++row) {
        auto *line = label(menu_, K::characters(keys.layer(), row), KeyLeft, Top + int(row) * Pitch + 3);
        lv_obj_set_style_text_font(line, &openosc_mono_14, 0);
        lv_obj_set_style_text_letter_space(line, Space, 0);
        if (keys.row() != row) continue;
        const int x = KeyLeft + int(keys.column()) * (glyphWidth + Space) - 6;
        frame(x, Top + int(row) * Pitch, 20, 22, menuPalette_.accent, 2);
    }
    // The actions under them, each a key of its own.
    static constexpr int widths[K::ActionCount] = {44, 44, 74, 44, 74};
    const bool upper = keys.layer() == K::Layer::Upper, symbols = keys.layer() == K::Layer::Symbols;
    const ui::TextRef names[K::ActionCount] = {upper ? "abc" : "ABC", symbols ? "abc" : "#+=", TextId::CompanionSpace, "<-",
                                               TextId::CompanionConnect};
    const int y = Top + int(K::CharacterRows) * Pitch + 2;
    for (int i = 0, x = 10; i < K::ActionCount; x += widths[i++] + 1) {
        const bool selected = keys.row() == K::CharacterRows && keys.column() == unsigned(i);
        frame(x, y, widths[i], 22, selected ? menuPalette_.accent : menuPalette_.frame, selected ? 2 : 1);
        auto *action = label(menu_, "", x + 2, y + 3);
        lv_obj_set_size(action, widths[i] - 4, 16);
        lv_obj_set_style_text_align(action, LV_TEXT_ALIGN_CENTER, 0);
        ui::TextFit::apply(action, ui::TextFit::choose(ui::TextCandidates::of(names[i]),
                                                       ui::TextPolicy::faces(font(12), font(11), true), widths[i] - 4, 16));
    }
}
#if !defined(OPENOSC_LITE)
void ApplicationView::qcStatistics(const ui::QcStatisticsView &view) {
    using S = dmm::QcStatistics;
    menuFrame(view.title, true);
    constexpr int Left = 10, Width = 284;
    const auto box = [this](int x, int y, int w, int h, uint32_t color) {
        auto *b = lv_obj_create(menu_);
        lv_obj_remove_style_all(b);
        lv_obj_set_pos(b, x, y);
        lv_obj_set_size(b, std::max(w, 1), std::max(h, 1));
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    };
    static constexpr uint32_t Capable = 0x22c55e, Marginal = 0xf59e0b, Poor = 0xef4444;
    for (unsigned i = 0; i < 4; ++i) {
        const char *text = i < 3 ? view.lines[i] : view.comment;
        if (!text || !text[0]) continue;
        auto *line = label(menu_, text, Left, 26 + int(i) * 16);
        lv_obj_set_size(line, Width, 16);
        lv_obj_set_style_text_font(line, font(12), 0);
        if (i == 3 && ui::TextFit::width(text, font(12)) > Width) { // The verdict: the 11 px face, then scrolling.
            lv_obj_set_style_text_font(line, font(11), 0);
            if (ui::TextFit::width(text, font(11)) > Width) lv_label_set_long_mode(line, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
        }
        uint32_t color = menuPalette_.text;
        if (i == 3) color = view.capability == S::Capability::Capable ? Capable : view.capability == S::Capability::Marginal ? Marginal
                          : view.capability == S::Capability::Poor ? Poor : menuPalette_.secondary;
        lv_obj_set_style_text_color(line, lv_color_hex(color), 0);
    }
    // The histogram: a column per bin, the limits (bins InsideFirst .. InsideLast) between two lines.
    constexpr int Top = 94, Height = 66;
    auto *frame = lv_obj_create(menu_);
    lv_obj_remove_style_all(frame);
    lv_obj_set_pos(frame, Left, Top);
    lv_obj_set_size(frame, Width, Height);
    lv_obj_set_style_border_width(frame, 1, 0);
    lv_obj_set_style_border_color(frame, lv_color_hex(menuPalette_.frame), 0);
    uint32_t most = 0;
    for (const auto n : view.bins) most = std::max(most, n);
    const auto x = [](unsigned bin) { return Left + 2 + int(bin) * (Width - 4) / int(S::Bins); };
    for (unsigned i = 0; i < S::Bins && most; ++i) {
        if (!view.bins[i]) continue;
        const int h = std::max(1, int(uint64_t(view.bins[i]) * (Height - 6) / most));
        const bool inside = i >= S::InsideFirst && i <= S::InsideLast;
        box(x(i) + 1, Top + Height - 2 - h, x(i + 1) - x(i) - 2, h, inside ? menuPalette_.accent : Poor);
    }
    box(x(S::InsideFirst), Top + 2, 1, Height - 4, menuPalette_.secondary);
    box(x(S::InsideLast + 1), Top + 2, 1, Height - 4, menuPalette_.secondary);
    if (view.nominal) for (int y = Top + 2; y < Top + Height - 2; y += 6) box(x(S::Bins / 2), y, 1, 3, menuPalette_.secondary);
    const auto mark = [&](const char *text, int at) {
        auto *m = label(menu_, text, at, Top + 2);
        lv_obj_set_style_text_font(m, font(12), 0);
        lv_obj_set_style_text_color(m, lv_color_hex(Poor), 0);
    };
    if (view.below) mark("<", Left + 3);
    if (view.above) mark(">", Left + Width - 10);
    const bool wide = ui::TextFit::width(view.footer, font(12)) > int(Width);
    auto *footer = label(menu_, wide ? view.footerShort : view.footer, Left, Top + Height + 3);
    lv_obj_set_size(footer, Width, 16);
    lv_obj_set_style_text_font(footer, font(12), 0);
    lv_obj_set_style_text_color(footer, lv_color_hex(menuPalette_.secondary), 0);
}
void ApplicationView::themesLoading(const char *title, unsigned done, unsigned total) {
    menuFrame(title, true);
    char text[64];
    std::snprintf(text, sizeof text, "%s  %u/%u", tr(TextId::ThemesLoading), done, total);
    auto *caption = label(menu_, text, 10, 40);
    lv_obj_set_size(caption, 284, 18);
    lv_obj_set_style_text_color(caption, lv_color_hex(menuPalette_.text), 0);
    // The gauge: its frame, and the part read in the accent colour.
    constexpr int Left = 10, Top = 66, Width = 284, Height = 16;
    auto *gauge = lv_obj_create(menu_);
    lv_obj_remove_style_all(gauge);
    lv_obj_set_pos(gauge, Left, Top);
    lv_obj_set_size(gauge, Width, Height);
    lv_obj_set_style_border_width(gauge, 1, 0);
    lv_obj_set_style_border_color(gauge, lv_color_hex(menuPalette_.frame), 0);
    const int filled = total ? int((Width - 4) * uint64_t(std::min(done, total)) / total) : 0;
    if (filled > 0) {
        auto *bar = lv_obj_create(menu_);
        lv_obj_remove_style_all(bar);
        lv_obj_set_pos(bar, Left + 2, Top + 2);
        lv_obj_set_size(bar, filled, Height - 4);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(menuPalette_.accent), 0);
    }
}
void ApplicationView::cutoffKeypad(const char *title, const ui::CutoffKeypad &keys) {
    using K = ui::CutoffKeypad;
    menuFrame(title, true);
    auto frame = [this](int x, int y, int w, int h, uint32_t color, int border) {
        auto *box = lv_obj_create(menu_);
        lv_obj_remove_style_all(box);
        lv_obj_set_pos(box, x, y);
        lv_obj_set_size(box, w, h);
        lv_obj_set_style_border_width(box, border, 0);
        lv_obj_set_style_border_color(box, lv_color_hex(color), 0);
    };
    // The field: the number with its cursor and unit, the range on its right.
    constexpr int Left = 10, Width = 284, FieldTop = 28, FieldHeight = 32;
    frame(Left, FieldTop, Width, FieldHeight, menuPalette_.frame, 1);
    char shown[K::Capacity + 16], range[40], low[16], high[16];
    std::snprintf(shown, sizeof shown, "%s_ %s", keys.text(), K::unitName(keys.unit()));
    auto *field = label(menu_, shown, Left + 6, FieldTop + 1);
    lv_obj_set_size(field, 170, 30);
    lv_obj_set_style_text_font(field, font(24), 0);
    lv_obj_set_style_text_color(field, lv_color_hex(keys.valid() ? menuPalette_.text : menuPalette_.secondary), 0);
    plot::formatCutoff(K::MinimumHz, low, sizeof low);
    plot::formatCutoff(K::MaximumHz, high, sizeof high);
    std::snprintf(range, sizeof range, "%s .. %s", low, high);
    auto *limits = label(menu_, range, Left + 176, FieldTop + 9);
    lv_obj_set_size(limits, Width - 182, 16);
    lv_obj_set_style_text_font(limits, font(12), 0);
    lv_obj_set_style_text_align(limits, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(limits, lv_color_hex(menuPalette_.secondary), 0);
    // The keys: three columns of digits, the units and Enter on the right.
    constexpr int Top = 66, Pitch = 28, Height = 26, Gap = 2;
    static constexpr int widths[K::Columns] = {62, 62, 62, 92};
    for (unsigned row = 0; row < K::Rows; ++row)
        for (unsigned column = 0, x = Left; column < K::Columns; x += unsigned(widths[column++] + Gap)) {
            const auto key = K::key(row, column);
            const bool selected = keys.row() == row && keys.column() == column;
            const bool unit = key >= K::UnitHz && key <= K::UnitMHz;
            const bool chosen = unit && K::Unit(key - K::UnitHz) == keys.unit();
            const int y = Top + int(row) * Pitch;
            frame(int(x), y, widths[column], Height, selected ? menuPalette_.accent : menuPalette_.frame, selected ? 2 : 1);
            auto *name = label(menu_, "", int(x) + 2, y + 4);
            lv_obj_set_size(name, widths[column] - 4, Height - 6);
            lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
            if (chosen || key == K::Enter) lv_obj_set_style_text_color(name, lv_color_hex(menuPalette_.accent), 0);
            const ui::TextRef text = key == K::Enter ? ui::TextRef(TextId::KeypadEnter) : ui::TextRef(K::label(key));
            ui::TextFit::apply(name, ui::TextFit::choose(ui::TextCandidates::of(text), ui::TextPolicy::faces(font(14), font(12), true),
                                                         widths[column] - 4, Height - 6));
        }
}
#endif
void ApplicationView::frequencyEditor(const ui::FrequencyEditor &editor) {
    menuFrame(editor.samples() ? TextId::SampleRateTitle : TextId::FrequencyTitle, true);
    host_.parameters().select(1);
    char number[24], step[32], text[64];
    editor.text(number, sizeof number);
    constexpr int digitsY = 34;
    auto *value = label(menu_, number, 10, digitsY);
    lv_obj_set_size(value, 254, 44);
    lv_obj_set_style_text_font(value, font(32), 0);
    lv_obj_update_layout(value);
    lv_point_t position;
    lv_label_get_letter_pos(value, editor.digit(), &position);
    auto *marker = lv_obj_create(menu_);
    lv_obj_remove_style_all(marker);
    lv_obj_set_pos(marker, 9 + position.x, digitsY - 1);
    lv_obj_set_size(marker, lv_font_get_glyph_width(font(32), number[editor.digit()], 0) + 2, 40);
    lv_obj_set_style_border_width(marker, 1, 0);
    lv_obj_set_style_border_color(marker, lv_color_hex(menuPalette_.accent), 0);
    auto *unit = label(menu_, editor.unit(), 234, ui::Elements::unitY(digitsY, font(32), font(24)));
    lv_obj_set_style_text_font(unit, font(24), 0);
    lv_obj_set_size(unit, 60, 32);
    lv_obj_set_style_text_align(unit, LV_TEXT_ALIGN_RIGHT, 0);
    plot::Format::quantity(editor.step() / 1000.0, editor.baseUnit(), step, sizeof step);
    ui::MenuRow(menu_, 87, 25, TextId::MsgUnit, editor.unit(), false, menuPalette_);
    ui::MenuRow(menu_, 113, 25, TextId::LeftKeyStep, step, true, menuPalette_);
    plot::Format::quantity(editor.value() / 1000.0, editor.baseUnit(), text, sizeof text);
    ui::MenuRow(menu_, 139, 25, TextId::FrequencyDraft, text, false, menuPalette_);
}
} // namespace openosc
