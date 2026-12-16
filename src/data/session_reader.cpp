#include "openosc/data/session_reader.hpp"
#include "openosc/data/csv.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/storage/open_readers.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string_view>
#include <strings.h>

namespace openosc::dmm {
namespace {
// Csv::dmm quotes text fields and doubles embedded quotes.
bool quoted(const char *&p, const char *end, char *out, size_t capacity) {
    if (p == end || *p++ != '"') return false;
    size_t n = 0;
    while (p < end) {
        const char c = *p++;
        if (c == '"') {
            if (p == end) return false;
            if (*p == ',') {
                ++p;
                out[n] = 0;
                return utf8::valid(out, n);
            }
            if (*p++ != '"') return false;
        }
        if (static_cast<unsigned char>(c) < 32 || n + 1 >= capacity) return false;
        out[n++] = c;
    }
    return false;
}
} // namespace

bool CsvReadings::Row::parse(const char *text, size_t length, bool loopColumns) {
    const char *p = text, *end = text + length;
    timestampUs = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        const unsigned digit = unsigned(*p++ - '0');
        if (timestampUs > (UINT64_MAX - digit) / 10) return false;
        timestampUs = timestampUs * 10 + digit;
    }
    if (p == text || p == end || *p++ != ',') return false;
    for (unsigned i = 0; i < 4; ++i) { // sequence, status, quantity, value_si (empty for OL)
        const auto *comma = static_cast<const char *>(std::memchr(p, ',', size_t(end - p)));
        if (!comma || (i < 3 && comma == p)) return false;
        uint32_t number;
        if (i < 2 && !SessionParser::unsignedNumber(p, size_t(comma - p), number)) return false;
        p = comma + 1;
    }
    if (!quoted(p, end, unit, sizeof unit) || !quoted(p, end, display, sizeof display) ||
        end - p < 5 || p[1] != ',' || p[3] != ',') return false;
    for (unsigned i : {0U, 2U, 4U}) if (p[i] != '0' && p[i] != '1') return false;
    held = p[0] == '1' || p[2] == '1';
    relative = p[4] == '1';
    percent[0] = 0;
    p += 5;
    if (!loopColumns) return p == end;
    if (p == end || *p++ != ',') return false;
    // Read the recorded percentage. The current settings may be different from those in the log.
    for (unsigned i = 0; i < 2; ++i) { // loop_percent, loop_value
        const auto *comma = static_cast<const char *>(std::memchr(p, ',', size_t(end - p)));
        double number;
        if (!comma || (comma != p && !SessionParser::number(p, size_t(comma - p), number))) return false;
        if (!i) {
            if (size_t(comma - p) >= sizeof percent) return false;
            std::memcpy(percent, p, comma - p);
            percent[comma - p] = 0;
        }
        p = comma + 1;
    }
    char loopUnit[16];
    if (p < end && *p == '"') {
        if (!quoted(p, end, loopUnit, sizeof loopUnit)) return false;
    } else if (p == end || *p++ != ',') return false;
    return !std::memchr(p, ',', size_t(end - p)); // loop_state, possibly empty
}

