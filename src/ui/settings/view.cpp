#include "openosc/ui/settings/view.hpp"
#include "openosc/ui/settings/key_guide.hpp"
#include "openosc/ui/components/property_rows.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include <cstdio>
#include <cstring>

namespace openosc::ui {
lv_obj_t *SettingsView::text(const char *value, int x, int y, int width, unsigned size) {
    return text(value, x, y, width, Elements::font(size), int(size) + 5);
}
lv_obj_t *SettingsView::text(const char *value, int x, int y, int width, const lv_font_t *font, int height) {
    auto *label = content_ ? content_->text(parent_,value,x,y) : Elements::label(parent_, value, x, y);
    lv_obj_set_size(label, width, height);
    lv_obj_set_style_text_font(label, font, 0);
    return label;
}
lv_obj_t *SettingsView::fitted(const TextCandidates &candidates, int x, int y, int width, int height, const char *component) {
    auto *label = text(candidates.text[0], x, y, width, Elements::font(12), height);
    const auto policy = TextPolicy::faces(Elements::font(12), Elements::font(11));
    const auto choice = TextFit::choose(candidates, policy, width, height);
    TextDiagnostics::report(component, candidates, policy, choice, width, height);
    TextFit::apply(label, choice);
    return label;
}
void SettingsView::breadcrumb(const SettingsMenu &menu) {
    // The whole path where it fits, else its nearest parts after an ellipsis.
    constexpr int Width = 282;
    char path[160];
    for (unsigned depth = menu.path(path, sizeof path); depth > 1 && TextFit::width(path, Elements::font(12)) > Width;)
        depth = menu.path(path, sizeof path, depth - 1);
    auto *label = text(path, 10, 29, Width);
    lv_obj_set_style_text_color(label, lv_color_hex(palette_.secondary), 0);
}
int SettingsView::menu(const SettingsMenu &menu, const SettingsProperties &rows, const PropertyNavigator &navigator,
                       const char *persistence) {
    breadcrumb(menu);
    int firstY = 54;
    const auto shown = menu.page();
    const TextId id = shown == SettingsPage::Theme ? (rows.preferences().useBuiltinTheme() ? TextId::ThemeBuiltIn : TextId::ThemeCustom)
        : shown == SettingsPage::Performance ? TextId::HeaderPerformance
        : shown == SettingsPage::Power ? TextId::HeaderPower
        : shown == SettingsPage::Calibration ? TextId::HeaderCalibration
        : shown == SettingsPage::Gain ? TextId::HeaderGain
        : shown == SettingsPage::Interleave ? TextId::HeaderInterleave
        : shown == SettingsPage::ScopeKeys ? TextId::HeaderScopeKeys
        : shown == SettingsPage::KeyGuide ? KeyGuide::modeName(rows.mode()) : TextId::Count; // Whose keys.
    const char *header = shown == SettingsPage::Files ? persistence : id != TextId::Count ? tr(id) : nullptr;
    if (header) { // One line: the header's shorter version, then IBM Plex 11 condensed, then an ellipsis.
        auto *label = text(header, 10, 46, 282);
        const auto candidates = id != TextId::Count && shown != SettingsPage::Files ? TextCandidates::of(id) : TextCandidates::of(header);
        const auto policy = TextPolicy::faces(Elements::font(12), Elements::font(11), true);
        const auto choice = TextFit::choose(candidates, policy, 282, 17);
        TextDiagnostics::report("Settings.header", candidates, policy, choice, 282, 17);
        TextFit::apply(label, choice);
        firstY = 68;
    }
    // Four rows within the menu above the cards, also under a header line (68 + 4 x 24 = 164).
    const PropertyRows page{firstY, 24, 22, SettingsMenu::PageRows};
    if (menu.count() > page.visible) {
        char counter[24];
        std::snprintf(counter, sizeof counter, "%u/%u", navigator.row() / page.visible + 1, (menu.count() + page.visible - 1) / page.visible);
        auto *label = text(counter, 252, 7, 40);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, 0);
    }
    MenuContent local;
    page.draw(content_ ? *content_ : local, parent_, rows, navigator, palette_);
    return firstY;
}
} // namespace openosc::ui
