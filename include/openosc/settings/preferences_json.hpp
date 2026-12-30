#pragma once
#include "openosc/settings/preferences.hpp"
#include <cstddef>

namespace openosc {
namespace generator { class AwgFilename; }
class PreferencesJson {
public:
    // Keep the original pretty-print threshold. A compact file with all four shortcuts, custom
    // appearances, decoders and optional meter settings can exceed the previous 5000-byte limit,
    // and with the trigger's holdoff (GitHub #377) the 5500-byte one after it.
    // The two optional other_probe pairs can take a packed file past 5600 bytes. Both storage and
    // SCPI use the existing shared JSON text buffer.
    static constexpr size_t PrettyBytes = 4800, MaxBytes = 5632;
    // The slot and string budgets share one pool within the existing STM32 allocation.
    // The reference setting uses one more slot and its key from the previous string reserve, as do the
    // Scope's and the DMM's Adjustment pop-ups (GitHub #395, #418): their slots take 48 string bytes.
    // The optional companion object uses part of the shared reserve. The layout tests check
    // combined slot and string headroom without enlarging the SRAM4 workspace.
    static constexpr size_t DocumentSlots = 343, StringBytes = 3360, StringReserve = 136;
    static bool parse(const char* input, size_t bytes, Preferences& output, generator::AwgFilename *file = nullptr);
    // File is the layout older firmware reads whole. Packed writes each DMM role's look as one text in place
    // of an object: fewer bytes and tree slots, for a file that would not fit otherwise (older firmware then
    // shows the base look and keeps the rest). Paths, for SCPI, is packed too and exposes the actual setting
    // even when the saved file needs a legacy fallback. parse() reads every form.
    enum class Form { File, Packed, Paths };
    // Pretty when it fits `capacity`, else compact; 0 when neither fits (no field is dropped).
    static size_t encode(const Preferences& values, char* output, size_t capacity, bool pretty = true,
                         const char *file = nullptr, Form form = Form::File);
    // The settings file as saved: pretty up to PrettyBytes, else compact, else packed; `capacity` above
    // MaxBytes. 0: not saved.
    static size_t encodeFile(const Preferences& values, char* output, size_t capacity, const char *file = nullptr);
};
}