bool SessionScan::fail(const char *message) {
    close();
    error_ = message;
    state_ = State::Failed;
    return false;
}
void SessionScan::close() {
    if (open_) {
        f_close(&file_);
        --storage::openReaders;
    }
    open_ = false;
    state_ = State::Idle;
}
bool SessionScan::open(const char *path, LogFileKind kind) {
    close();
    kind_ = kind;
    readings_.first = readings_.visible = row_ = 0;
    info_ = SessionInfo{};
    position_ = passStart_ = lineStart_ = lineLength_ = 0;
    records_ = invalid_ = checkpointCount_ = 0;
    stride_ = 1;
    first_ = last_ = lastStart_ = windowEnd_ = 0;
    overlong_ = done_ = false;
    error_ = nullptr;
    trend_.begin(0, 1);
    if (!path || f_open(&file_, path, FA_READ) != FR_OK) return fail(tr(TextId::MsgCannotOpenSessionFile));
    open_ = true;
    ++storage::openReaders;
    size_ = uint32_t(f_size(&file_)); // FAT32: below 4 GiB.
    state_ = State::Indexing;
    return true;
}
bool SessionScan::window(uint64_t startUs, uint64_t endUs) {
    if (!open_ || (state_ != State::Ready && state_ != State::Windowing)) return false;
    uint32_t offset = 0; // Before the first checkpoint: the file's start (its comments parse as such).
    for (unsigned i = 0; i < checkpointCount_ && uint64_t(checkpoints_[i].startMs) * 1000 <= startUs; ++i)
        offset = checkpoints_[i].offset;
    trend_.begin(startUs, endUs);
    windowEnd_ = trend_.endUs();
    return seek(offset);
}
bool SessionScan::page(uint32_t first) {
    if (kind_ != LogFileKind::Csv || state_ != State::Ready || first >= records_) return false;
    const uint32_t checkpoint = first / stride_;
    row_ = checkpoint * stride_;
    readings_.first = first;
    readings_.visible = 0;
    return seek(checkpoints_[checkpoint].offset);
}
bool SessionScan::seek(uint32_t offset) {
    if (f_lseek(&file_, offset) != FR_OK) return fail(tr(TextId::MsgSessionFileSeekFailed));
    position_ = passStart_ = lineStart_ = offset;
    lineLength_ = 0;
    overlong_ = done_ = false;
    lastStart_ = 0;
    state_ = State::Windowing;
    return true;
}
unsigned SessionScan::progress() const {
    if (state_ == State::Ready) return 100;
    const uint32_t total = size_ > passStart_ ? size_ - passStart_ : 0;
    return total ? unsigned(uint64_t(position_ - passStart_) * 100 / total) : 100;
}
void SessionScan::finishPass() {
    if (state_ == State::Indexing && (kind_ == LogFileKind::Csv ? !info_.header || (!records_ && invalid_) :
                                    !info_.magic || !info_.header || !info_.context.valid())) {
        fail(tr(kind_ == LogFileKind::Csv ? TextId::LogInvalidCsv : TextId::MsgNotASessionFile));
        return;
    }
    state_ = State::Ready;
}
void SessionScan::csvLine(const char *text, size_t length, uint32_t offset) {
    if (length && text[length - 1] == '\r') --length;
    if (!offset) {
        constexpr std::string_view header(Csv::DmmHeader);
        constexpr auto legacy = header.substr(0, header.find(",loop_percent"));
        const std::string_view line(text, length);
        loopColumns_ = line == header.substr(0, header.size() - 2); // LF or CRLF
        info_.header = loopColumns_ || line == legacy;
        return;
    }
    if (!info_.header || !length) return;
    CsvReadings::Row reading;
    if (!reading.parse(text, length, loopColumns_)) {
        if (state_ == State::Indexing) ++invalid_;
        return;
    }
    if (state_ == State::Indexing) {
        if (!records_) first_ = reading.timestampUs;
        index(offset, 0);
    }
    if (row_++ >= readings_.first && readings_.visible < CsvReadings::PageSize)
        readings_.rows[readings_.visible++] = reading;
    if (state_ == State::Windowing && readings_.visible == CsvReadings::PageSize) done_ = true;
}
// Rows run forward in time (each record starts where or after the one before it started): a row that
// does not is corrupt and skipped, so the checkpoints stay ordered and a window pass can stop early.
void SessionScan::line(const char *text, size_t length, uint32_t offset) {
    if (kind_ == LogFileKind::Csv) { csvLine(text, length, offset); return; }
    LogRecord record;
    SessionInfo scratch;
    const bool indexing = state_ == State::Indexing;
    const auto kind = SessionParser::parse(text, length, indexing ? info_ : scratch, record);
    if (kind == SessionParser::Line::Invalid) { if (indexing) ++invalid_; return; }
    if (kind != SessionParser::Line::Record) return;
    constexpr uint64_t MaxDurationUs = 1000000ULL * LogSettings::Durations[LogSettings::DurationCount - 1];
    constexpr double MaxTrendValue = std::numeric_limits<float>::max();
    if (record.startUs < lastStart_ || record.endUs > MaxDurationUs ||
        record.minimum < -MaxTrendValue || record.maximum > MaxTrendValue) {
        if (indexing) ++invalid_;
        return;
    }
    lastStart_ = record.startUs;
    if (!indexing) {
        if (record.startUs >= windowEnd_) { done_ = true; return; }
        trend_.add(record);
        return;
    }
    if (!records_) first_ = record.startUs;
    if (record.endUs > last_) last_ = record.endUs;
    index(offset, uint32_t(record.startUs / 1000));
}
void SessionScan::index(uint32_t offset, uint32_t startMs) {
    if (records_ % stride_ == 0) {
        if (checkpointCount_ == Checkpoints) { // Every other one kept: twice the records between them.
            for (unsigned i = 0; i < Checkpoints / 2; ++i) checkpoints_[i] = checkpoints_[2 * i];
            checkpointCount_ = Checkpoints / 2;
            stride_ *= 2;
        }
        if (records_ % stride_ == 0) checkpoints_[checkpointCount_++] = {startMs, offset};
    }
    ++records_;
}
void SessionScan::step(uint32_t budget) {
    while (busy() && budget) {
        if (done_ || position_ >= size_) {
            if (!done_ && lineLength_ && !overlong_) line(lineBuffer_, lineLength_, lineStart_); // A last line cut short (an unfinished file).
            lineLength_ = 0;
            finishPass();
            return;
        }
        const uint32_t want = std::min({size_ - position_, uint32_t(Chunk), budget});
        UINT count = 0;
        if (f_read(&file_, chunk_, want, &count) != FR_OK || count != want) { fail(tr(TextId::MsgSessionFileReadFailed)); return; }
        for (UINT i = 0; i < count && !done_; ++i) {
            const char c = chunk_[i];
            if (c == '\n') {
                if (overlong_) { if (state_ == State::Indexing) ++invalid_; }
                else line(lineBuffer_, lineLength_, lineStart_);
                lineLength_ = 0;
                overlong_ = false;
                lineStart_ = position_ + i + 1;
            } else if (lineLength_ < sizeof lineBuffer_ - 1) lineBuffer_[lineLength_++] = c;
            else overlong_ = true;
        }
        position_ += count;
        budget = budget > count ? budget - count : 0;
    }
}

