#include "openosc/application/awg_files.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/storage/open_readers.hpp"
#include "openosc/generator/waveform.hpp"
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace openosc {
using Layout = storage::Layout;
namespace {
// `out` = folder, "/" (only after a folder), name and suffix; false (and "") when it does not fit.
bool join(char *out, size_t capacity, const char *folder, const char *name, const char *suffix = "") {
    const size_t a = std::strlen(folder), slash = a ? 1 : 0, b = std::strlen(name), c = std::strlen(suffix);
    if (a + slash + b + c >= capacity) { out[0] = 0; return false; }
    std::memcpy(out, folder, a);
    if (slash) out[a] = '/';
    std::memcpy(out + a + slash, name, b);
    std::memcpy(out + a + slash + b, suffix, c + 1);
    return true;
}
} // namespace
uint32_t AwgFiles::suggestedRate(const char *name) {
    if (!supportedName(name)) return 0;
    const char *end = name + std::strlen(name) - 4; // The stem: before ".CSV".
    if (end - name < 4 || strncasecmp(end - 3, "SPS", 3)) return 0; // A number before "Sps" at least.
    end -= 3;
    uint64_t scale = 1;
    if (end[-1] == 'k' || end[-1] == 'K') scale = 1000;
    else if (end[-1] == 'M' || end[-1] == 'm') scale = 1000000;
    if (scale != 1) --end;
    const char *start = end;
    const auto numeric = [](char c) { return (c >= '0' && c <= '9') || c == '.'; };
    while (start > name && numeric(start[-1])) --start;
    // Reject a number glued to a letter, including an exponent such as "1e3".
    if (start == end || (start > name && std::isalnum(static_cast<unsigned char>(start[-1])))) return 0;
    constexpr unsigned MaximumDigits = 12; // 10^12 x 10^6 stays far below 2^64.
    uint64_t mantissa = 0, divisor = 1;
    unsigned digits = 0, decimals = 0;
    bool point = false;
    for (const char *c = start; c < end; ++c) {
        if (*c == '.') {
            if (point || !digits) return 0; // A second point, or none before it (".5kSps").
            point = true;
            continue;
        }
        if (++digits > MaximumDigits) return 0;
        mantissa = mantissa * 10 + unsigned(*c - '0');
        if (point) { ++decimals; divisor *= 10; }
    }
    if (point && !decimals) return 0; // "8.kSps".
    const uint64_t scaled = mantissa * scale;
    if (scaled % divisor) return 0; // Not a whole number of S/s ("1.5Sps", "8.1925kSps").
    const uint64_t rate = scaled / divisor;
    if (rate > UINT32_MAX || !generator::ArbitraryLimits::rate(uint32_t(rate))) return 0;
    return uint32_t(rate);
}
void AwgFiles::absolute(char *out, size_t capacity) const {
    if (!folder_[0]) std::snprintf(out, capacity, "%s", Layout::Awg);
    else join(out, capacity, Layout::Awg, folder_); // A checked path: it fits AbsoluteBytes.
}
void AwgFiles::row(const char *name, uint32_t bytes, uint32_t stamp, bool folder) {
    if (rolling_ && count_ % PageSize == 0) { first_ = count_; visible_ = 0; } // Looking: each page in turn.
    if (count_ >= first_ && visible_ < PageSize) {
        join(names_[visible_], NameBytes, "", name, folder ? "/" : ""); // Checked to fit in scan.
        sizes_[visible_] = bytes; stamps_[visible_] = stamp; folders_[visible_++] = folder;
    }
    ++count_;
}
bool AwgFiles::listedFile(const FILINFO &info, char (&relative)[NameBytes]) const {
    return !(info.fattrib & (AM_HID | AM_SYS | AM_DIR)) &&
           join(relative, sizeof relative, folder_, info.fname) && supportedName(relative);
}
bool AwgFiles::scan(unsigned first, const char *find) {
    count_ = visible_ = fileCount_ = 0; first_ = first; found_ = None; rolling_ = find != nullptr;
    if (!fs_.mounted()) return fail(tr(TextId::MsgStorageNotAvailable));
    char path[AbsoluteBytes];
    absolute(path, sizeof path); // folder_ is a checked path: it fits.
    DIR directory{};
    FRESULT result = f_opendir(&directory, path);
    const bool gone = result == FR_NO_PATH && folder_[0];
    if (gone) { // The folder went (a computer, the file manager): the top, with the reason at the end.
        folder_[0] = 0;
        selected_ = first_ = 0;
        find = nullptr; rolling_ = false;
        absolute(path, sizeof path);
        result = f_opendir(&directory, path);
    }
    if (result == FR_NO_PATH) { // The first time: the directory a computer copies the files into.
        if (storage::ensureDirectory(Layout::Awg) != FR_OK) return fail(tr(TextId::MsgCannotCreateOpenoscAwg));
        return !gone || fail(tr(TextId::MsgCannotReadOpenoscAwg));
    }
    if (result != FR_OK) return fail(tr(TextId::MsgCannotReadOpenoscAwg));
    if (folder_[0]) row("..", 0, 0, true);
    const size_t base = folder_[0] ? std::strlen(folder_) + 1 : 0; // "folder/" before a name.
    constexpr size_t FileRoom = sizeof "/x.csv" - 1; // A folder's path leaves room for a file in it.
    FILINFO info{};
    while ((result = f_readdir(&directory, &info)) == FR_OK && info.fname[0]) {
        if (info.fattrib & (AM_HID | AM_SYS)) continue;
        const size_t length = std::strlen(info.fname);
        if (info.fattrib & AM_DIR) {
            if (base + length + FileRoom >= NameBytes || !generator::AwgFilename::part(info.fname, length)) continue;
            const bool match = find && found_ == None && !std::strcmp(info.fname, find);
            if (match) found_ = count_;
            row(info.fname, 0, 0, true);
            if (match) rolling_ = false; // Its page stays.
            continue;
        }
        char relative[NameBytes];
        if (!listedFile(info, relative)) continue;
        ++fileCount_;
        row(info.fname, uint32_t(info.fsize), uint32_t(info.fdate) << 16 | info.ftime, false);
    }
    const FRESULT closed = f_closedir(&directory);
    rolling_ = false;
    if (result == FR_OK && closed == FR_OK && !gone) return true;
    fileCount_ = 0; // Never offer Delete All on a partial listing.
    return fail(tr(TextId::MsgCannotReadOpenoscAwg));
}
void AwgFiles::locate() {
    path_[0] = 0;
    if (!count_ || directory() || selected_ - first_ >= visible_) return;
    join(path_, sizeof path_, folder_, names_[selected_ - first_]); // Checked in scan.
}
bool AwgFiles::writable() {
    if (!fs_.mounted()) return fail(tr(TextId::MsgStorageNotAvailable));
    if (fs_.readOnly()) return fail(tr(TextId::MsgCheckFatRecovery));
    if (storage::openReaders) return fail(tr(TextId::MsgAFileIsOpenOverUsb));
    return true;
}
bool AwgFiles::eraseSelected() {
    error_ = nullptr;
    if (reading() || clearing_ || !*path_) return fail(tr(TextId::MsgNoFileSelected));
    close(); // Drop any preview before unlinking its file.
    if (!writable()) return false;
    char full[AbsoluteBytes], relative[NameBytes];
    FILINFO info{};
    // FatFs also unlinks empty directories. Check that this is still the listed file.
    if (!join(full, sizeof full, Layout::Awg, path_) || f_stat(full, &info) != FR_OK ||
        !listedFile(info, relative) || std::strcmp(relative, path_) || info.fsize != bytes() ||
        (uint32_t(info.fdate) << 16 | info.ftime) != stamp() || f_unlink(full) != FR_OK)
        return fail(tr(TextId::MsgCannotDeleteFile));
    return true;
}
bool AwgFiles::beginClear() {
    error_ = nullptr;
    if (reading() || clearing_ || !fileCount_) return fail(tr(TextId::MsgNoCsvFiles));
    close();
    if (!writable()) return false;
    char folder[AbsoluteBytes];
    absolute(folder, sizeof folder);
    if (f_opendir(&clearDir_, folder) != FR_OK) return fail(tr(TextId::MsgCannotReadOpenoscAwg));
    clearing_ = true;
    erased_ = 0;
    return true;
}
bool AwgFiles::stopClear() {
    if (!clearing_) return true;
    clearing_ = false;
    return f_closedir(&clearDir_) == FR_OK || fail(tr(TextId::MsgCannotReadOpenoscAwg));
}
bool AwgFiles::clearStep(char (&removed)[NameBytes]) {
    removed[0] = 0;
    if (!clearing_) return false;
    if (!writable()) { stopClear(); return false; }
    // FatFs leaves the directory cursor past the entry just read. Bound skipped entries too.
    FILINFO info{};
    for (unsigned i = 0; i < 8; ++i) {
        if (f_readdir(&clearDir_, &info) != FR_OK || !info.fname[0]) {
            stopClear();
            return fail(tr(TextId::MsgCannotReadOpenoscAwg)); // Fewer files than confirmed.
        }
        char relative[NameBytes], full[AbsoluteBytes];
        if (!listedFile(info, relative)) continue;
        if (!join(full, sizeof full, Layout::Awg, relative) || f_unlink(full) != FR_OK) {
            stopClear();
            return fail(tr(TextId::MsgCannotDeleteFile));
        }
        std::strcpy(removed, relative);
        return ++erased_ < fileCount_ || stopClear();
    }
    return true;
}
bool AwgFiles::refresh() {
    if (clearing_) return false;
    if (previewing()) close();
    error_ = nullptr;
    return settle(scan(selected_ / PageSize * PageSize));
}
// After a scan (`ok`: its result, error() kept): the page with the selection, read again only when the
// selection is past the end or on another page.
bool AwgFiles::settle(bool ok) {
    if (!count_) selected_ = 0;
    else if (selected_ >= count_) selected_ = count_ - 1;
    if (count_ && selected_ / PageSize * PageSize != first_) ok = scan(selected_ / PageSize * PageSize) && ok;
    if (!count_) first_ = 0;
    locate();
    return ok;
}
bool AwgFiles::move(int direction) {
    error_ = nullptr; // Not a preview's reason: false with error() is a failed page.
    if (!count_ || !direction || reading() || clearing_) return false;
    if (previewing()) close();
    selected_ = direction > 0 ? (selected_ + 1) % count_ : (selected_ + count_ - 1) % count_;
    if (selected_ / PageSize * PageSize != first_) return refresh();
    locate();
    return true;
}
bool AwgFiles::enter() {
    error_ = nullptr;
    if (reading() || clearing_ || !directory()) return false;
    if (previewing()) close();
    const char *row = names_[selected_ - first_];
    char child[NameBytes]{}; // Going up: the folder left, selected again.
    if (!std::strcmp(row, "../")) {
        char *slash = std::strrchr(folder_, '/');
        std::snprintf(child, sizeof child, "%s", slash ? slash + 1 : folder_);
        *(slash ? slash : folder_) = 0;
    } else {
        const size_t base = std::strlen(folder_), slash = base ? 1 : 0, length = std::strlen(row) - 1; // Without its "/".
        if (base + slash + length >= sizeof folder_) return false; // Checked in scan: never.
        if (slash) folder_[base] = '/';
        std::memcpy(folder_ + base + slash, row, length);
        folder_[base + slash + length] = 0;
    }
    // One pass: into a folder, its first page; up, the page of the folder left (another pass only
    // when that folder is gone too).
    const bool ok = scan(0, child[0] ? child : nullptr);
    selected_ = found_ != None ? found_ : 0;
    return settle(ok);
}
ui::ImageList AwgFiles::list() const {
    ui::ImageList page;
    page.visible = visible_; page.selected = selected_; page.first = first_; page.total = count_;
    page.empty = tr(TextId::MsgNoCsvFiles); page.location = location();
    for (unsigned i = 0; i < visible_; ++i) {
        page.names[i] = names_[i];
        const uint32_t bytes = sizes_[i];
        if (folders_[i]) values_[i][0] = 0;
        else if (bytes < 1024) std::snprintf(values_[i], sizeof values_[i], "%lu B", (unsigned long)bytes);
        else std::snprintf(values_[i], sizeof values_[i], "%lu KiB", (unsigned long)((bytes + 1023) / 1024));
        page.values[i] = values_[i];
    }
    return page;
}
bool AwgFiles::open() {
    close();
    error_ = nullptr;
    if (!path_[0]) return fail(tr(TextId::MsgNoFileSelected));
    if (sizes_[selected_ - first_] > generator::ArbitraryCsv::MaximumBytes) return fail(tr(TextId::MsgFileLargerThan64Kib));
    return open(path_);
}
bool AwgFiles::open(const char *path) {
    if (clearing_) return false;
    close();
    error_ = nullptr;
    if (!supportedName(path)) return fail(tr(TextId::MsgNoFileSelected));
    char full[AbsoluteBytes];
    std::snprintf(full, sizeof full, "%s/%s", Layout::Awg, path); // supportedName: under NameBytes.
    if (!fs_.mounted() || f_open(&file_, full, FA_READ) != FR_OK) return fail(tr(TextId::MsgCannotOpenFile));
    open_ = true;
    if (f_size(&file_) > generator::ArbitraryCsv::MaximumBytes) {
        close();
        return fail(tr(TextId::MsgFileLargerThan64Kib));
    }
    csv_.begin();
    return true;
}
bool AwgFiles::openPreview() {
    if (!open()) return false;
    preview_ = true;
    return true;
}
AwgFiles::Step AwgFiles::read(generator::CodeSink &sink, uint32_t budget) {
    if (!open_) { fail(tr(TextId::MsgNoFileOpen)); return Step::Failed; }
    bool ok = true, end = false;
    while (ok && !end && budget) {
        UINT count = 0;
        const UINT want = UINT(budget < sizeof chunk_ ? budget : sizeof chunk_);
        if (f_read(&file_, chunk_, want, &count) != FR_OK) { close(); fail(tr(TextId::MsgFileReadFailed)); return Step::Failed; }
        budget -= count;
        end = count < want;
        ok = csv_.feed(chunk_, count, sink);
    }
    if (ok && end) ok = csv_.finish(sink);
    if (!ok) {
        const auto e = csv_.error();
        if (e == generator::ArbitraryCsv::Error::TooFew || e == generator::ArbitraryCsv::Error::Size || e == generator::ArbitraryCsv::Error::Stage)
            i18n::format<TextId::AwgNotLoaded>(message_, sizeof message_, tr(generator::ArbitraryCsv::text(e)));
        else i18n::format<TextId::AwgLineError>(message_, sizeof message_, i18n::Integer(long(csv_.line())), tr(generator::ArbitraryCsv::text(e)));
        close();
        error_ = message_;
        return Step::Failed;
    }
    if (!end) return Step::More;
    close();
    return Step::Done;
}
void AwgFiles::close() {
    if (open_) f_close(&file_);
    open_ = preview_ = false;
}
bool AwgPreview::put(unsigned index, uint16_t code) {
    if (!codes_ || index >= generator::ArbitraryLimits::MaximumPoints) return false; // ArbitraryCsv stops before.
    codes_[index] = code;
    return true;
}
void AwgPreview::release(AwgFiles &files) {
    if (files.previewing()) files.close();
    codes_ = nullptr;
    path_[0] = 0; // Not current: read again, after Delay, once lent.
    state_ = State::Waiting;
}
bool AwgPreview::fail(const char *reason) {
    std::snprintf(note_, sizeof note_, "%s", reason ? reason : "");
    state_ = State::Failed;
    return true;
}
bool AwgPreview::current(const AwgFiles &files) const {
    return !std::strcmp(files.path(), path_) && files.bytes() == bytes_ && files.stamp() == stamp_;
}
bool AwgPreview::service(AwgFiles &files, uint32_t now) {
    if (!current(files)) { // Another selection: describe() shows no waveform until it has rested.
        if (files.previewing()) files.close();
        std::snprintf(path_, sizeof path_, "%s", files.path());
        bytes_ = files.bytes(); stamp_ = files.stamp();
        points_ = 0;
        wait(now);
        return false;
    }
    switch (state_) {
    case State::Waiting:
        if (!path_[0] || !codes_ || files.reading() || int32_t(now - due_) < 0) return false;
        if (!files.openPreview()) return fail(files.error()); // Over 64 KiB, gone, no storage.
        state_ = State::Reading;
        return false;
    case State::Reading: {
        if (!files.previewing() || !codes_) { wait(now); return false; } // A load took the reader: again after it.
        const auto step = files.read(*this);
        if (step == AwgFiles::Step::More) return false;
        if (step == AwgFiles::Step::Failed) return fail(files.error()); // "Line 3: code above 4095".
        points_ = files.points();
        i18n::format<TextId::GeneratorPoints>(note_, sizeof note_, i18n::Integer(long(points_)));
        state_ = State::Ready;
        return true;
    }
    default: return false;
    }
}
void AwgPreview::describe(ui::ImageList &page, const AwgFiles &files) const {
    auto &waveform = page.waveform;
    waveform.shown = files.count() != 0;
    if (!waveform.shown) return;
    waveform.title = files.name();
    if (!files.path()[0] || !current(files)) return; // A folder, or not read yet: the name alone.
    if (state_ == State::Ready) { waveform.codes = codes_; waveform.points = points_; }
    if (state_ == State::Ready || state_ == State::Failed) waveform.note = note_;
}
} // namespace openosc
