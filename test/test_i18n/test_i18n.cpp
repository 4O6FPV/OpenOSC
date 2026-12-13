// The translation runtime (src/i18n) over the generated tables of locales/*.json.
#include "openosc/i18n/text.hpp"
#include "openosc/i18n/utf8.hpp"
#include <cstring>
#include <initializer_list>
#include <unity.h>

using namespace openosc;
using i18n::Variant;

void setUp() { i18n::select(i18n::English); }
void tearDown() { i18n::select(i18n::English); }

void test_languages_are_registered_in_their_own_names() {
    // locales/languages.json ships exactly these languages, in this menu order. Persian's name is
    // stored shaped (scripts/arabic_script.py): "فارسی" as its presentation forms.
    const char *const codes[] = {"en", "de", "zh-CN", "ru", "es", "uk", "fr", "sk", "it", "ko", "nl", "pl", "fa"};
    const char *const names[] = {"English", "Deutsch", "简体中文", "Русский", "Español", "Українська", "Français", "Slovenčina", "Italiano", "한국어", "Nederlands", "Polski", "ﻓﺎﺭﺳﯽ"};
    constexpr unsigned expected = sizeof codes / sizeof *codes;
    TEST_ASSERT_EQUAL_UINT(expected, i18n::GeneratedLanguageCount);
    TEST_ASSERT_EQUAL_UINT(i18n::LanguageCount, i18n::languageCount());
    for (uint8_t l = 0; l < expected; ++l) {
        TEST_ASSERT_EQUAL_STRING(codes[l], i18n::code(l));
        TEST_ASSERT_EQUAL_STRING(names[l], i18n::nativeName(l));
        TEST_ASSERT_EQUAL_UINT8(l, i18n::find(codes[l]));
    }
    TEST_ASSERT_EQUAL_UINT8(i18n::find("zh-CN"), i18n::find("ZH-cn")); // Settings keys are matched without case.
    TEST_ASSERT_EQUAL_UINT8(i18n::find("es"), i18n::find("ES"));
}

void test_unknown_language_falls_back_to_english() {
    TEST_ASSERT_EQUAL_UINT8(i18n::English, i18n::find("xx"));
    TEST_ASSERT_EQUAL_UINT8(i18n::English, i18n::find(""));
    TEST_ASSERT_EQUAL_UINT8(i18n::English, i18n::find(nullptr));
    TEST_ASSERT_FALSE(i18n::known("zz-ZZ"));  // A language this firmware does not have.
    TEST_ASSERT_FALSE(i18n::known("es-ES"));  // Codes are matched whole, never by prefix.
    for (const char *invented : {"qq", "qq-QQ", "x-old"}) { // Codes no catalog has: a settings file from elsewhere.
        TEST_ASSERT_FALSE(i18n::known(invented));
        TEST_ASSERT_EQUAL_UINT8(i18n::English, i18n::find(invented));
    }
    TEST_ASSERT_TRUE(i18n::known("es"));
    TEST_ASSERT_TRUE(i18n::known("ru"));
    TEST_ASSERT_FALSE(i18n::select(uint8_t(i18n::languageCount())));
    TEST_ASSERT_EQUAL_UINT8(i18n::English, i18n::language());
    TEST_ASSERT_EQUAL_STRING(tr(i18n::English, TextId::Back, Variant::Full), tr(250, TextId::Back, Variant::Full));
    TEST_ASSERT_EQUAL_STRING("", tr(TextId::Count));
}

