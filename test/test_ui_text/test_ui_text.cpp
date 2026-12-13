// Translated text on LVGL's own layout, with the firmware's fonts (env:native_ui):
// - every character of every language and version is drawn by each localized face or its fallbacks;
// - UTF-8 measurement equals the glyph advances LVGL lays out (fallback fonts included);
// - a Short or Compact version is never wider than the version before it;
// - the choice of a version and face (TextFit): nominal face first, then smaller, wrap, ellipsis,
//   never an ellipsis for critical text; a label gets the chosen text, face and long mode;
// - switching the language changes what a TextId resolves to, with English for an unknown language.
#include "openosc/i18n/text.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/ui/components/text_fit.hpp"
#include "openosc/ui/fonts.hpp"
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <unity.h>

using namespace openosc;
using openosc::ui::TextCandidates;
using openosc::ui::TextChoice;
using openosc::ui::TextFit;
using openosc::ui::TextPolicy;

namespace {
// config/fonts.json "localized.faces": the fonts translated text is drawn in.
struct Face { const char *name; const lv_font_t *font; };
const Face Faces[] = {{"ui_11c", &openosc_ui_11c}, {"ui_12", &openosc_ui_12},     {"ui_14", &openosc_ui_14},
                      {"ui_24", &openosc_ui_24},   {"mono_12", &openosc_mono_12}, {"mono_14", &openosc_mono_14},
                      {"mono_24", &openosc_mono_24}};
constexpr i18n::Variant Variants[] = {i18n::Variant::Full, i18n::Variant::Short, i18n::Variant::Compact};
lv_display_t *display;
uint16_t pixels[320 * 40];

} // namespace

void setUp() {}
void tearDown() {}

void test_every_character_has_a_glyph() {
    unsigned checked = 0;
    for (unsigned l = 0; l < i18n::languageCount(); ++l)
        for (unsigned id = 0; id < unsigned(TextId::Count); ++id)
            for (auto variant : Variants) {
                const char *text = i18n::tr(uint8_t(l), TextId(id), variant);
                for (const char *p = text; *p;) {
                    unsigned bytes = 0;
                    const uint32_t code = utf8::decode(p, bytes);
                    p += bytes;
                    if (code == '\n') continue;
                    for (const auto &face : Faces) {
                        lv_font_glyph_dsc_t glyph;
                        const bool found = lv_font_get_glyph_dsc(face.font, &glyph, code, 0) && glyph.resolved_font;
                        if (!found) {
                            char message[160];
                            std::snprintf(message, sizeof message, "%s: U+%04X of %s text %u has no glyph (scripts/build_fonts.py)",
                                          face.name, unsigned(code), i18n::code(uint8_t(l)), id);
                            TEST_FAIL_MESSAGE(message);
                        }
                        ++checked;
                    }
                }
            }
    TEST_ASSERT_GREATER_THAN_UINT(100000, checked);
}

