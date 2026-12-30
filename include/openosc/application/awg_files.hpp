#pragma once
#include "openosc/generator/arbitrary.hpp"
#include "openosc/generator/awg_filename.hpp"
#include "openosc/storage/filesystem.hpp"
#include "openosc/ui/images/browser.hpp"

namespace openosc {
// GEN > Waveform > AWG file (both boards, GitHub #175, docs/AWG.md): the waveform files in /openosc/AWG
// and its folders (GitHub #666: "../" first below it, then the folders as "name/" and *.CSV files, a
// page of names at a time, as the screenshots' list; only what a 71-byte AwgFilename path reaches,
// so the file loaded can always be remembered) and the chosen one read in slices
// (SliceBytes a main-loop pass) through ArbitraryCsv into the generator's stage. While the list shows,
// a file is held only for the selected one's preview (openPreview, AwgPreview), read the same way. The
// controller owns one only while the list is open (from the LVGL heap: no DTCM, no acquisition memory)
// and gives the codes their stage (generator::Output::beginArbitrary).
class AwgFiles {
public:
    static constexpr unsigned PageSize = ui::ImageList::Rows, NameBytes = generator::AwgFilename::Capacity;
    static constexpr uint32_t SliceBytes = 2048; // A pass's share: well under a millisecond of NOR reading.
    explicit AwgFiles(Filesystem &fs) : fs_(fs) {}
    ~AwgFiles() { stopClear(); close(); }
    AwgFiles(const AwgFiles &) = delete;
    AwgFiles &operator=(const AwgFiles &) = delete;
    static bool supportedName(const char *path) { return generator::AwgFilename::supported(path); }
    // The sample rate a file name suggests (GitHub #661), in S/s: a supported name whose stem ends in
    // <number>[k|M]Sps, the number at the start or after a character that is neither a letter, a digit
    // nor a dot ("Sweep_8192Sps.csv", "Sweep_8.192kSps.csv", "CHORD-1MSPS.CSV"). The number is decimal
    // with at most one point and digits on both sides of it; k and K are 10^3, M and m 10^6 (a milli
    // rate is never a supported one); "Sps" in any case. Fixed-point, exact: 0 for any other name, a
    // rate that is not a whole number of S/s, or one outside the board's ArbitraryLimits (its highest
    // run mode; the caller checks the clock that runs). A path's folders change nothing.
    static uint32_t suggestedRate(const char *name);
    // These drop a preview's reading (the selection it read may change).
    bool refresh();            // The page with the selection (the directory made when missing). False: error().
    bool move(int direction);  // Wraps, as the screenshots' list. Refused during a load.
    // MENU on a folder: into it, or up from "../" with the folder left selected. False: error() (the
    // folder gone: the top of /openosc/AWG).
    bool enter();
    ui::ImageList list() const;
    // The selected row as listed ("Sine.csv", "Sweeps/", "../"), the selected file's path from
    // /openosc/AWG ("" on a folder's row), and the folder shown ("" at the top).
    const char *name() const { return count_ && selected_ - first_ < visible_ ? names_[selected_ - first_] : ""; }
    const char *path() const { return path_; }
    const char *folder() const { return folder_; }
    const char *location() const { absolute(location_, sizeof location_); return location_; }
    bool directory() const { return count_ && selected_ - first_ < visible_ && folders_[selected_ - first_]; }
    // The selected file's size and FAT time as listed: with path(), what a preview read.
    uint32_t bytes() const { return path_[0] ? sizes_[selected_ - first_] : 0; }
    uint32_t stamp() const { return path_[0] ? stamps_[selected_ - first_] : 0; }
    unsigned count() const { return count_; } // With "../" below the top.
    unsigned fileCount() const { return fileCount_; } // Listed CSV files across all pages, no folders.
    // After confirmation only. Keep the current list until the caller has handled the removed
    // path (it may be remembered for startup), then refresh on completion, error or cancellation.
    bool eraseSelected();
    bool beginClear();
    bool clearStep(char (&removed)[NameBytes]); // At most one deletion. Empty path if none.
    bool stopClear();
    bool clearing() const { return clearing_; }
    unsigned erased() const { return erased_; }
    // The selected file opened for reading (false: error()); then read() a slice at a time into `sink`
    // until it is done (true) or failed (false, error()); points() the codes it held.
    bool open();
    bool open(const char *path); // Startup: an AwgFilename path, direct lookup, no directory scan or creation.
    // The selected file opened as open() does, for its preview: read() it into the preview's own
    // codes. Any open(), move() or refresh() ends that reading.
    bool openPreview();
    enum class Step : uint8_t { More, Done, Failed };
    Step read(generator::CodeSink &sink, uint32_t budget = SliceBytes);
    void close();
    bool reading() const { return open_ && !preview_; } // A load into the generator's stage.
    bool previewing() const { return open_ && preview_; }
    unsigned points() const { return csv_.points(); }
    const char *error() const { return error_; }
private:
    bool fail(const char *message) { error_ = message; return false; }
    bool writable();
    bool listedFile(const FILINFO &info, char (&relative)[NameBytes]) const;
    // The page from `first`; `find`: a folder whose index goes to found_ (else None), its page listed
    // (rolling_: the pages go by until it is found). The folder gone: the top, false with error().
    bool scan(unsigned first, const char *find = nullptr);
    bool settle(bool ok); // After a scan: the selection's page, error() kept.
    void row(const char *name, uint32_t bytes, uint32_t stamp, bool folder);
    void locate(); // path_ from the selection.
    void absolute(char *out, size_t capacity) const; // "/openosc/AWG" and the folder shown.
    static constexpr unsigned None = ~0U;
    Filesystem &fs_;
    // Absolute paths: "/openosc/AWG/" and a path.
    static constexpr unsigned AbsoluteBytes = sizeof "/openosc/AWG/" - 1 + NameBytes;
    char names_[PageSize][NameBytes]{}; // A folder's with its "/": its path leaves room for a file.
    uint32_t sizes_[PageSize]{}, stamps_[PageSize]{};
    bool folders_[PageSize]{};
    mutable char values_[PageSize][16]{};
    char folder_[NameBytes]{}, path_[NameBytes]{};
    mutable char location_[AbsoluteBytes]{};
    unsigned count_ = 0, selected_ = 0, first_ = 0, visible_ = 0, found_ = None;
    bool rolling_ = false;
    DIR clearDir_{};
    unsigned fileCount_ = 0, erased_ = 0;
    bool clearing_ = false;
    FIL file_{};
    bool open_ = false, preview_ = false;
    generator::ArbitraryCsv csv_;
    char chunk_[512];
    char message_[128]{}; // "Line 12: code above 4095".
    const char *error_ = nullptr;
};
// GitHub #666: the selected file's waveform beside the AWG list before it is loaded. Once the selection
// has rested Delay ms, the file is read through the list's reader (AwgFiles::openPreview) a slice a
// main-loop pass into codes of its own; the generator, its stage and the loaded waveform are never
// touched. A new selection drops the picture at once, a load takes the reader (the preview reads again
// after it). A file is told by its path, size and time as listed: the same name in another folder, or
// a file rewritten and listed again, is read anew. The controller's browser holds one beside its
// AwgFiles, on the LVGL heap, for as long as the list is open, and lends it the codes' memory: none,
// and it reads nothing.
class AwgPreview final : generator::CodeSink {
public:
    static constexpr uint32_t Delay = 200;
    using Codes = uint16_t[generator::ArbitraryLimits::MaximumPoints];
    // The owner's memory for the codes, until it takes it back (release: a load needs it as its
    // scratch); the picture goes with it, and is read again once memory is lent again.
    void lend(Codes &codes) { codes_ = codes; }
    void release(AwgFiles &files);
    // A pass, when no load reads and no question is open: true when describe() has changed.
    bool service(AwgFiles &files, uint32_t now);
    // Into the list's page: the selected row's whole name, then the codes, or why the file cannot load,
    // for the file selected now only.
    void describe(ui::ImageList &page, const AwgFiles &files) const;
private:
    enum class State : uint8_t { Waiting, Reading, Ready, Failed };
    bool put(unsigned index, uint16_t code) override;
    void wait(uint32_t now) { state_ = State::Waiting; due_ = now + Delay; }
    bool fail(const char *reason);
    bool current(const AwgFiles &files) const;
    char path_[AwgFiles::NameBytes]{}; // The file the state is about ("": none, a folder).
    char note_[128]{};                 // "1024 pts", or the reason it cannot load.
    uint16_t *codes_ = nullptr; // Lent: MaximumPoints codes.
    unsigned points_ = 0;
    uint32_t bytes_ = 0, stamp_ = 0, due_ = 0;
    State state_ = State::Waiting;
};
} // namespace openosc