bool SessionCatalog::parseName(const char *name, uint32_t &number, bool &temporary, LogFileKind kind) {
    if (!name || std::strlen(name) != 12 || name[8] != '.' ||
        strncasecmp(name, kind == LogFileKind::Csv ? "DMM" : "SES", 3)) return false;
    uint32_t n = 0;
    for (unsigned i = 3; i < 8; ++i) {
        if (name[i] < '0' || name[i] > '9') return false;
        n = n * 10 + unsigned(name[i] - '0');
    }
    if (!strcasecmp(name + 9, "CSV")) temporary = false;
    else if (kind == LogFileKind::Session && !strcasecmp(name + 9, "TMP")) temporary = true;
    else return false;
    if (!n) return false;
    number = n;
    return true;
}
bool SessionCatalog::accepts(const FILINFO &entry, uint32_t &number, bool &temporary) const {
    return !(entry.fattrib & (AM_DIR | AM_HID | AM_SYS)) && parseName(entry.fname, number, temporary, kind_) &&
           !(temporary && number == excluded_);
}
bool SessionCatalog::collect(Side side, uint32_t limit) {
    uint32_t keys[PageSize];
    uint32_t sizes[PageSize];
    unsigned found = 0, beyond = 0; // beyond: keys at or above the limit (Below), above it (Above).
    count_ = visible_ = saved_ = 0;
    const auto opened = f_opendir(&directory_, storage::Layout::Logs);
    if (opened == FR_NO_PATH) { visible_ = first_ = selected_ = 0; return true; }
    if (opened != FR_OK) return fail(tr(TextId::MsgCannotReadTheLogsDirectory));
    FRESULT result;
    while ((result = f_readdir(&directory_, &found_)) == FR_OK && found_.fname[0]) {
        uint32_t number;
        bool temporary;
        if (!accepts(found_, number, temporary)) continue;
        if (!temporary) ++saved_;
        const uint32_t key = SessionCatalog::key(number, temporary);
        ++count_;
        const bool wanted = side == Side::Below ? key < limit : key > limit;
        if (wanted == (side == Side::Above)) ++beyond;
        if (!wanted) continue;
        // Insertion into the page's order: descending below the limit, ascending above it.
        unsigned at = found;
        while (at && (side == Side::Below ? keys[at - 1] < key : keys[at - 1] > key)) --at;
        if (at >= PageSize) continue;
        const unsigned last = found < PageSize ? found : PageSize - 1;
        for (unsigned i = last; i > at; --i) { keys[i] = keys[i - 1]; sizes[i] = sizes[i - 1]; }
        keys[at] = key;
        sizes[at] = uint32_t(found_.fsize);
        if (found < PageSize) ++found;
    }
    const auto closed = f_closedir(&directory_);
    if (result != FR_OK || closed != FR_OK) {
        count_ = saved_ = 0;
        return fail(tr(TextId::MsgLogsDirectoryReadFailed));
    }
    visible_ = found;
    for (unsigned i = 0; i < found; ++i) {
        const unsigned from = side == Side::Below ? i : found - 1 - i; // Newest first on the page.
        auto &entry = entries_[i];
        entry = Entry{};
        entry.number = keys[from] / 2;
        entry.temporary = keys[from] & 1;
        entry.bytes = sizes[from];
        std::snprintf(entry.name, sizeof entry.name, "%s%05u.%s", csv() ? "DMM" : "SES",
                      unsigned(entry.number % 100000), entry.temporary ? "TMP" : "CSV");
    }
    first_ = side == Side::Below ? beyond : beyond - found; // Above: the keys above the limit end with this page.
    if (!csv()) for (unsigned i = 0; i < found; ++i) describe(entries_[i]);
    return true;
}
// The header lines at the file's start, the trailer in its last bytes (a file without one is unfinished).
void SessionCatalog::describe(Entry &entry) {
    char path[PathBytes];
    std::snprintf(path, sizeof path, "%s/%s", storage::Layout::Logs, entry.name);
    if (f_open(&file_, path, FA_READ) != FR_OK) return;
    const uint32_t size = uint32_t(f_size(&file_));
    UINT count = 0;
    if (f_read(&file_, buffer_, sizeof buffer_, &count) == FR_OK) describeLines(entry, buffer_, count, false);
    if (size > sizeof buffer_ && f_lseek(&file_, size - 256) == FR_OK && f_read(&file_, buffer_, 256, &count) == FR_OK)
        describeLines(entry, buffer_, count, true);
    f_close(&file_);
    entry.described = entry.info.magic;
}
void SessionCatalog::describeLines(Entry &entry, const char *text, size_t length, bool skipFirst) {
    size_t start = 0;
    if (skipFirst) { // A line cut by the read's start.
        const char *newline = static_cast<const char *>(std::memchr(text, '\n', length));
        if (!newline) return;
        start = size_t(newline - text) + 1;
    }
    while (start < length) {
        const char *newline = static_cast<const char *>(std::memchr(text + start, '\n', length - start));
        if (!newline) return; // The rest is cut by the read's end.
        const size_t end = size_t(newline - text);
        if (text[start] == '#') {
            LogRecord unused;
            SessionParser::parse(text + start, end - start, entry.info, unused);
        }
        start = end + 1;
    }
}
bool SessionCatalog::refresh(uint32_t excluded) {
    if (clearing_) return false;
    excluded_ = excluded;
    error_ = nullptr;
    if (!fs_.mounted()) { saved_ = count_ = visible_ = first_ = selected_ = 0; return fail(tr(TextId::MsgStorageNotAvailable)); }
    const uint32_t limit = first_ && visible_ ? key(entries_[0].number, entries_[0].temporary) + 1 : UINT32_MAX;
    if (!collect(Side::Below, limit)) return false;
    if (!visible_ && count_ && !collect(Side::Below, UINT32_MAX)) return false; // The page went: the newest again.
    if (!count_) { selected_ = first_ = 0; return true; }
    if (selected_ < first_) selected_ = first_;
    if (selected_ >= first_ + visible_) selected_ = first_ + visible_ - 1;
    return true;
}
bool SessionCatalog::move(int direction) {
    if (clearing_ || !count_ || !direction) return false;
    if (direction > 0) {
        if (selected_ + 1 < first_ + visible_) { ++selected_; return true; }
        if (first_ + visible_ >= count_ || !visible_) return false;
        const auto &last = entries_[visible_ - 1];
        if (!collect(Side::Below, key(last.number, last.temporary))) return false;
        selected_ = first_;
        return visible_ != 0;
    }
    if (selected_ > first_) { --selected_; return true; }
    if (!first_ || !visible_) return false;
    if (!collect(Side::Above, key(entries_[0].number, entries_[0].temporary))) return false;
    selected_ = first_ + (visible_ ? visible_ - 1 : 0);
    return visible_ != 0;
}
bool SessionCatalog::path(char *output, size_t capacity) const {
    const Entry *entry = current();
    if (!output || !capacity || !entry) return false;
    const int n = std::snprintf(output, capacity, "%s/%s", storage::Layout::Logs, entry->name);
    return n > 0 && size_t(n) < capacity;
}
bool SessionCatalog::eraseSelected() {
    char target[PathBytes];
    if (!fs_.mounted()) return fail(tr(TextId::MsgStorageNotAvailable));
    if (clearing_ || !path(target, sizeof target)) return false;
    if (storage::openReaders) return fail(tr(TextId::MsgAFileIsOpenOverUsb)); // FatFs does not lock: MMEM:DATA? may read it.
    uint32_t number;
    bool temporary;
    if (f_stat(target, &found_) != FR_OK || !accepts(found_, number, temporary) || f_unlink(target) != FR_OK)
        return fail(tr(TextId::LogDeleteFailed));
    return refresh(excluded_);
}
bool SessionCatalog::beginClear() {
    if (clearing_ || !saved_) return false;
    if (!fs_.mounted()) return fail(tr(TextId::MsgStorageNotAvailable));
    if (storage::openReaders) return fail(tr(TextId::MsgAFileIsOpenOverUsb));
    if (f_opendir(&directory_, storage::Layout::Logs) != FR_OK) return fail(tr(TextId::MsgCannotReadTheLogsDirectory));
    erased_ = 0;
    clearing_ = true;
    return true;
}
void SessionCatalog::cancelClear() {
    if (clearing_) f_closedir(&directory_);
    clearing_ = false;
}
bool SessionCatalog::clearStep() {
    if (!clearing_) return true;
    if (!fs_.mounted() || storage::openReaders) {
        cancelClear();
        return fail(tr(storage::openReaders ? TextId::MsgAFileIsOpenOverUsb : TextId::MsgStorageNotAvailable));
    }
    // Bound even a directory full of unrelated files. Never delete unfinished sessions.
    for (unsigned i = 0; i < 16; ++i) {
        const auto result = f_readdir(&directory_, &found_);
        if (result != FR_OK || !found_.fname[0]) {
            const auto closed = f_closedir(&directory_);
            clearing_ = false;
            return (result == FR_OK && closed == FR_OK) || fail(tr(TextId::MsgLogsDirectoryReadFailed));
        }
        uint32_t number;
        bool temporary;
        if (!accepts(found_, number, temporary) || temporary) continue;
        char target[PathBytes];
        const int n = std::snprintf(target, sizeof target, "%s/%.12s", storage::Layout::Logs, found_.fname);
        if (n <= 0 || size_t(n) >= sizeof target || f_unlink(target) != FR_OK) {
            cancelClear();
            return fail(tr(TextId::LogDeleteFailed));
        }
        if (++erased_ == saved_) cancelClear();
        return true;
    }
    return true;
}
} // namespace openosc::dmm