void test_measurement_is_utf8_glyph_advances() {
    // The texts' own glyphs: Latin, Cyrillic, ideographs and symbols, each through its fallback chain.
    const char *samples[] = {"Range 25 V", "Ёмкость", "Частота дискретизации", "采样率", "触发模式 Trigger", "µΩ°±", "↓"};
    for (const char *text : samples)
        for (const auto &face : Faces) {
            int sum = 0;
            for (const char *p = text; *p;) {
                unsigned bytes = 0;
                lv_font_glyph_dsc_t glyph;
                if (lv_font_get_glyph_dsc(face.font, &glyph, utf8::decode(p, bytes), 0)) sum += glyph.adv_w;
                p += bytes;
            }
            TEST_ASSERT_EQUAL_INT_MESSAGE(sum, TextFit::width(text, face.font), face.name);
        }
    lv_font_glyph_dsc_t glyph;
    TEST_ASSERT_TRUE(lv_font_get_glyph_dsc(&openosc_ui_14, &glyph, 0x89E6, 0)); // 触
    TEST_ASSERT_EQUAL_PTR(&openosc_cjk_14, glyph.resolved_font);
    TEST_ASSERT_TRUE(lv_font_get_glyph_dsc(&openosc_ui_12, &glyph, 0x2193, 0)); // ↓
    TEST_ASSERT_EQUAL_PTR(&openosc_arrows_12, glyph.resolved_font);
    TEST_ASSERT_TRUE(lv_font_get_glyph_dsc(&openosc_ui_12, &glyph, 0x8BBE, 0)); // 设: ui_12 -> arrows_12 -> cjk_12.
    TEST_ASSERT_EQUAL_PTR(&openosc_cjk_12, glyph.resolved_font);
    TEST_ASSERT_TRUE(lv_font_get_glyph_dsc(&openosc_ui_12, &glyph, 0xC124, 0)); // 설: ui_12 -> arrows_12 -> cjk_12 -> hangul_12.
    TEST_ASSERT_EQUAL_PTR(&openosc_hangul_12, glyph.resolved_font);
    TEST_ASSERT_TRUE(lv_font_get_glyph_dsc(&openosc_ui_24, &glyph, 0xC124, 0)); // 설: ui_24 -> cjk_24 -> hangul_24.
    TEST_ASSERT_EQUAL_PTR(&openosc_hangul_24, glyph.resolved_font);
}

void test_shorter_versions_are_not_wider() {
    for (unsigned l = 0; l < i18n::languageCount(); ++l)
        for (unsigned id = 0; id < unsigned(TextId::Count); ++id) {
            int previous = TextFit::width(i18n::tr(uint8_t(l), TextId(id), i18n::Variant::Full), &openosc_ui_12);
            for (auto variant : {i18n::Variant::Short, i18n::Variant::Compact}) {
                const int width = TextFit::width(i18n::tr(uint8_t(l), TextId(id), variant), &openosc_ui_12);
                if (width > previous) {
                    char message[160];
                    std::snprintf(message, sizeof message, "%s text %u: version %u is %d px, wider than the one before (%d px)",
                                  i18n::code(uint8_t(l)), id, unsigned(variant), width, previous);
                    TEST_FAIL_MESSAGE(message);
                }
                previous = width;
            }
        }
}

void test_choice_order() {
    TEST_ASSERT_TRUE(i18n::select(i18n::find("ru")));
    const auto candidates = TextCandidates::of(TextId::SettingsScopeCalibration);
    TEST_ASSERT_EQUAL_UINT(2, candidates.count);
    const auto policy = TextPolicy::faces(&openosc_ui_14, &openosc_ui_12, true);
    const int full = TextFit::width(candidates.text[0], &openosc_ui_14), shorter = TextFit::width(candidates.text[1], &openosc_ui_14);
    TEST_ASSERT_LESS_THAN_INT(full, shorter);
    auto choice = TextFit::choose(candidates, policy, full, 18);
    TEST_ASSERT_TRUE(choice.fits());
    TEST_ASSERT_EQUAL_UINT(unsigned(i18n::Variant::Full), choice.variant);
    TEST_ASSERT_EQUAL_PTR(&openosc_ui_14, choice.font);
    choice = TextFit::choose(candidates, policy, shorter, 18); // Short in the nominal face before a smaller face.
    TEST_ASSERT_EQUAL_UINT(unsigned(i18n::Variant::Short), choice.variant);
    TEST_ASSERT_EQUAL_PTR(&openosc_ui_14, choice.font);
    const int smallest = TextFit::width(candidates.text[1], &openosc_ui_12);
    choice = TextFit::choose(candidates, policy, smallest, 18);
    TEST_ASSERT_TRUE(choice.fits());
    TEST_ASSERT_EQUAL_PTR(&openosc_ui_12, choice.font);
    choice = TextFit::choose(candidates, policy, smallest - 1, 18);
    TEST_ASSERT_EQUAL(TextChoice::Outcome::Ellipsis, choice.outcome);
    auto critical = policy;
    critical.critical = true; // A reading, unit, warning or setting: reported, never cut.
    TEST_ASSERT_EQUAL(TextChoice::Outcome::Overflow, TextFit::choose(candidates, critical, smallest - 1, 18).outcome);
    auto wrapping = TextPolicy::single(&openosc_ui_12);
    wrapping.wrap = true;
    const auto lines = TextFit::choose(TextCandidates::of("Частота дискретизации снижена до 12.5 MS/s"), wrapping, 150, 40);
    TEST_ASSERT_EQUAL(TextChoice::Outcome::Wrapped, lines.outcome);
    TEST_ASSERT_LESS_OR_EQUAL_INT(40, lines.height);
    TEST_ASSERT_GREATER_THAN_INT(int(lv_font_get_line_height(&openosc_ui_12)), lines.height);
    TEST_ASSERT_EQUAL_UINT(1, TextCandidates::of("12.5 MS/s").count); // A run-time text has one version.
    i18n::select(i18n::English);
}

