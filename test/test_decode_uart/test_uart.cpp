// UART decoder (src/decode/protocols/uart.cpp) on synthetic lines: 1 MS/s, 100 kBd, 10 points a bit.
#include "openosc/decode/protocols/uart.hpp"
#include "openosc/decode/settings.hpp"
#include "openosc/decode/table_history.hpp"
#include "openosc/decode/table_text.hpp"
#include <cstring>
#include <memory>
#include <unity.h>
#include <vector>

using namespace openosc;
using namespace openosc::decoding;
using namespace openosc::decoding::protocols;

namespace {
constexpr uint32_t PointsPerBit = 10;
const Rational Fs{1000000, 1};
ResultSet result;

// A line idling at mark; each call appends bits (LSB first data) at PointsPerBit points each.
struct Line {
    std::vector<uint8_t> levels;
    void hold(int level, uint32_t bits) { levels.insert(levels.end(), bits * PointsPerBit, uint8_t(level)); }
    void character(uint16_t value, unsigned dataBits, int parityBit, int stopLevel) {
        hold(0, 1);
        for (unsigned i = 0; i < dataBits; ++i) hold((value >> i) & 1, 1);
        if (parityBit >= 0) hold(parityBit, 1);
        hold(stopLevel, 1);
    }
    std::vector<Transition> transitions() const {
        std::vector<Transition> out;
        for (uint32_t i = 1; i < levels.size(); ++i)
            if (levels[i] != levels[i - 1]) out.push_back({i, levels[i], 0});
        return out;
    }
};

void decode(const Line &line, const UartOptions &options) {
    UartDecoder decoder;
    TEST_ASSERT_TRUE(decoder.configure(options, Fs));
    result.reset(RecordKey{}, 0, Protocol::Uart);
    decoder.start(result, line.levels.front());
    const auto t = line.transitions();
    decoder.feed(t.data(), unsigned(t.size()), result);
    decoder.finish(uint32_t(line.levels.size()), result);
}

UartOptions options8N1() {
    UartOptions o;
    o.baud = 100000;
    return o;
}
} // namespace

void setUp() {}
void tearDown() {}

void test_byte_0x55_8n1() {
    Line line;
    line.hold(1, 30); // More than a whole frame of idle: the phase is known.
    line.character(0x55, 8, -1, 1);
    line.hold(1, 40);
    decode(line, options8N1());
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    const auto &e = result.event(0);
    TEST_ASSERT_EQUAL_HEX8(UartData, e.kind);
    TEST_ASSERT_EQUAL_UINT8(1, e.count);
    TEST_ASSERT_EQUAL_HEX8(0x55, *result.pool(e.payload));
    TEST_ASSERT_EQUAL_UINT32(30 * PointsPerBit, e.first);
    TEST_ASSERT_EQUAL_HEX16(0, e.flags & (ErrorFlags | Ambiguous));
}

void test_close_characters_form_one_event() {
    Line line;
    line.hold(1, 30);
    line.character(0x41, 8, -1, 1);
    line.hold(1, 2);
    line.character(0xA3, 8, -1, 1);
    line.hold(1, 40);
    decode(line, options8N1());
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    const auto &e = result.event(0);
    TEST_ASSERT_EQUAL_UINT8(2, e.count);
    TEST_ASSERT_EQUAL_HEX8(0x41, result.pool(e.payload)[0]);
    TEST_ASSERT_EQUAL_HEX8(0xA3, result.pool(e.payload)[1]);
}

