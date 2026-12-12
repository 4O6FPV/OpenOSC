#include "openosc/decode/protocols/types.hpp"
#include "openosc/decode/table_text.hpp"
#include <unity.h>
#include <cstring>

using namespace openosc::decoding;

namespace {
ResultSet result;

void test_info_line_constant_width_across_digit_counts() {
    Settings s;
    s.protocol = Protocol::Uart;
    result.reset(RecordKey{1, 1, 0, 0, 1000, 1, false}, 0, Protocol::Uart);
    result.samples = result.processed = 1000;
    result.status = DecodeStatus::Done;
    DecodeEvent ev;
    ev.kind = protocols::UartData;
    for (int i = 0; i < 3; ++i) result.append(ev);

    TableText::Counters c1{98, 0, 0, true, false};      //  9.8r/s,   3ev, age 0s
    TableText::Counters c2{169, 12000, 0, true, false}; // 16.9r/s,  12ev, age12s
    TableText::Line l1{}, l2{};
    TableText::info(s, &result, nullptr, c1, l1);
    for (int i = 0; i < 9; ++i) result.append(ev);
    TableText::info(s, &result, nullptr, c2, l2);
    TEST_ASSERT_EQUAL_UINT(std::strlen(l1), std::strlen(l2));
    TEST_ASSERT_TRUE(std::strlen(l1) <= TableText::InfoWidth);
    TEST_ASSERT_NOT_NULL(std::strstr(l1, "cov100%"));
    TEST_ASSERT_NOT_NULL(std::strstr(l1, " 9.8r/s"));
    TEST_ASSERT_NOT_NULL(std::strstr(l2, "16.9r/s"));
}

void test_info_line_progress_percent_padded() {
    Settings s;
    s.protocol = Protocol::Uart;
    result.reset(RecordKey{1, 1, 0, 0, 1000, 1, false}, 0, Protocol::Uart);
    result.samples = 1000;
    result.processed = 50; // 5%
    TableText::Counters c{};
    TableText::Line l1{}, l2{};
    TableText::info(s, nullptr, &result, c, l1);
    result.processed = 950; // 95%
    TableText::info(s, nullptr, &result, c, l2);
    TEST_ASSERT_EQUAL_UINT(std::strlen(l1), std::strlen(l2));
    TEST_ASSERT_NOT_NULL(std::strstr(l1, "DEC   5%"));
    TEST_ASSERT_NOT_NULL(std::strstr(l2, "DEC  95%"));
}
} // namespace

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_info_line_constant_width_across_digit_counts);
    RUN_TEST(test_info_line_progress_percent_padded);
    return UNITY_END();
}
