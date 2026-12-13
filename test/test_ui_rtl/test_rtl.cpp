// Right-to-left text (Persian) on LVGL's bidi pass, with the generated catalog and fonts (env:native_ui):
// - the catalog stores Persian shaped: no base letter or joiner reaches a label or a raw draw;
// - a value written into a placeholder (a time) keeps its digit groups in order inside the sentence;
// - a text's direction follows its letters (TextDirection): English and numbers stay as before;
// - the presentation forms come from the Arabic subsets at the end of each face's fallback chain.
#include "openosc/i18n/text.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/ui/fonts.hpp"
#include "openosc/ui/text_direction.hpp"
#include "src/misc/lv_bidi_private.h"
#include <cstring>
#include <string>
#include <unity.h>

using namespace openosc;

namespace {
lv_display_t *display;
uint16_t pixels[320 * 40];
uint8_t persian;

// The visual order LVGL draws a one-line text in.
std::string visual(const char *text, lv_base_dir_t direction = LV_BASE_DIR_AUTO) {
    std::string out(std::strlen(text) + 1, '\0');
    if (direction == LV_BASE_DIR_AUTO) direction = lv_bidi_detect_base_dir(text);
    lv_bidi_process_paragraph(text, out.data(), uint32_t(std::strlen(text)), direction, nullptr, 0);
    out.resize(std::strlen(text));
    return out;
}

bool arabicBlock(uint32_t c) { return c >= 0x0600 && c <= 0x06FF; }
} // namespace

void setUp() {}
void tearDown() { i18n::select(i18n::English); }

void test_persian_is_stored_shaped() {
    unsigned texts = 0, forms = 0;
    for (unsigned id = 0; id < unsigned(TextId::Count); ++id)
        for (auto variant : {i18n::Variant::Full, i18n::Variant::Short, i18n::Variant::Compact}) {
            const char *text = i18n::tr(persian, TextId(id), variant);
            for (const char *at = text; *at;) {
                unsigned bytes = 0;
                const uint32_t c = utf8::decode(at, bytes);
                at += bytes ? bytes : 1;
                if (c == 0x200C || c == 0x200D) TEST_FAIL_MESSAGE(text); // Joiners only steer the shaping.
                if (arabicBlock(c) && c != 0x060C && c != 0x061B && c != 0x061F) TEST_FAIL_MESSAGE(text); // A base letter.
                forms += c >= 0xFB50 && c <= 0xFEFF;
            }
            ++texts;
        }
    TEST_ASSERT_GREATER_THAN_UINT(1000, forms);
    TEST_ASSERT_EQUAL_UINT(unsigned(TextId::Count) * 3, texts);
}

void test_placeholder_values_keep_their_order() {
    TEST_ASSERT_TRUE(i18n::select(persian));
    char uptime[64];
    TEST_ASSERT_TRUE(i18n::format<TextId::Uptime>(uptime, sizeof uptime, "00:04:43"));
    const auto shown = visual(uptime);
    TEST_ASSERT_EQUAL(LV_BASE_DIR_RTL, lv_bidi_detect_base_dir(uptime));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, shown.find("00:04:43")); // Hours left, seconds right.
    // The sentence reads right to left: the word ("on") is right of the time it introduces.
    TEST_ASSERT_LESS_THAN(shown.find("\xEF\xBB"), shown.find("00:04:43"));
    // Without the marks the catalog puts around the placeholder, LVGL lays the groups out right to left.
    const std::string bare = std::string(i18n::tr(persian, TextId::Uptime, i18n::Variant::Full)).substr(0, 12) + " 00:04:43";
    TEST_ASSERT_NOT_EQUAL(std::string::npos, visual(bare.c_str()).find("43:04:00"));
    char range[96];
    TEST_ASSERT_TRUE(i18n::format<TextId::MsgTypeJunction>(range, sizeof range, "K", "-20", "85"));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, visual(range).find("-20\xE2\x80\x8E..\xE2\x80\x8E" "85"));
}

// A signal reading (Wireless Module RSSI) beside a Persian word keeps its sign before its digits
// and its unit after them, as the Wireless Module page and the network list show it.
void test_signal_readings_keep_their_sign() {
    TEST_ASSERT_TRUE(i18n::select(persian));
    char value[96];
    TEST_ASSERT_TRUE(i18n::format<TextId::CompanionSignalValue>(value, sizeof value, i18n::Integer(-68),
                                                                 i18n::tr(persian, TextId::CompanionSignalGood, i18n::Variant::Full)));
    TEST_ASSERT_EQUAL(LV_BASE_DIR_RTL, lv_bidi_detect_base_dir(value));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, visual(value).find("-68 dBm"), visual(value).c_str());
    char network[96];
    TEST_ASSERT_TRUE(i18n::format<TextId::CompanionNetworkSignal>(network, sizeof network,
                                                                   i18n::tr(persian, TextId::CompanionSecured, i18n::Variant::Full), i18n::Integer(-68)));
    TEST_ASSERT_EQUAL(LV_BASE_DIR_RTL, lv_bidi_detect_base_dir(network));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, visual(network).find("-68 dBm"), visual(network).c_str());
}