void test_grouped_nine_bit_characters_keep_their_own_intervals() {
    Line line;
    line.hold(1, 30);
    line.character(0x155, 9, -1, 1);
    line.hold(1, 2);
    line.character(0x031, 9, -1, 1);
    line.hold(1, 6);
    line.character(0x1A3, 9, -1, 1);
    line.hold(1, 40);
    auto options = options8N1();
    options.format.dataBits = 9;
    decode(line, options);
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    auto &e = result.event(0);
    TEST_ASSERT_EQUAL_UINT8(3, e.count);
    const uint8_t values[] = {0x55, 0x01, 0x31, 0x00, 0xA3, 0x01};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(values, result.pool(e.payload), sizeof values);
    // DecodeJob moves the event from the first settled sample to the record's coordinates.
    e.first += 17; e.last += 17;
    const uint32_t starts[] = {317, 447, 617};
    for (unsigned i = 0; i < e.count; ++i) {
        uint32_t first = 0, last = 0;
        TEST_ASSERT_TRUE(result.uartCharacter(e, i, first, last));
        TEST_ASSERT_EQUAL_UINT32(starts[i], first);
        TEST_ASSERT_EQUAL_UINT32(starts[i] + 110, last);
    }
    uint32_t first = 0, last = 0;
    TEST_ASSERT_FALSE(result.uartCharacter(e, e.count, first, last));
}

void test_uart_payload_can_reclaim_timing_storage() {
    const auto stream = [](unsigned characters) {
        Line line;
        line.hold(1, 30);
        for (unsigned i = 0; i < characters; ++i) line.character(i % 256, 8, -1, 1);
        line.hold(1, 40);
        return line;
    };
    decode(stream(1500), options8N1());
    uint32_t first = 0, last = 0;
    TEST_ASSERT_TRUE(result.uartCharacter(result.event(0), 1, first, last));
    TEST_ASSERT_EQUAL_UINT32(400, first);
    TEST_ASSERT_TRUE(result.uartCharacter(result.event(1), 254, first, last));
    TEST_ASSERT_EQUAL_UINT32(51200, first);
    // Group 2 stored every START before later payload grew into the lower part of its timing range.
    const auto &overwritten = result.event(2);
    TEST_ASSERT_EQUAL_UINT8(overwritten.count - 1, overwritten.uartStarts);
    TEST_ASSERT_FALSE(result.uartCharacter(overwritten, 0, first, last));
    TEST_ASSERT_FALSE(result.uartCharacter(overwritten, overwritten.count - 1, first, last));
    TEST_ASSERT_FALSE(result.uartCharacter(result.event(result.count() - 1), 1, first, last));

    decode(stream(ResultSet::Pool), options8N1());
    unsigned stored = 0;
    for (unsigned i = 0; i < result.count(); ++i) {
        const auto &e = result.event(i);
        TEST_ASSERT_FALSE(result.uartCharacter(e, 0, first, last));
        for (unsigned j = 0; j < e.count; ++j)
            TEST_ASSERT_EQUAL_HEX8(uint8_t(stored++), result.pool(e.payload)[j]);
    }
    TEST_ASSERT_EQUAL_UINT(ResultSet::Pool, stored);
    TEST_ASSERT_EQUAL_UINT(0, result.lost());
}

void test_stop_bit_at_space_is_framing_error() {
    Line line;
    line.hold(1, 30);
    line.character(0x55, 8, -1, 0);
    line.hold(1, 40);
    decode(line, options8N1());
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    TEST_ASSERT_EQUAL_HEX8(UartData, result.event(0).kind);
    TEST_ASSERT_TRUE(result.event(0).flags & Framing);
}

void test_wrong_even_parity_is_flagged() {
    UartOptions o = options8N1();
    o.format.parity = Parity::Even;
    Line good, bad;
    good.hold(1, 30);
    good.character(0x07, 8, 1, 1); // Three ones: even parity bit 1.
    good.hold(1, 40);
    bad.hold(1, 30);
    bad.character(0x07, 8, 0, 1);
    bad.hold(1, 40);
    decode(good, o);
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    TEST_ASSERT_FALSE(result.event(0).flags & ParityError);
    decode(bad, o);
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    TEST_ASSERT_TRUE(result.event(0).flags & ParityError);
}

