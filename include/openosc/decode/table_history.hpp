#pragma once
#include "openosc/decode/settings.hpp"
#include "openosc/decode/table_text.hpp"

namespace openosc::decoding {
// Rows of earlier results for the live Table (GitHub #477): sparse RS-485 messages stay listed across
// the records without events between them. Each published result with events adds the rows of its whole
// messages once (its revision), formatted when it is published. A message is a run of events closer than
// one character frame; it is whole with a frame of idle before and after it inside the record and no
// event cut or open. A message the record began or ended inside (a record shorter than
// the burst, a trigger inside it) is a slice: it stays a live row of its record and is never listed.
// A result containing a slice sets cut(). A listed row's time cell says "hist": a row of an earlier
// record has no time on the axis of the record on show. At most Rows rows, the oldest dropped first.
// Display text only: the published result, its Detail, Jump, CSV and SCPI stay those of the record on
// show. A result already on show when the list starts or resumes (pause) is not added: it was not seen
// arriving live. Kept compact (the ID, DATA and status cells only): the firmware has it in ITCM.
class TableHistory {
public:
    static constexpr unsigned Rows = 12;
    // A display pass: `shown` is the published result (nullptr: none, a clear) at `revision`, framed by
    // `uart` (its ascii picks the data format). Other settings, another record generation or another data
    // format start the list again.
    void observe(const ResultSet *shown, uint32_t revision, const UartSettings &uart);
    void pause() { primed_ = false; } // Not on show (HOLD, a trace, a menu): the next result is a baseline.
    void clear();
    // The rows listed above the live rows: every row but those of the result at `revision` (on show live).
    unsigned rows(uint32_t revision) const { return count_ - (revision == latest_ ? latestRows_ : 0u); }
    void row(unsigned index, TableText::Line &out) const; // Oldest first, as a Table row.
    // The newest result with events contained a message cut by its record.
    bool cut() const { return cut_; }
    uint8_t version() const { return version_; } // Changes with the rows or cut() (a redraw).
private:
    static constexpr unsigned From = 2 + TableText::Time, Width = TableText::Columns - From; // TableText::row's ID onwards.
    void push(const ResultSet &set, unsigned index);
    void empty();
    char text_[Rows][Width];
    uint32_t revision_ = 0, latest_ = 0, settingsHash_ = 0, generation_ = 0;
    uint8_t head_ = 0, count_ = 0, latestRows_ = 0, version_ = 0;
    bool primed_ = false, ascii_ = false, cut_ = false;
};
} // namespace openosc::decoding