void test_language_switching_changes_texts_and_revision() {
    const uint32_t before = i18n::revision();
    TEST_ASSERT_EQUAL_STRING("Back", tr(TextId::Back));
    TEST_ASSERT_TRUE(i18n::select(i18n::find("ru")));
    TEST_ASSERT_EQUAL_STRING("Назад", tr(TextId::Back));
    TEST_ASSERT_TRUE(i18n::select(i18n::find("zh-CN")));
    TEST_ASSERT_EQUAL_STRING("返回", tr(TextId::Back));
    TEST_ASSERT_TRUE(i18n::select(i18n::find("es")));
    TEST_ASSERT_EQUAL_STRING("Atrás", tr(TextId::Back));
    TEST_ASSERT_TRUE(i18n::select(i18n::find("uk")));
    TEST_ASSERT_EQUAL_STRING("Мова / Language", tr(TextId::SettingsLanguage));
    TEST_ASSERT_EQUAL_UINT32(before + 4, i18n::revision());
    TEST_ASSERT_TRUE(i18n::select(i18n::find("uk"))); // The same language: nothing to redraw.
    TEST_ASSERT_EQUAL_UINT32(before + 4, i18n::revision());
    TEST_ASSERT_TRUE(i18n::select(i18n::find("fr")));
    TEST_ASSERT_EQUAL_STRING("Retour", tr(TextId::Back));
    TEST_ASSERT_EQUAL_UINT32(before + 5, i18n::revision());
    TEST_ASSERT_TRUE(i18n::select(i18n::find("de")));
    TEST_ASSERT_EQUAL_STRING("Zurück", tr(TextId::Back));
    TEST_ASSERT_EQUAL_UINT32(before + 6, i18n::revision());
}

void test_every_text_of_every_language_is_valid_utf8_and_not_empty() {
    for (unsigned l = 0; l < i18n::languageCount(); ++l)
        for (unsigned id = 0; id < i18n::TextCount; ++id)
            for (auto v : {Variant::Full, Variant::Short, Variant::Compact}) {
                const char *text = tr(uint8_t(l), TextId(id), v);
                TEST_ASSERT_NOT_NULL(text);
                TEST_ASSERT_TRUE_MESSAGE(text[0] != 0, i18n::code(uint8_t(l)));
                TEST_ASSERT_TRUE_MESSAGE(utf8::valid(text), i18n::code(uint8_t(l)));
            }
}

// A variant a language does not give is the next longer one of that language.
void test_missing_variants_resolve_within_the_language() {
    for (unsigned l = 0; l < i18n::languageCount(); ++l)
        for (unsigned id = 0; id < i18n::TextCount; ++id) {
            const char *full = tr(uint8_t(l), TextId(id), Variant::Full);
            const char *shorter = tr(uint8_t(l), TextId(id), Variant::Short);
            const char *compact = tr(uint8_t(l), TextId(id), Variant::Compact);
            TEST_ASSERT_TRUE(shorter == full || std::strcmp(shorter, full));
            TEST_ASSERT_TRUE(compact == shorter || std::strcmp(compact, shorter));
        }
}

// The tables share bytes (scripts/i18n.py): equal variants are one pointer, a text equal to English's
// full text is English's own, and every text lies within its blob, NUL included.
bool within(const char *text, uint8_t language) {
    const auto &c = i18n::Catalogs[language];
    return text >= c.text && text + std::strlen(text) < c.text + c.textBytes;
}
void test_shared_texts_are_exact_and_in_their_tables() {
    TEST_ASSERT_EQUAL_STRING("CH1 clipped", tr(i18n::English, TextId::BodeClipCh1, Variant::Full));
    TEST_ASSERT_EQUAL_PTR(tr(i18n::English, TextId::BodeClipCh1, Variant::Full), tr(i18n::English, TextId::BodeClipCh1, Variant::Short));
    TEST_ASSERT_EQUAL_STRING("CH1 clip", tr(i18n::English, TextId::BodeClipCh1, Variant::Compact));
    const uint8_t ru = i18n::find("ru");
    TEST_ASSERT_EQUAL_STRING("CH1 ограничен", tr(ru, TextId::BodeClipCh1, Variant::Short));
    TEST_ASSERT_EQUAL_STRING("CH1 огр.", tr(ru, TextId::BodeClipCh1, Variant::Compact));
    unsigned english = 0;
    for (unsigned l = 0; l < i18n::languageCount(); ++l)
        for (unsigned id = 0; id < i18n::TextCount; ++id) {
            const char *full = tr(uint8_t(l), TextId(id), Variant::Full);
            const char *englishFull = tr(i18n::English, TextId(id), Variant::Full);
            if (l != i18n::English && !std::strcmp(full, englishFull)) {
                TEST_ASSERT_EQUAL_PTR(englishFull, full);
                ++english;
            }
            for (auto v : {Variant::Full, Variant::Short, Variant::Compact}) {
                const char *text = tr(uint8_t(l), TextId(id), v);
                TEST_ASSERT_TRUE_MESSAGE(within(text, uint8_t(l)) || within(text, i18n::English), i18n::code(uint8_t(l)));
            }
        }
    TEST_ASSERT_TRUE(english > 0);
}