void test_line_held_at_space_is_a_break() {
    Line line;
    line.hold(1, 30);
    line.hold(0, 25);
    line.hold(1, 40);
    decode(line, options8N1());
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    TEST_ASSERT_EQUAL_HEX8(UartBreak, result.event(0).kind);
}

// RS-232 levels: the line idles low and every bit is the other way round.
void test_inverted_line() {
    Line line;
    line.hold(1, 30);
    line.character(0x41, 8, -1, 1);
    line.hold(1, 2);
    line.character(0xA3, 8, -1, 1);
    line.hold(1, 40);
    for (auto &level : line.levels) level ^= 1;
    UartOptions o = options8N1();
    o.inverted = true;
    decode(line, o);
    TEST_ASSERT_EQUAL_UINT(1, result.count());
    const auto &e = result.event(0);
    TEST_ASSERT_EQUAL_HEX8(UartData, e.kind);
    TEST_ASSERT_EQUAL_UINT8(2, e.count);
    TEST_ASSERT_EQUAL_HEX8(0x41, result.pool(e.payload)[0]);
    TEST_ASSERT_EQUAL_HEX8(0xA3, result.pool(e.payload)[1]);
    TEST_ASSERT_EQUAL_UINT32(30 * PointsPerBit, e.first);
    TEST_ASSERT_EQUAL_HEX16(0, e.flags & (ErrorFlags | Ambiguous));
}

