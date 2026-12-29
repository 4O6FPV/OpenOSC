#include "openosc/ui/scope/model.hpp"
#include "openosc/ui/scope/column_cache.hpp"

// On the instrument the linker script places the storage in AXI SRAM. On a computer it is ordinary data:
// Mach-O (macOS) refuses an ELF section name.
#if !defined(__arm__)
#define SCOPE_PLOT_STORAGE
#elif defined(OPENOSC_GD32H737)
#define SCOPE_PLOT_STORAGE __attribute__((section(".gd32_cpu_axi.plot")))
#else
#define SCOPE_PLOT_STORAGE __attribute__((section(".scope_plot")))
#endif

namespace openosc::plot {
Storage &applicationStorage() {
    // Scope drawing callbacks and readouts use this storage on the CPU.
    alignas(32) static Storage storage SCOPE_PLOT_STORAGE;
    static_assert(sizeof(Storage) < 128 * 1024, "Scope plot exceeds its AXI memory budget");
    return storage;
}
ColumnCache &applicationColumns() {
    static ColumnCache columns; // DTCM: the reduction writes it column by column.
    return columns;
}
#if !defined(OPENOSC_LITE)
scope::SpectrumStorage &applicationSpectrum() {
    // Zero-wait DTCM: the transform would otherwise spend tens of milliseconds in
    // non-cached AXI SRAM, stalling the main loop and the masters that share that bus.
    static scope::SpectrumStorage spectrum;
    return spectrum;
}
#endif
} // namespace openosc::plot
