#include "openosc/decode/table_history.hpp"
#include <cstdio>
#include <cstring>

namespace openosc::decoding {
void TableHistory::empty() {
    if (!count_) return;
    head_ = count_ = latestRows_ = 0;
    ++version_;
}
void TableHistory::clear() {
    empty();
    primed_ = false;
}
void TableHistory::observe(const ResultSet *shown, uint32_t revision, bool ascii) {
    if (!shown) { // Cleared: other settings or a new source. The next result is new.
        empty();
        primed_ = true; revision_ = revision;
        return;
    }
    if (shown->settingsHash() != settingsHash_ || shown->key().generation != generation_ || ascii != ascii_) {
        empty();
        settingsHash_ = shown->settingsHash(); generation_ = shown->key().generation; ascii_ = ascii;
    }
    if (!primed_) { primed_ = true; revision_ = revision; return; }
    if (revision == revision_) return;
    revision_ = revision;
    if (shown->status != DecodeStatus::Done || !shown->count()) return;
    const unsigned count = shown->count(), first = count > Rows ? count - Rows : 0;
    for (unsigned i = first; i < count; ++i) push(*shown, i);
    latest_ = revision; latestRows_ = uint8_t(count - first);
    ++version_;
}
void TableHistory::push(const ResultSet &set, unsigned index) {
    TableText::Line line;
    TableText::row(set, index, TableText::unit(set), false, line, ascii_);
    std::memcpy(text_[(head_ + count_) % Rows], line + From, Width);
    if (count_ < Rows) ++count_;
    else head_ = uint8_t((head_ + 1) % Rows);
}
void TableHistory::row(unsigned index, TableText::Line &out) const {
    std::snprintf(out, sizeof out, " %*s ", int(TableText::Time), "hist");
    std::memcpy(out + From, text_[(head_ + index) % Rows], Width);
    out[TableText::Columns] = 0;
}
} // namespace openosc::decoding