// Autobaud (BaudValidator): the hint says how many rates decoded cleanly, so a search with no sure
// rate can tell the user why (DecodeJob::BaudSearch::Miss): none in this format, or more than one.
BaudHint validate(const Line &line, const CharacterFormat &format) {
    static BaudValidator validator;
    TEST_ASSERT_TRUE(validator.begin(uint64_t(PointsPerBit) << 16, format, false, Fs));
    const auto t = line.transitions();
    validator.feed(t.data(), unsigned(t.size()));
    validator.finish(uint32_t(line.levels.size()));
    return validator.result();
}
Line characters(std::initializer_list<uint8_t> values) {
    Line line;
    line.hold(1, 30);
    for (uint8_t v : values) { line.character(v, 8, -1, 1); line.hold(1, 2); }
    line.hold(1, 30);
    return line;
}
void test_autobaud_confirms_one_clean_rate() {
    const auto hint = validate(characters({0x55, 0xA3, 0x4E, 0x0F, 0x71, 0x2C}), CharacterFormat{});
    TEST_ASSERT_TRUE(hint.confirmed);
    TEST_ASSERT_EQUAL_UINT8(1, hint.passing);
    TEST_ASSERT_EQUAL_UINT32(100000, hint.baud);
}
void test_autobaud_wrong_format_passes_no_rate() {
    // 8N1 characters of an even count of ones read as 8E1: the stop bit is taken for a wrong parity.
    CharacterFormat even;
    even.parity = Parity::Even;
    const auto hint = validate(characters({0x55, 0x33, 0x0F, 0x3C, 0x5A, 0x66}), even);
    TEST_ASSERT_FALSE(hint.confirmed);
    TEST_ASSERT_EQUAL_UINT8(0, hint.passing);
}
void test_autobaud_estimator_needs_several_edges() {
    BaudEstimator estimator;
    const auto t = characters({0xFE}).transitions(); // Two edges: one interval, not eight.
    estimator.feed(t.data(), unsigned(t.size()));
    TEST_ASSERT_EQUAL_UINT64(0, estimator.pointsQ16());
}
// 8N1 characters sampled at `pointsPerBit` (fractional): a sample takes the bit it falls in.
std::vector<Transition> sampled(std::initializer_list<uint8_t> values, double pointsPerBit) {
    std::vector<uint8_t> bits(20, 1);
    for (uint8_t v : values) {
        bits.push_back(0);
        for (unsigned i = 0; i < 8; ++i) bits.push_back((v >> i) & 1);
        bits.push_back(1); bits.push_back(1);
    }
    bits.insert(bits.end(), 20, 1);
    std::vector<Transition> out;
    const auto samples = uint32_t(double(bits.size()) * pointsPerBit);
    uint8_t last = 1;
    for (uint32_t i = 1; i < samples; ++i) {
        const uint8_t level = bits[size_t(double(i) / pointsPerBit)];
        if (level != last) out.push_back({i, level, 0});
        last = level;
    }
    return out;
}
BaudEstimator estimate(const std::vector<Transition> &t) {
    BaudEstimator estimator;
    estimator.feed(t.data(), unsigned(t.size()));
    return estimator;
}
void test_autobaud_bits_under_two_points_are_undersampled() {
    // Bits of 1.25 to 1.9 points: no candidate, and the edges say why (the sample rate).
    for (double points : {1.25, 1.5, 1.9}) {
        const auto estimator = estimate(sampled({0x55, 0xA3, 0x4E, 0x0F, 0x71, 0x2C, 0x55, 0x33}, points));
        TEST_ASSERT_EQUAL_UINT64(0, estimator.pointsQ16());
        TEST_ASSERT_TRUE(estimator.undersampled());
    }
}
void test_autobaud_glitch_is_not_undersampled() {
    // A one-point glitch on a line of 10 points a bit also leaves no candidate: the threshold's problem.
    auto t = characters({0x55, 0xA3, 0x4E, 0x0F, 0x71, 0x2C}).transitions();
    const size_t k = t.size() - 4; // Within the estimator's last Intervals.
    const uint32_t at = t[k].index + 3;
    t.insert(t.begin() + long(k) + 1, {Transition{at, uint8_t(t[k].level ^ 1), 0}, Transition{at + 1, t[k].level, 0}});
    const auto estimator = estimate(t);
    TEST_ASSERT_EQUAL_UINT64(0, estimator.pointsQ16());
    TEST_ASSERT_FALSE(estimator.undersampled());
}
void test_autobaud_well_sampled_is_not_undersampled() {
    const auto estimator = estimate(sampled({0x55, 0xA3, 0x4E, 0x0F, 0x71, 0x2C}, 4.0));
    TEST_ASSERT_NOT_EQUAL(0, estimator.pointsQ16());
    TEST_ASSERT_FALSE(estimator.undersampled());
}
void test_autobaud_two_characters_pass_no_rate() {
    // Enough edges for a candidate, too few characters to confirm it: no clean rate (MinFrames).
    const auto line = characters({0xA3, 0x4E});
    TEST_ASSERT_NOT_EQUAL(0, estimate(line.transitions()).pointsQ16());
    const auto hint = validate(line, CharacterFormat{});
    TEST_ASSERT_FALSE(hint.confirmed);
    TEST_ASSERT_EQUAL_UINT8(0, hint.passing);
}
void test_invalid_configuration_is_refused() {
    UartDecoder decoder;
    UartOptions o = options8N1();
    o.baud = 0;
    TEST_ASSERT_FALSE(decoder.configure(o, Fs));
    o = options8N1();
    o.baud = 1000000; // One point a bit: below the two points a bit the clock needs.
    TEST_ASSERT_FALSE(decoder.configure(o, Fs));
}
void test_uart_ascii_formatting_and_settings() {
    // Printable ASCII, common control escapes, and non-ASCII fallback (\xHH).
    const auto line = characters({'H', 'i', 0x00, '\t', '\n', '\r', 0x7F, 0xFF});
    decode(line, options8N1());
    TEST_ASSERT_EQUAL_UINT32(1, result.count());

    char val[16];
    TableText::value(result, 0, 0, val, sizeof val, false);
    TEST_ASSERT_EQUAL_STRING("48", val);
    TableText::value(result, 0, 0, val, sizeof val, true);
    TEST_ASSERT_EQUAL_STRING("H", val);
    TableText::value(result, 0, 2, val, sizeof val, true);
    TEST_ASSERT_EQUAL_STRING("\\0", val);
    TableText::value(result, 0, 3, val, sizeof val, true);
    TEST_ASSERT_EQUAL_STRING("\\t", val);
    TableText::value(result, 0, 4, val, sizeof val, true);
    TEST_ASSERT_EQUAL_STRING("\\n", val);
    TableText::value(result, 0, 5, val, sizeof val, true);
    TEST_ASSERT_EQUAL_STRING("\\r", val);
    TableText::value(result, 0, 6, val, sizeof val, true);
    TEST_ASSERT_EQUAL_STRING("\\x7F", val);
    TableText::value(result, 0, 7, val, sizeof val, true);
    TEST_ASSERT_EQUAL_STRING("\\xFF", val);
    for (const bool ascii : {false, true}) // The strip places a word by its width before formatting it.
        for (unsigned k = 0; k < 8; ++k) {
            TableText::value(result, 0, k, val, sizeof val, ascii);
            TEST_ASSERT_EQUAL_UINT(std::strlen(val), TableText::valueWidth(result, 0, k, ascii));
        }

    char lbl[32];
    TableText::label(result, 0, lbl, sizeof lbl, 18, true);
    TEST_ASSERT_EQUAL_STRING("Hi\\0\\t\\n\\r\\x7F\\xFF", lbl);
    TableText::label(result, 0, lbl, sizeof lbl, 7, true);
    TEST_ASSERT_EQUAL_STRING("Hi\\0\\t~", lbl);

    TableText::Line rowHex, rowAscii;
    TableText::row(result, 0, TableText::unit(result), false, rowHex, false);
    TableText::row(result, 0, TableText::unit(result), false, rowAscii, true);
    TEST_ASSERT_NOT_NULL(std::strstr(rowHex, "48 69 00"));
    TEST_ASSERT_NOT_NULL(std::strstr(rowAscii, "Hi\\0\\t\\n\\r\\x7F\\xFF"));

    // 9-bit non-ASCII value uses 3 hex digits (\x141).
    Line line9;
    line9.hold(1, 20);
    line9.character(0x141, 9, -1, 1);
    line9.hold(1, 20);
    auto opts9 = options8N1();
    opts9.format.dataBits = 9;
    decode(line9, opts9);
    TableText::value(result, 0, 0, val, sizeof val, true);
    TEST_ASSERT_EQUAL_STRING("\\x141", val);
    TEST_ASSERT_EQUAL_UINT(5, TableText::valueWidth(result, 0, 0, true));
    TEST_ASSERT_EQUAL_UINT(3, TableText::valueWidth(result, 0, 0, false));

    // Settings: toggling uart.ascii is valid and preserves Settings::hash().
    Settings s;
    TEST_ASSERT_TRUE(s.valid());
    const uint32_t h0 = s.hash();
    s.uart.ascii = 1;
    TEST_ASSERT_TRUE(s.valid());
    TEST_ASSERT_EQUAL_UINT32(h0, s.hash());
    s.uart.ascii = 2;
    TEST_ASSERT_FALSE(s.valid());
}

