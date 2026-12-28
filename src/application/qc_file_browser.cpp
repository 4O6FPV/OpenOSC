#include "openosc/application/qc_file_browser.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/measurement/meter_function.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/ui/format/qc_text.hpp"
#include "openosc/storage/open_readers.hpp"
#include <algorithm>
#include <cstdio>
#include "openosc/data/session_log.hpp"
#include <cstring>
#include <strings.h>

namespace openosc {
namespace {
constexpr unsigned RowBytes = 160;
bool logEntry(const FILINFO &info, uint32_t &number) {
    return !(info.fattrib & (AM_DIR | AM_HID | AM_SYS)) && QcFileBrowser::parseName(info.fname, number);
}
bool number(const char *text, double &value) {
    return dmm::SessionParser::number(text, std::strlen(text), value);
}
} // namespace
bool QcFileBrowser::parseName(const char *name, uint32_t &number) {
    if (std::strlen(name) != 11 || strncasecmp(name, "QC", 2) || strcasecmp(name + 7, ".CSV")) return false;
    number = 0;
    for (unsigned i = 2; i < 7; ++i) {
        if (name[i] < '0' || name[i] > '9') return false;
        number = number * 10 + unsigned(name[i] - '0');
    }
    return number != 0;
}
bool QcFileBrowser::path(uint32_t number, char *output, size_t capacity) const {
    return std::snprintf(output, capacity, "%s/QC%05lu.CSV", storage::Layout::Logs, (unsigned long)number) < int(capacity);
}
bool QcFileBrowser::refresh() {
    error_ = nullptr;
    const uint32_t keep = count_ && selected_ < count_ ? numbers_[selected_] : 0;
    count_ = 0;
    DIR dir;
    selected_ = 0;
    FRESULT result = f_opendir(&dir, storage::Layout::Logs);
    if (result == FR_NO_PATH) return true;
    if (result != FR_OK) { error_ = tr(TextId::MsgCannotReadTheLogsDirectory); return false; }
    FILINFO info;
    while ((result = f_readdir(&dir, &info)) == FR_OK && info.fname[0]) {
        uint32_t number;
        if (!logEntry(info, number)) continue;
        // Newest first, the newest MaxFiles kept.
        unsigned at = count_;
        while (at && numbers_[at - 1] < number) --at;
        if (at >= MaxFiles) continue;
        const unsigned end = std::min<unsigned>(count_, MaxFiles - 1);
        for (unsigned i = end; i > at; --i) numbers_[i] = numbers_[i - 1];
        numbers_[at] = number;
        count_ = std::min<unsigned>(count_ + 1, MaxFiles);
    }
    if (f_closedir(&dir) != FR_OK || result != FR_OK) {
        count_ = 0;
        error_ = tr(TextId::MsgLogsDirectoryReadFailed);
        return false;
    }
    for (unsigned i = 0; keep && i < count_; ++i) if (numbers_[i] == keep) selected_ = i;
    return true;
}
bool QcFileBrowser::move(int direction) {
    if (!count_) return false;
    const int next = int(selected_) + direction;
    if (next < 0 || next >= int(count_)) return false;
    selected_ = unsigned(next);
    return true;
}
const char *QcFileBrowser::selectedName() {
    if (selected_ >= count_) return nullptr;
    std::snprintf(opened_, sizeof opened_, "QC%05lu.CSV", (unsigned long)numbers_[selected_]);
    return opened_;
}
bool QcFileBrowser::beginErase() {
    error_ = nullptr;
    if (!storage::openReaders) return true;
    error_ = tr(TextId::MsgAFileIsOpenOverUsb);
    return false;
}
bool QcFileBrowser::eraseSelected() {
    if (!beginErase()) return false;
    char file[40];
    if (!count_ || !path(numbers_[selected_], file, sizeof file)) return false;
    const bool ok = f_unlink(file) == FR_OK;
    const unsigned keep = selected_;
    if (!refresh()) return false;
    selected_ = std::min(keep, count_ ? count_ - 1 : 0);
    return ok;
}
unsigned QcFileBrowser::eraseAll() {
    if (!beginErase()) return 0;
    unsigned erased = 0;
    DIR directory;
    FRESULT result = f_opendir(&directory, storage::Layout::Logs);
    if (result == FR_OK) {
        FILINFO info;
        while ((result = f_readdir(&directory, &info)) == FR_OK && info.fname[0]) {
            uint32_t id;
            if (!logEntry(info, id)) continue;
            char file[40];
            if (!path(id, file, sizeof file) || (result = f_unlink(file)) != FR_OK) break;
            ++erased;
        }
        if (f_closedir(&directory) != FR_OK) result = FR_DISK_ERR;
    }
    refresh();
    if (result != FR_OK) error_ = tr(TextId::LogDeleteFailed);
    return erased;
}
void QcFileBrowser::close() {
    if (fileOpen_) {
        f_close(&file_);
        --storage::openReaders;
    }
    fileOpen_ = viewing_ = false;
    rows_ = selectedRow_ = pageFirst_ = 0;
    pageVisible_ = 0;
}
// The first two lines are the comment and the header; the rows after them are the checks.
bool QcFileBrowser::open() {
    close();
    char file[40];
    error_ = nullptr;
    if (!count_ || !path(numbers_[selected_], file, sizeof file)) return false;
    selectedName();
    if (f_open(&file_, file, FA_READ) != FR_OK) { error_ = tr(TextId::LogInvalidCsv); return false; }
    fileOpen_ = true;
    ++storage::openReaders;
    uint8_t buffer[512];
    uint32_t offset = 0, lineStart = 0, line = 0;
    bool filled = false;
    const auto endLine = [&]() {
        if (line >= 2) {
            const uint32_t index = line - 2;
            if (index >= MaxViewRows) return;
            if (index % Stride == 0) checkpoints_[index / Stride] = lineStart;
            rows_ = index + 1;
        }
        ++line;
    };
    while (rows_ < MaxViewRows) {
        UINT got = 0;
        if (f_read(&file_, buffer, sizeof buffer, &got) != FR_OK) { error_ = tr(TextId::LogInvalidCsv); close(); return false; }
        if (!got) break;
        for (UINT i = 0; i < got && rows_ < MaxViewRows; ++i) {
            const uint8_t c = buffer[i];
            if (++offset - lineStart > RowBytes || !c) {
                error_ = tr(TextId::LogInvalidCsv);
                close();
                return false;
            }
            if (c == '\n') { endLine(); lineStart = offset; filled = false; }
            else if (c != '\r') filled = true;
        }
    }
    if (filled) endLine();
    viewing_ = true;
    selectedRow_ = 0;
    if (rows_ && readPage(0)) return true;
    error_ = tr(TextId::LogInvalidCsv);
    close();
    return false;
}
bool QcFileBrowser::readPage(uint32_t first) {
    pageVisible_ = 0;
    pageFirst_ = first;
    if (!rows_ || first >= rows_ || first / Stride >= MaxCheckpoints) return true;
    if (f_lseek(&file_, checkpoints_[first / Stride]) != FR_OK) return false;
    unsigned skip = first % Stride;
    char line[RowBytes + 1];
    size_t length = 0;
    uint8_t buffer[256];
    const auto visible = std::min<uint32_t>(Rows, rows_ - first);
    while (pageVisible_ < visible) {
        UINT got = 0;
        if (f_read(&file_, buffer, sizeof buffer, &got) != FR_OK) return false;
        if (!got) {
            if (length && !skip) { line[length] = 0; parse(pageVisible_++, line); }
            break;
        }
        for (UINT i = 0; i < got && pageVisible_ < visible; ++i) {
            const char c = char(buffer[i]);
            if (c == '\n') {
                if (skip) --skip;
                else { line[length] = 0; parse(pageVisible_++, line); }
                length = 0;
            } else if (c != '\r') {
                if (length + 1 < sizeof line) line[length++] = c;
                else return false;
            }
        }
    }
    return pageVisible_ == visible;
}
// A malformed record still consumes its row but never becomes a zero or a FAIL.
void QcFileBrowser::parse(unsigned slot, char *text) {
    char *field[8] = {};
    unsigned n = 0;
    for (char *p = text; n < 8;) {
        field[n++] = p;
        char *comma = std::strchr(p, ',');
        if (!comma) break;
        *comma = 0;
        p = comma + 1;
    }
    names_[slot][0] = 0;
    std::snprintf(values_[slot], sizeof values_[slot], "?");
    if (n < 7 || !*field[0] || std::strspn(field[0], "0123456789") != std::strlen(field[0])) return;
    auto function = dmm::Function::Unknown;
    for (unsigned i = 0; i < MeterFunctionCount; ++i) if (!std::strcmp(MeterFunctions[i].key, field[1])) function = dmm::Function(i);
    double lower, upper;
    if (function == dmm::Function::Unknown || !number(field[4], lower) || !number(field[5], upper)) return;
    if (!strcasecmp(field[2], "SETUP")) { // Line 0: the parameters, "#0 ±5.0%" or "#0 Min-Max" and the limits.
        const char *method = n >= 8 ? field[7] : "";
        char name[64];
        if (!std::strncmp(method, "tolerance ", 10)) std::snprintf(name, sizeof name, "#0 \xC2\xB1%.8s", method + 10);
        else std::snprintf(name, sizeof name, "#0 %s-%s", tr(TextId::QcLow), tr(TextId::QcHigh));
        utf8::copy(names_[slot], sizeof names_[slot], name); // Whole characters only.
        char low[20], high[20];
        ui::QcText::value(function, lower, low, sizeof low, fahrenheit_);
        ui::QcText::value(function, upper, high, sizeof high, fahrenheit_);
        std::snprintf(values_[slot], sizeof values_[slot], "%s..%s", low, high);
        return;
    }
    const bool pass = !strcasecmp(field[2], "PASS");
    double value;
    if ((!pass && strcasecmp(field[2], "FAIL")) || !number(field[3], value)) return;
    std::snprintf(names_[slot], sizeof names_[slot], "#%.10s %s", field[0], tr(pass ? TextId::QcPass : TextId::QcFail));
    ui::QcText::value(function, value, values_[slot], sizeof values_[slot], fahrenheit_);
}
bool QcFileBrowser::record(char *text, Record &out) {
    char *field[8] = {};
    unsigned n = 0;
    for (char *p = text; n < 8;) {
        field[n++] = p;
        char *comma = std::strchr(p, ',');
        if (!comma) break;
        *comma = 0;
        p = comma + 1;
    }
    if (n < 7 || !*field[0] || std::strspn(field[0], "0123456789") != std::strlen(field[0])) return false;
    out = Record();
    for (unsigned i = 0; i < MeterFunctionCount; ++i) if (!std::strcmp(MeterFunctions[i].key, field[1])) out.function = dmm::Function(i);
    if (out.function == dmm::Function::Unknown || !number(field[4], out.low) || !number(field[5], out.high)) return false;
    if (!strcasecmp(field[2], "SETUP")) {
        out.setup = true;
        out.tolerance = n >= 8 && !std::strncmp(field[7], "tolerance", 9);
        return true;
    }
    out.pass = !strcasecmp(field[2], "PASS");
    return (out.pass || !strcasecmp(field[2], "FAIL")) && number(field[3], out.value);
}
// The whole file read line by line (its own handle: the viewer's page stays where it is).
bool QcFileBrowser::statistics(dmm::QcStatistics &statistics, dmm::Function &function, bool &tolerance) {
    char file[40];
    error_ = nullptr;
    if (!count_ || !path(numbers_[selected_], file, sizeof file)) return false;
    FIL handle;
    if (f_open(&handle, file, FA_READ) != FR_OK) { error_ = tr(TextId::LogInvalidCsv); return false; }
    ++storage::openReaders;
    statistics.reset(0, 0);
    function = dmm::Function::Unknown;
    tolerance = false;
    bool started = false, ok = true;
    char line[RowBytes + 1];
    size_t length = 0;
    uint8_t buffer[256];
    const auto take = [&]() {
        line[length] = 0;
        length = 0;
        Record r;
        if (!record(line, r)) return;
        if (r.setup) { tolerance = r.tolerance; return; }
        const double lower = std::min(r.low, r.high), upper = std::max(r.low, r.high);
        if (!started || !statistics.limits(lower, upper) || r.function != function) statistics.reset(lower, upper);
        started = true;
        function = r.function;
        statistics.add(r.value, r.pass);
    };
    for (;;) {
        UINT got = 0;
        if (f_read(&handle, buffer, sizeof buffer, &got) != FR_OK) { ok = false; break; }
        if (!got) break;
        for (UINT i = 0; i < got; ++i) {
            const char c = char(buffer[i]);
            if (c == '\n') take();
            else if (c != '\r' && length < RowBytes) line[length++] = c;
        }
    }
    if (length) take();
    f_close(&handle);
    --storage::openReaders;
    if (!ok) error_ = tr(TextId::MsgFileReadFailed);
    return ok;
}
bool QcFileBrowser::moveCheck(int delta) {
    if (!viewing_ || !rows_) return false;
    const int64_t target = std::clamp<int64_t>(int64_t(selectedRow_) + delta, 0, int64_t(rows_) - 1);
    if (uint32_t(target) == selectedRow_) return false;
    selectedRow_ = uint32_t(target);
    const uint32_t first = selectedRow_ - selectedRow_ % Rows;
    if (first != pageFirst_ && !readPage(first)) {
        error_ = tr(TextId::MsgFileReadFailed);
        close();
    }
    return true;
}
ui::ImageList QcFileBrowser::list() const {
    ui::ImageList page;
    page.location = storage::Layout::Logs;
    if (viewing_) {
        page.location = "";
        page.empty = tr(TextId::MsgNoRecords);
        page.visible = pageVisible_;
        page.first = pageFirst_;
        page.selected = selectedRow_;
        page.total = rows_;
        for (unsigned i = 0; i < pageVisible_; ++i) { page.names[i] = names_[i]; page.values[i] = values_[i]; }
        return page;
    }
    page.empty = error_ ? error_ : tr(TextId::MsgNoQcFiles);
    page.total = count_;
    page.selected = selected_;
    page.first = selected_ - selected_ % Rows;
    page.visible = std::min<unsigned>(Rows, count_ - std::min(count_, page.first));
    for (unsigned i = 0; i < page.visible; ++i) {
        std::snprintf(names_[i], sizeof names_[i], "QC%05lu.CSV", (unsigned long)numbers_[page.first + i]);
        values_[i][0] = 0;
        page.names[i] = names_[i];
        page.values[i] = values_[i];
    }
    return page;
}
} // namespace openosc