// A negative junction temperature, a session's clock duration and band, and a progress percentage
// beside Persian words keep their sign, unit and time groups in order, with the arguments the Meter,
// session and gain calibration pages pass.
void test_readings_and_durations_keep_their_order() {
    TEST_ASSERT_TRUE(i18n::select(persian));
    const char *live = i18n::tr(persian, TextId::JunctionLive, i18n::Variant::Full);
    char junction[96];
    TEST_ASSERT_TRUE(i18n::format<TextId::JunctionValue>(junction, sizeof junction, live, "-12.5"));
    TEST_ASSERT_EQUAL(LV_BASE_DIR_RTL, lv_bidi_detect_base_dir(junction));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, visual(junction).find("-12.5 °C"), visual(junction).c_str());
    const char *span = "00:04:43"; // MeterLogProperties::clock() of 283 s.
    const char *mode = i18n::tr(persian, TextId::LogInterval, i18n::Variant::Full); // modeName(Interval).
    char session[96];
    TEST_ASSERT_TRUE(i18n::format<TextId::SessionModeSpan>(session, sizeof session, mode, span));
    TEST_ASSERT_EQUAL(LV_BASE_DIR_RTL, lv_bidi_detect_base_dir(session));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, visual(session).find("00:04:43"), visual(session).c_str());
    char summary[160];
    TEST_ASSERT_TRUE(i18n::format<TextId::LogSummary>(summary, sizeof summary, mode, "1 s", // MeterLogProperties::span(1).
                                                      i18n::tr(persian, TextId::FunctionResistance, i18n::Variant::Full), span));
    TEST_ASSERT_EQUAL(LV_BASE_DIR_RTL, lv_bidi_detect_base_dir(summary));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, visual(summary).find("00:04:43"), visual(summary).c_str());
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, visual(summary).find("1 s"), visual(summary).c_str());
    TEST_ASSERT_TRUE(i18n::format<TextId::LogSummary>(summary, sizeof summary, i18n::tr(persian, TextId::LogEvent, i18n::Variant::Full),
                                                      "5.0 %", i18n::tr(persian, TextId::FunctionResistance, i18n::Variant::Full), span));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, visual(summary).find("5.0 %"), visual(summary).c_str()); // MeterLogProperties::percent(50).
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, visual(summary).find("00:04:43"), visual(summary).c_str());
    char progress[64]; // Gain calibration progress.
    TEST_ASSERT_TRUE(i18n::format<TextId::GainPhasePercent>(progress, sizeof progress,
                                                           i18n::tr(persian, TextId::GainGround, i18n::Variant::Full), i18n::Integer(45)));
    TEST_ASSERT_NOT_EQUAL_MESSAGE(std::string::npos, visual(progress).find("45%"), visual(progress).c_str());
}

void test_left_to_right_texts_are_unchanged() {
    for (const char *text : {"Up 00:04:43", "-12.5 mV", "CH1 10:1", "Частота 50 Hz", "简体中文 12:30", "(1/3) 25%"})
        TEST_ASSERT_EQUAL_STRING(text, visual(text).c_str());
    lv_draw_label_dsc_t descriptor;
    ui::TextDirection::init(descriptor);
    TEST_ASSERT_EQUAL(LV_BASE_DIR_AUTO, descriptor.bidi_dir);
    auto *parent = lv_obj_create(lv_screen_active());
    ui::TextDirection::follow(parent);
    auto *label = lv_label_create(parent);
    TEST_ASSERT_EQUAL(LV_BASE_DIR_AUTO, lv_obj_get_style_base_dir(label, LV_PART_MAIN)); // Inherited.
    lv_obj_delete(parent);
}

void test_presentation_forms_come_from_the_arabic_subsets() {
    lv_font_glyph_dsc_t glyph;
    TEST_ASSERT_TRUE(lv_font_get_glyph_dsc(&openosc_ui_12, &glyph, 0xFEB3, 0)); // seen, initial
    TEST_ASSERT_EQUAL_PTR(&openosc_arabic_12, glyph.resolved_font);
    TEST_ASSERT_TRUE(lv_font_get_glyph_dsc(&openosc_mono_14, &glyph, 0xFBFD, 0)); // Farsi yeh, final
    TEST_ASSERT_EQUAL_PTR(&openosc_arabic_14, glyph.resolved_font);
    TEST_ASSERT_TRUE(lv_font_get_glyph_dsc(&openosc_ui_24, &glyph, 0xFEFB, 0)); // lam-alef
    TEST_ASSERT_EQUAL_PTR(&openosc_arabic_24, glyph.resolved_font);
    for (const lv_font_t *face : {&openosc_ui_11c, &openosc_ui_12, &openosc_ui_14, &openosc_ui_24, &openosc_mono_12,
                                  &openosc_mono_14, &openosc_mono_24}) {
        TEST_ASSERT_TRUE(lv_font_get_glyph_dsc(face, &glyph, 0x200E, 0)); // The mark: a glyph, no advance.
        TEST_ASSERT_EQUAL_UINT(0, glyph.adv_w);
    }
}

int main() {
    lv_init();
    display = lv_display_create(320, 240);
    lv_display_set_buffers(display, pixels, nullptr, sizeof pixels, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, [](lv_display_t *d, const lv_area_t *, uint8_t *) { lv_display_flush_ready(d); });
    persian = i18n::find("fa");
    UNITY_BEGIN();
    RUN_TEST(test_persian_is_stored_shaped);
    RUN_TEST(test_placeholder_values_keep_their_order);
    RUN_TEST(test_signal_readings_keep_their_sign);
    RUN_TEST(test_readings_and_durations_keep_their_order);
    RUN_TEST(test_left_to_right_texts_are_unchanged);
    RUN_TEST(test_presentation_forms_come_from_the_arabic_subsets);
    return UNITY_END();
}