namespace {
// The RS-485 framing of options8N1 (100 kBd 8N1), in ASCII or Hex.
UartSettings rs485Uart(bool ascii) {
    UartSettings uart;
    uart.baud = options8N1().baud; uart.ascii = ascii;
    return uart;
}
// The published RS-485 result of a record of `line`; triggered when `triggered`, else an AUTO record
// (untriggered: another trigger index and fingerprint, GitHub #477 bench).
void rs485Record(ResultSet &set, const Line &line, uint32_t sequence, bool triggered, uint32_t settingsHash = 77, uint32_t generation = 1) {
    RecordKey key;
    key.generation = generation; key.sequence = sequence; key.timestampUs = uint64_t(sequence) * 62500;
    key.samples = uint32_t(line.levels.size()); key.fingerprint = triggered ? 0x0F1738F4u : 0xB745BFA7u; key.valid = true;
    UartDecoder decoder;
    TEST_ASSERT_TRUE(decoder.configure(options8N1(), Fs));
    set.reset(key, settingsHash, Protocol::Rs485);
    decoder.start(set, line.levels.front());
    const auto t = line.transitions();
    decoder.feed(t.data(), unsigned(t.size()), set);
    decoder.finish(uint32_t(line.levels.size()), set);
    set.samplesPerSecond = Fs; set.triggered = triggered; set.triggerIndex = triggered ? 20 * PointsPerBit : 0;
    set.samples = set.processed = uint32_t(line.levels.size());
    set.status = DecodeStatus::Done;
}
// A record of "1\r\n" between whole frames of idle when `burst`, else of idle only.
void rs485Result(ResultSet &set, uint32_t sequence, bool burst, uint32_t settingsHash = 77, uint32_t generation = 1) {
    Line line;
    line.hold(1, 20);
    if (burst) for (const uint16_t c : {uint16_t('1'), uint16_t('\r'), uint16_t('\n')}) line.character(c, 8, -1, 1);
    line.hold(1, 20);
    rs485Record(set, line, sequence, burst, settingsHash, generation);
}
// The levels of `line` from bit `from` to bit `to`: a record that begins or ends inside it.
Line slice(const Line &line, uint32_t from, uint32_t to) {
    Line part;
    part.levels.assign(line.levels.begin() + from * PointsPerBit, line.levels.begin() + to * PointsPerBit);
    return part;
}
} // namespace
// GitHub #477: 1/s "1\r\n" between AUTO records without events. Each published burst adds its row
// once, labelled "hist" once an empty record is on show; at most 12 rows; a result already on show
// when the list starts or resumes is not added; other settings, generation or data format restart it.
void test_rs485_table_history_keeps_sparse_rows() {
    auto burst = std::make_unique<ResultSet>(), idle = std::make_unique<ResultSet>();
    TableHistory history;
    uint32_t revision = 5, sequence = 1;
    rs485Result(*burst, sequence++, true);
    history.observe(burst.get(), revision, rs485Uart(true)); // Already on show: a baseline.
    TEST_ASSERT_EQUAL_UINT(0, history.rows(revision + 1));
    rs485Result(*idle, sequence++, false);
    history.observe(idle.get(), ++revision, rs485Uart(true));
    TEST_ASSERT_EQUAL_UINT(0, history.rows(revision));

    rs485Result(*burst, sequence++, true);
    const uint8_t before = history.version();
    history.observe(burst.get(), ++revision, rs485Uart(true));
    TEST_ASSERT_NOT_EQUAL(before, history.version());
    TEST_ASSERT_EQUAL_UINT(0, history.rows(revision)); // Its own row is the live one.
    history.observe(burst.get(), revision, rs485Uart(true));       // The same publication: once.
    rs485Result(*idle, sequence++, false);
    history.observe(idle.get(), ++revision, rs485Uart(true));
    TEST_ASSERT_EQUAL_UINT(1, history.rows(revision));
    TableText::Line row, live;
    history.row(0, row);
    TableText::row(*burst, 0, TableText::unit(*burst), false, live, true);
    TEST_ASSERT_EQUAL_MEMORY("      hist ", row, TableText::Time + 2); // Never selected, no time of its own.
    TEST_ASSERT_EQUAL_STRING(live + TableText::Time + 2, row + TableText::Time + 2); // ID, DATA, status as published.
    TEST_ASSERT_NOT_NULL(std::strstr(row, "1\\r\\n"));
    history.observe(idle.get(), ++revision, rs485Uart(true));   // Records without events: the list stands.
    TEST_ASSERT_EQUAL_UINT(1, history.rows(revision));

    for (int i = 0; i < 14; ++i) {
        rs485Result(*burst, sequence++, true);
        history.observe(burst.get(), ++revision, rs485Uart(true));
        rs485Result(*idle, sequence++, false);
        history.observe(idle.get(), ++revision, rs485Uart(true));
    }
    TEST_ASSERT_EQUAL_UINT(TableHistory::Rows, history.rows(revision));

    // HOLD or a trace: paused; the result on show at the resume is not added.
    history.pause();
    rs485Result(*burst, sequence++, true);
    history.observe(burst.get(), ++revision, rs485Uart(true));
    rs485Result(*idle, sequence++, false);
    history.observe(idle.get(), ++revision, rs485Uart(true));
    TEST_ASSERT_EQUAL_UINT(TableHistory::Rows, history.rows(revision));

    history.observe(idle.get(), revision, rs485Uart(false)); // Hex: the formatted rows are of another format.
    TEST_ASSERT_EQUAL_UINT(0, history.rows(revision));
    rs485Result(*burst, sequence++, true);
    history.observe(burst.get(), ++revision, rs485Uart(false));
    rs485Result(*idle, sequence++, false, 78); // Other settings.
    history.observe(idle.get(), ++revision, rs485Uart(false));
    TEST_ASSERT_EQUAL_UINT(0, history.rows(revision));
    rs485Result(*burst, sequence++, true, 78);
    history.observe(burst.get(), ++revision, rs485Uart(false));
    history.observe(nullptr, ++revision, rs485Uart(false)); // A clear (a new source).
    TEST_ASSERT_EQUAL_UINT(0, history.rows(revision));
    rs485Result(*burst, sequence++, true, 78, 2);
    history.observe(burst.get(), ++revision, rs485Uart(false));
    rs485Result(*idle, sequence++, false, 78, 2);
    history.observe(idle.get(), ++revision, rs485Uart(false));
    TEST_ASSERT_EQUAL_UINT(1, history.rows(revision)); // After a clear, the next result is new.
    history.row(0, row);
    TEST_ASSERT_NOT_NULL(std::strstr(row, "31 0D 0A"));
}

