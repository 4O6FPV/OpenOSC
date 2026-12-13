#pragma once
#include "openosc/i18n/text_id.hpp"

namespace openosc::i18n {
// The generated tables (src/i18n/catalog.cpp, scripts/i18n.py), per language: its code, its own name,
// a blob of NUL-terminated UTF-8 texts and offsets in it (16 or 32 bits each). `full` has the full
// text of every TextId. Identifiers whose short or compact text differs from the full text have a bit
// in `alternateKeys`; `alternates` gives their short and compact offsets, in identifier order, and
// `alternateRanks` counts the bits before each word. A text may be the end of a longer one. The three
// highest offset values name English's full, short or compact text of the same TextId (englishVariant).
// Every table is constant: it stays in flash.
inline constexpr unsigned VariantCount = 3;
inline constexpr unsigned AlternateWords = (TextCount + 31) / 32;
struct Catalog {
    const char *code, *name;
    const char *text;
    uint32_t textBytes;
    const void *full, *alternates;
    const uint32_t *alternateKeys;
    const uint16_t *alternateRanks;
    uint8_t offsetBytes;
};
// The variant (0..VariantCount-1) of English's text an offset of `offsetBytes` bytes names, or -1.
constexpr int englishVariant(uint32_t offset, uint8_t offsetBytes) {
    const uint32_t last = offsetBytes == 2 ? 0xffffU : 0xffffffffU;
    return last - offset < VariantCount ? int(last - offset) : -1;
}
extern const Catalog Catalogs[];
extern const unsigned CatalogCount;
} // namespace openosc::i18n
