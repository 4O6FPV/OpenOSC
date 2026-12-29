#include "openosc/ui/application_view.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include <cstdio>
#include <cstring>

namespace openosc {
namespace {
constexpr uint32_t MicrosecondsPerSecond = 1000000;
constexpr int UptimeWidth = 86, UptimeHeight = 20; // Its column: the Settings page counter keeps x = 252.

// The uptime in its column right of the title: "Up 12:34:56", else its Compact version (the time
// alone), else in the condensed face; a time is never cut.
void fitUptime(lv_obj_t *label, uint32_t seconds) {
    char time[16], full[48], compact[48];
    std::snprintf(time, sizeof time, "%02lu:%02lu:%02lu", static_cast<unsigned long>(seconds / 3600),
                  static_cast<unsigned long>((seconds / 60) % 60), static_cast<unsigned long>(seconds % 60));
    i18n::format<TextId::Uptime>(full, sizeof full, time);
    i18n::format<TextId::Uptime>(compact, sizeof compact, i18n::Variant::Compact, time);
    ui::TextCandidates candidates;
    candidates.id = TextId::Uptime;
    candidates.text[candidates.count] = full; candidates.variant[candidates.count++] = uint8_t(i18n::Variant::Full);
    if (std::strcmp(full, compact)) { candidates.text[candidates.count] = compact; candidates.variant[candidates.count++] = uint8_t(i18n::Variant::Compact); }
    auto policy = ui::TextPolicy::faces(ui::Elements::font(12), ui::Elements::font(11));
    policy.critical = true;
    const auto choice = ui::TextFit::choose(candidates, policy, UptimeWidth, UptimeHeight);
    ui::TextDiagnostics::report("Settings.uptime", candidates, policy, choice, UptimeWidth, UptimeHeight);
    ui::TextFit::apply(label, choice);
}
} // namespace

void ApplicationView::uptime(uint64_t elapsedUs) {
    if (elapsedUs < (uint64_t(uptimeSeconds_) + 1) * MicrosecondsPerSecond) return;
    uptimeSeconds_ = static_cast<uint32_t>(elapsedUs / MicrosecondsPerSecond);
    if (menuUptime_) {
        fitUptime(menuUptime_, uptimeSeconds_);
    }
}
void ApplicationView::clearMenuContent() {
    lv_obj_clean(menu_);
    menuContent_.reset();
    menuRetained_ = false;
    choicePopup_.reset();
    draftPreviewObject_ = nullptr;
    menuUptime_ = nullptr;
#if !defined(OPENOSC_LITE)
    sessionTrend_ = nullptr;
    sessionTrendLive_ = false;
#endif
}
void ApplicationView::releaseHiddenMenu() {
    if (menu_ && lv_obj_is_hidden(menu_)) clearMenuContent();
}
// Every menu sits above the keys' cards (ScreenLayout::MenuKeysY, over the physical keys; their
// captions: ui::SoftKeys), the same frame for the instruments' panels, Settings and the image list;
// `instrument` only picks the accent. Its palette (Menu contrast, ui::MenuPalette) is resolved here
// once for everything the menu then draws; texts with no colour of their own take its text colour.
void ApplicationView::menuFrame(ui::TextRef title, bool instrument, bool retained, bool showUptime) {
    dismissAdjustment();
    restoreMenuOrder();
    menuUptime_ = nullptr;
    host_.overlay(true);
    const uint32_t accent = instrument ? shown().elements[unsigned(mode_)][unsigned(ElementId::Parameters)].color : shown().accent;
    menuPalette_ = ui::MenuPalette::of(shown(), accent, menuContrast_);
    lv_obj_set_pos(menu_, 8, MenuTop);
    lv_obj_set_size(menu_, 304, MenuHeight);
    // A new menu (a rebuilt view) or one the image list resized: its frame before the rows read it
    // (PropertyRows' More line, ChoicePopup's room).
    if (lv_obj_get_height(menu_) != MenuHeight || lv_obj_get_width(menu_) != 304) lv_obj_update_layout(menu_);
    lv_obj_set_style_bg_color(menu_, lv_color_hex(menuPalette_.surface), 0);
    lv_obj_set_style_border_color(menu_, lv_color_hex(menuPalette_.frame), 0);
    lv_obj_set_style_text_color(menu_, lv_color_hex(menuPalette_.text), 0);
    lv_obj_set_hidden(menu_, false);
    lv_obj_set_style_border_width(menu_,1,0);
    if (!retained || !menuRetained_) clearMenuContent();
    menuRetained_=retained;
    menuContent_.begin();
    if (draftPreviewObject_) lv_obj_set_hidden(draftPreviewObject_,true);
    auto *heading = retained ? menuContent_.text(menu_,title.text(),10,4) : label(menu_, title.text(), 10, 4);
    const int headingWidth = showUptime ? 148 : 238;
    lv_obj_set_size(heading, headingWidth, 22);
    { // Full, Short and Compact in IBM Plex 14, else 12, then an ellipsis: a title never runs under the uptime or the page counter.
        const auto candidates = ui::TextCandidates::of(title);
        const auto policy = ui::TextPolicy::faces(font(14), font(12), true);
        const auto choice = ui::TextFit::choose(candidates, policy, headingWidth, 22);
        ui::TextDiagnostics::report("Menu.title", candidates, policy, choice, headingWidth, 22);
        ui::TextFit::apply(heading, choice);
    }
    lv_obj_set_style_text_color(heading, lv_color_hex(menuPalette_.accent), 0);
    if (showUptime) {
        // Leave the Settings page counter (x = 252) its own column.
        menuUptime_ = retained ? menuContent_.text(menu_, "", 160, 7) : label(menu_, "", 160, 7);
        lv_obj_set_size(menuUptime_, UptimeWidth, UptimeHeight);
        lv_obj_set_style_text_font(menuUptime_, font(12), 0);
        lv_obj_set_style_text_color(menuUptime_, lv_color_hex(menuPalette_.secondary), 0);
        lv_obj_set_style_text_align(menuUptime_, LV_TEXT_ALIGN_RIGHT, 0);
        fitUptime(menuUptime_, uptimeSeconds_);
    }
}
void ApplicationView::settings(const ui::SettingsMenu &menu, const ui::SettingsProperties &rows, const ui::PropertyNavigator &navigator,
                               const char *persistence) {
    menuFrame(menu.titleId(), false, true, true);
    const int top=ui::SettingsView(menu_, menuPalette_, &menuContent_).menu(menu, rows, navigator, persistence);
    choice(rows, navigator, top - 4);
}
void ApplicationView::information(const ui::SettingsMenu &menu, const DeviceInfo &info) {
    menuFrame(menu.titleId(), false, false, true);
    ui::SettingsView(menu_, menuPalette_).information(menu, info);
}
void ApplicationView::memory(const ui::SettingsMenu &menu, const MemoryReport &report) {
    menuFrame(menu.titleId(), false, false, true);
    ui::SettingsView(menu_, menuPalette_).memory(menu, report);
}
const ui::MenuPalette *ApplicationView::menuKeys() const {
    return menuContrast_ == MenuContrast::High && menu_ && !lv_obj_is_hidden(menu_) ? &menuPalette_ : nullptr;
}
} // namespace openosc
