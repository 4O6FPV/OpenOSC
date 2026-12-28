#if OPENOSC_PLUGINS
#include "openosc/plugin/result_log.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/plugin/session.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/storage/open_readers.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace openosc::plugin {
namespace {
constexpr uint32_t MaxBytes = 256 * 1024;
constexpr char Header[] = "uptime_ms,plugin,revision,channel,sequence,status,label1,value1,unit1,label2,value2,unit2\r\n";

// All text comes from a module. Quote embedded delimiters and keep formulas inert in spreadsheets.
class Row {
public:
    void text(const char *s) {
        put('"');
        const char first = s[std::strspn(s, " ")];
        if (first && std::strchr("=+-@", first)) put('\'');
        for (; *s; ++s) {
            if (*s == '"') put('"');
            put(*s);
        }
        put('"');
    }
    void number(double x) {
        if (!std::isfinite(x)) return;
        char value[32];
        const size_t n = Decimal::number(x, value, sizeof value);
        for (size_t i = 0; i < n; ++i) put(value[i]);
    }
    void put(char c) {
        if (size < sizeof data) data[size] = c;
        ++size;
    }
    char data[448];
    unsigned size = 0;
};

bool store(FIL &file, const char *text, unsigned length) {
    UINT written = 0;
    return f_write(&file, text, length, &written) == FR_OK && written == length;
}
} // namespace

bool ResultLog::append(const Session &session, uint32_t now) {
    if (!session.active() || !session.armed() || !(session.manifest()->features & OSC_FEATURE_LOG)) return false;
    if (storage::openReaders) return false;
    const auto &m = *session.manifest();
    Row row;
    row.number(now); row.put(',');
    row.text(m.id); row.put(',');
    row.number(m.revision); row.put(',');
    row.number(session.channel()); row.put(',');
    row.number(session.tick() ? 0 : session.record()); row.put(',');
    row.text(session.status());
    for (unsigned i = 0; i < Session::Readouts; ++i) {
        row.put(',');
        if (i < session.readouts()) row.text(session.readoutLabel(i));
        row.put(',');
        if (i < session.readouts()) row.number(session.readout(i));
        row.put(',');
        if (i < session.readouts()) row.text(session.readoutUnit(i));
    }
    row.put('\r'); row.put('\n');
    return row.size <= sizeof row.data && bytes_ + row.size <= MaxBytes && write(row.data, row.size, now);
}

bool ResultLog::write(const char *row, unsigned length, uint32_t now) {
    FIL file{};
    if (bytes_) {
        if (f_open(&file, path_, FA_WRITE | FA_OPEN_EXISTING) != FR_OK) return false;
        if (f_size(&file) != bytes_ || f_lseek(&file, bytes_) != FR_OK) {
            f_close(&file);
            return false;
        }
    } else {
        if (storage::ensureDirectory(storage::Layout::Logs) != FR_OK) return false;
        FRESULT result = FR_EXIST;
        for (unsigned attempt = 0; attempt < 8 && result == FR_EXIST; ++attempt) {
            std::snprintf(path_, sizeof path_, "%s/OPL%05lu.CSV", storage::Layout::Logs, (unsigned long)((now + attempt) % 100000));
            result = f_open(&file, path_, FA_WRITE | FA_CREATE_NEW);
        }
        if (result != FR_OK) return false;
    }
    bool ok = (bytes_ || store(file, Header, sizeof Header - 1)) && store(file, row, length);
    if (!ok && f_lseek(&file, bytes_) == FR_OK) f_truncate(&file);
    const auto end = f_tell(&file);
    ok = f_close(&file) == FR_OK && ok;
    if (ok) bytes_ = end;
    return ok;
}
} // namespace openosc::plugin
#endif