void test_templates_reorder_arguments() {
    char out[32];
    const char *two[] = {"A", "B"};
    TEST_ASSERT_TRUE(i18n::expand(out, sizeof out, "{1} before {0}", two, 2));
    TEST_ASSERT_EQUAL_STRING("B before A", out);
    TEST_ASSERT_TRUE(i18n::expand(out, sizeof out, "{{literal}} {0}", two, 2));
    TEST_ASSERT_EQUAL_STRING("{literal} A", out);
    TEST_ASSERT_TRUE(i18n::expand(out, sizeof out, "{3} missing", two, 2)); // An argument not given: empty.
    TEST_ASSERT_EQUAL_STRING(" missing", out);
}

void test_templates_truncate_on_a_code_point() {
    char out[8];
    const char *one[] = {"测试测试"}; // 12 bytes.
    TEST_ASSERT_FALSE(i18n::expand(out, sizeof out, "x{0}", one, 1));
    TEST_ASSERT_EQUAL_STRING("x测试", out); // 7 bytes: the third ideograph does not fit whole.
    TEST_ASSERT_TRUE(utf8::valid(out));
}

void test_utf8_boundaries() {
    const char *text = "AЖ测";  // 1 + 2 + 3 bytes.
    TEST_ASSERT_EQUAL_size_t(6, std::strlen(text));
    TEST_ASSERT_EQUAL_size_t(3, utf8::codePoints(text));
    TEST_ASSERT_EQUAL_size_t(1, utf8::boundary(text, 6, 2));
    TEST_ASSERT_EQUAL_size_t(3, utf8::boundary(text, 6, 3));
    TEST_ASSERT_EQUAL_size_t(3, utf8::boundary(text, 6, 5));
    TEST_ASSERT_EQUAL_size_t(6, utf8::boundary(text, 6, 6));
    char small[4];
    TEST_ASSERT_FALSE(utf8::copy(small, sizeof small, text));
    TEST_ASSERT_EQUAL_STRING("AЖ", small);
    char none[1];
    TEST_ASSERT_FALSE(utf8::copy(none, sizeof none, text));
    TEST_ASSERT_EQUAL_STRING("", none);
    TEST_ASSERT_TRUE(utf8::copy(small, sizeof small, "abc"));
}

void test_utf8_validation() {
    TEST_ASSERT_TRUE(utf8::valid("Ω µ °C 简体"));
    TEST_ASSERT_FALSE(utf8::valid("\xC3"));             // Cut sequence.
    TEST_ASSERT_FALSE(utf8::valid("\xC0\xAF"));         // Overlong.
    TEST_ASSERT_FALSE(utf8::valid("\xED\xA0\x80"));     // Surrogate.
    TEST_ASSERT_FALSE(utf8::valid("\xF4\x90\x80\x80")); // Past U+10FFFF.
    TEST_ASSERT_FALSE(utf8::valid("\x80"));
    unsigned bytes = 0;
    TEST_ASSERT_EQUAL_HEX32(0x6D4B, utf8::decode("测", bytes));
    TEST_ASSERT_EQUAL_UINT(3, bytes);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_languages_are_registered_in_their_own_names);
    RUN_TEST(test_unknown_language_falls_back_to_english);
    RUN_TEST(test_language_switching_changes_texts_and_revision);
    RUN_TEST(test_every_text_of_every_language_is_valid_utf8_and_not_empty);
    RUN_TEST(test_missing_variants_resolve_within_the_language);
    RUN_TEST(test_shared_texts_are_exact_and_in_their_tables);
    RUN_TEST(test_templates_reorder_arguments);
    RUN_TEST(test_templates_truncate_on_a_code_point);
    RUN_TEST(test_utf8_boundaries);
    RUN_TEST(test_utf8_validation);
    return UNITY_END();
}
