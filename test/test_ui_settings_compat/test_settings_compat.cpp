// Round-trip the loop extension while preserving the base function used by older firmware.
#include "openosc/measurement/dmm/function.hpp"
#include "openosc/settings/preferences_json.hpp"
#include <cstring>
#include <string>
#include <unity.h>

using namespace openosc;

namespace {
char buffer[32768];

// A file with values away from the defaults, so the test sees that they were kept.
Preferences changed() {
    Preferences prefs;
    prefs.brightness = 33;
    prefs.meter.face = 2;
    prefs.meterFunction = 2; // resistance
    prefs.meter.rangeFunction = 2;
    return prefs;
}
std::string encode(const Preferences &prefs) {
    const size_t bytes = PreferencesJson::encode(prefs, buffer, sizeof buffer);
    TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
    return std::string(buffer, bytes);
}
Preferences parse(const std::string &json) {
    Preferences prefs;
    TEST_ASSERT_TRUE_MESSAGE(PreferencesJson::parse(json.data(), json.size(), prefs), "settings refused");
    TEST_ASSERT_TRUE(prefs.valid());
    return prefs;
}
std::string replaced(std::string json, const std::string &from, const std::string &to) {
    const auto at = json.find(from);
    TEST_ASSERT_TRUE_MESSAGE(at != std::string::npos, from.c_str());
    return json.replace(at, from.size(), to);
}
void assertKept(const Preferences &read) {
    TEST_ASSERT_EQUAL_UINT32(33, read.brightness);
    TEST_ASSERT_EQUAL_UINT32(2, read.meter.face);
}
} // namespace

void setUp() {}
void tearDown() {}

void test_unknown_base_function_is_rejected() {
    Preferences prefs;
    const auto json = replaced(encode(changed()), "\"function\": \"resistance\"", "\"function\": \"bad_function\"");
    TEST_ASSERT_FALSE(PreferencesJson::parse(json.data(), json.size(), prefs));
}

void test_stale_extension_cannot_override_the_base_function() {
    auto prefs = changed();
    prefs.meterFunction = unsigned(dmm::Function::CurrentLoop);
    const auto json = encode(prefs);
    const auto edited = parse(replaced(json, "milliamps_dc", "resistance"));
    assertKept(edited);
    TEST_ASSERT_EQUAL_UINT32(2, edited.meterFunction);
    const auto newer = parse(replaced(json, "current_loop", "future_view"));
    TEST_ASSERT_EQUAL_UINT32(unsigned(dmm::Function::MilliampsDc), newer.meterFunction);
}

// The 4-20 mA loop (GitHub #276) is written as mA DC, the input it reads, which builds before it have,
// and exactly under the *_exact keys they ignore: they read the file and open in mA DC.
void test_current_loop_is_written_for_older_builds() {
    const unsigned loop = unsigned(dmm::Function::CurrentLoop), milliamps = unsigned(dmm::Function::MilliampsDc);
    Preferences prefs = changed();
    prefs.meterFunction = loop;
    prefs.meter.rangeFunction = loop;
    const auto json = encode(prefs);
    TEST_ASSERT_TRUE(json.find("\"function\": \"milliamps_dc\"") != std::string::npos);
    TEST_ASSERT_TRUE(json.find("\"function_exact\": \"current_loop\"") != std::string::npos);
    TEST_ASSERT_TRUE(json.find("\"range_function\": \"milliamps_dc\"") != std::string::npos);
    TEST_ASSERT_TRUE(json.find("\"range_function_exact\": \"current_loop\"") != std::string::npos);
    const auto read = parse(json);
    assertKept(read);
    TEST_ASSERT_EQUAL_UINT32(loop, read.meterFunction);
    TEST_ASSERT_EQUAL_UINT32(loop, read.meter.rangeFunction);
    // Without the exact keys (what an older build takes from it): mA DC.
    const auto older = parse(replaced(replaced(json, "\"function_exact\": \"current_loop\"", "\"function_exact_\": 0"),
                                      "\"range_function_exact\": \"current_loop\"", "\"range_function_exact_\": 0"));
    TEST_ASSERT_EQUAL_UINT32(milliamps, older.meterFunction);
    TEST_ASSERT_EQUAL_UINT32(milliamps, older.meter.rangeFunction);
    // Other functions: the plain key alone, as before.
    const auto plain = encode(changed());
    TEST_ASSERT_TRUE(plain.find("_exact") == std::string::npos);
    // Files of the first prototypes ("function": "current_loop") still read.
    const auto proto = parse(replaced(encode(changed()), "\"function\": \"resistance\"", "\"function\": \"current_loop\""));
    TEST_ASSERT_EQUAL_UINT32(loop, proto.meterFunction);
}

void test_wrong_type_still_refuses_the_file() {
    Preferences prefs;
    const auto json = replaced(encode(changed()), "\"function\": \"resistance\"", "\"function\": 7");
    TEST_ASSERT_FALSE(PreferencesJson::parse(json.data(), json.size(), prefs));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_unknown_base_function_is_rejected);
    RUN_TEST(test_stale_extension_cannot_override_the_base_function);
    RUN_TEST(test_current_loop_is_written_for_older_builds);
    RUN_TEST(test_wrong_type_still_refuses_the_file);
    return UNITY_END();
}
