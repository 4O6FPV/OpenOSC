#pragma once
#include "openosc/storage/filesystem.hpp"
#include <cstdint>

namespace openosc::fonts {
// The localized faces' bitmaps that English does not need, from the font pack (scripts/font_pack.py,
// Recovery publishes it). Every glyph's metrics and English's bitmaps (with the default symbols and the
// languages' own names) are built in: layouts never depend on the pack, and those glyphs are drawn from
// flash at once. The pack this application was built with is found by its CRC, checked whole and
// mapped once (activate(), main loop, volume mounted and locally owned); an LVGL refresh then reads the
// other glyphs through the block device and a small cache of its own, never through FatFs.
// Without a usable pack, or while the language in force needs none (English), they draw nothing and
// nothing is read; the application keeps a language that needs the pack out of force (needs()), so the
// interface stays readable. The verified map stays across language changes.
class ExternalFonts {
public:
    enum class State : uint8_t { Absent, Damaged, Fragmented, Ready, Failed };
    // The language's texts draw glyphs of the pack.
    static bool needs(uint8_t language);
    // True when the pack is ready (it may already have been). Main loop only.
    static bool activate(Filesystem &fs);
    // Before the volume is unmounted (or the NOR leaves its addressing): no more reads, the cache
    // keeps what it holds for the screens drawn after. activate() maps the pack again.
    static void suspend();
    // Main loop, outside a refresh: the cached glyphs go. A language that does not need the pack then
    // draws none of its glyphs, whatever was on the screens before.
    static void release();
    static bool ready();
    static State state();
    // Main loop, once a pass: a glyph read that failed in a refresh has the screen drawn again; reads
    // that keep failing end the pack. True once when that happened (State::Failed).
    static bool service(uint32_t now);
};
} // namespace openosc::fonts