// GitHub #477 follow-up: "123456\r\n" (80 bits) at 1/s in AUTO records shorter than it. A record that
// begins or ends inside a message holds a slice ("12", "23", a fragment, an unsure FE): its rows stay
// live, are never listed, and cut() says why. A whole message in a long enough record is one listed row.
void test_rs485_table_history_lists_whole_messages() {
    const char *message = "123456\r\n";
    Line burst; // 20 bits of idle, the 80 bits of the message, 30 bits of idle.
    burst.hold(1, 20);
    for (const char *c = message; *c; ++c) burst.character(uint8_t(*c), 8, -1, 1);
    burst.hold(1, 30);
    Line idleLine;
    idleLine.hold(1, 60);
    auto set = std::make_unique<ResultSet>(), idle = std::make_unique<ResultSet>();
    rs485Record(*idle, idleLine, 0, false);
    TableHistory history;
    uint32_t revision = 1, sequence = 1;
    history.observe(idle.get(), revision, rs485Uart(true)); // The baseline.
    const auto record = [&](const Line &line) {
        rs485Record(*set, line, sequence++, true);
        history.observe(set.get(), ++revision, rs485Uart(true));
        rs485Record(*idle, idleLine, sequence++, false);
        history.observe(idle.get(), ++revision, rs485Uart(true));
    };

    // Slices as in the reporter's video: from inside "1" to inside "4" ("23" between two fragments),
    // from the idle into "3" ("12" and a fragment), from inside "5" to the end (an unsure "\n" after FE),
    // and from inside the idle to the end of "2" (no frame of idle after "12": it may go on).
    for (const auto &part : {slice(burst, 25, 55), slice(burst, 15, 45), slice(burst, 65, 130), slice(burst, 10, 40)}) {
        record(part);
        TEST_ASSERT_TRUE(set->count() > 0); // The record's own rows: live, as decoded.
        TEST_ASSERT_EQUAL_UINT(0, history.rows(revision));
        TEST_ASSERT_TRUE(history.cut());
    }
    rs485Record(*idle, idleLine, sequence++, false);
    history.observe(idle.get(), ++revision, rs485Uart(true)); // Records without events keep the line.
    TEST_ASSERT_TRUE(history.cut());

    // The whole message: one row with all eight characters, and the cut line goes.
    const uint8_t version = history.version();
    record(burst);
    TEST_ASSERT_NOT_EQUAL(version, history.version());
    TEST_ASSERT_FALSE(history.cut());
    TEST_ASSERT_EQUAL_UINT(1, history.rows(revision));
    TableText::Line row;
    history.row(0, row);
    TEST_ASSERT_NOT_NULL(std::strstr(row, "123456\\r\\n"));
    TEST_ASSERT_NULL(std::strchr(row, '?')); // Known phase: its status is "ok".
    TEST_ASSERT_NOT_NULL(std::strstr(row, " ok"));

    // Repeated: two whole messages add two rows and a trailing slice sets the warning.
    Line twice;
    twice.hold(1, 20);
    for (int n = 0; n < 2; ++n) {
        for (const char *c = message; *c; ++c) twice.character(uint8_t(*c), 8, -1, 1);
        twice.hold(1, 25);
    }
    for (const char *c = message; *c && c < message + 3; ++c) twice.character(uint8_t(*c), 8, -1, 1);
    record(twice);
    TEST_ASSERT_EQUAL_UINT(3, history.rows(revision));
    TEST_ASSERT_TRUE(history.cut());

    // A framing error inside a whole message is the line's: listed with its own status, not a cut.
    Line framing;
    framing.hold(1, 20);
    for (const char *c = message; *c; ++c) framing.character(uint8_t(*c), 8, -1, c == message + 2 ? 0 : 1);
    framing.hold(1, 30);
    record(framing);
    TEST_ASSERT_TRUE(history.rows(revision) > 3);
    TEST_ASSERT_FALSE(history.cut());

    // A clear drops the cut line with the rows.
    record(slice(burst, 25, 55));
    TEST_ASSERT_TRUE(history.cut());
    history.observe(nullptr, ++revision, rs485Uart(true));
    TEST_ASSERT_FALSE(history.cut());
    TEST_ASSERT_EQUAL_UINT(0, history.rows(revision));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_byte_0x55_8n1);
    RUN_TEST(test_close_characters_form_one_event);
    RUN_TEST(test_grouped_nine_bit_characters_keep_their_own_intervals);
    RUN_TEST(test_uart_payload_can_reclaim_timing_storage);
    RUN_TEST(test_stop_bit_at_space_is_framing_error);
    RUN_TEST(test_wrong_even_parity_is_flagged);
    RUN_TEST(test_line_held_at_space_is_a_break);
    RUN_TEST(test_inverted_line);
    RUN_TEST(test_invalid_configuration_is_refused);
    RUN_TEST(test_autobaud_confirms_one_clean_rate);
    RUN_TEST(test_autobaud_wrong_format_passes_no_rate);
    RUN_TEST(test_autobaud_estimator_needs_several_edges);
    RUN_TEST(test_autobaud_bits_under_two_points_are_undersampled);
    RUN_TEST(test_autobaud_glitch_is_not_undersampled);
    RUN_TEST(test_autobaud_well_sampled_is_not_undersampled);
    RUN_TEST(test_autobaud_two_characters_pass_no_rate);
    RUN_TEST(test_uart_ascii_formatting_and_settings);
    RUN_TEST(test_rs485_table_history_keeps_sparse_rows);
    RUN_TEST(test_rs485_table_history_lists_whole_messages);
    return UNITY_END();
}