void test_apply_to_label() {
    auto *label = lv_label_create(lv_screen_active());
    TextChoice choice{"Ожид. размах", &openosc_ui_12, uint8_t(i18n::Variant::Short), 1, 0, 0, TextChoice::Outcome::Fits};
    TextFit::apply(label, choice);
    TEST_ASSERT_EQUAL_STRING("Ожид. размах", lv_label_get_text(label));
    TEST_ASSERT_EQUAL_PTR(&openosc_ui_12, lv_obj_get_style_text_font(label, LV_PART_MAIN));
    TEST_ASSERT_EQUAL(LV_LABEL_LONG_MODE_CLIP, lv_label_get_long_mode(label));
    choice.outcome = TextChoice::Outcome::Ellipsis;
    TextFit::apply(label, choice);
    TEST_ASSERT_EQUAL(LV_LABEL_LONG_MODE_DOTS, lv_label_get_long_mode(label));
    choice.outcome = TextChoice::Outcome::Wrapped;
    TextFit::apply(label, choice);
    TEST_ASSERT_EQUAL(LV_LABEL_LONG_MODE_WRAP, lv_label_get_long_mode(label));
    lv_obj_delete(label);
}

void test_language_switch() {
    const uint8_t zh = i18n::find("zh-CN");
    TEST_ASSERT_TRUE(i18n::select(zh));
    TEST_ASSERT_EQUAL_STRING(i18n::tr(zh, TextId::PageDisplay, i18n::Variant::Full), TextCandidates::of(TextId::PageDisplay).text[0]);
    TEST_ASSERT_FALSE(i18n::select(uint8_t(i18n::languageCount()))); // An unknown language: refused, the current kept.
    TEST_ASSERT_EQUAL_UINT8(zh, i18n::language());
    TEST_ASSERT_EQUAL_UINT8(i18n::English, i18n::find("xx"));
    TEST_ASSERT_TRUE(i18n::select(i18n::English));
    TEST_ASSERT_EQUAL_STRING("DISPLAY", TextCandidates::of(TextId::PageDisplay).text[0]);
}

int main() {
    lv_init();
    display = lv_display_create(320, 240);
    lv_display_set_buffers(display, pixels, nullptr, sizeof pixels, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, [](lv_display_t *d, const lv_area_t *, uint8_t *) { lv_display_flush_ready(d); });
    UNITY_BEGIN();
    RUN_TEST(test_every_character_has_a_glyph);
    RUN_TEST(test_measurement_is_utf8_glyph_advances);
    RUN_TEST(test_shorter_versions_are_not_wider);
    RUN_TEST(test_choice_order);
    RUN_TEST(test_apply_to_label);
    RUN_TEST(test_language_switch);
    return UNITY_END();
}
