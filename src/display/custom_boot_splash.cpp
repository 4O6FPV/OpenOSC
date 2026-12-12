#ifdef OPENOSC_APPLICATION
#include "openosc/display/boot_splash.hpp"
#include "openosc/display/display.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/storage/filesystem.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/storage/open_file.hpp"
#include "openosc/storage/read_deadline.hpp"
#include "openosc/update/crc32.hpp"
#include <cstring>

namespace openosc::boot_splash {
namespace {
constexpr char Magic[8] = {'O', 'S', 'C', 'R', 'G', 'B', '1', '\0'};
constexpr uint32_t HeaderBytes = 16;
constexpr uint32_t PixelBytes = Display::Width * Display::Height * sizeof(uint16_t);
constexpr uint32_t FileBytes = HeaderBytes + PixelBytes;
// Reads end on 4 KiB file offsets: past the header, each one fills whole sectors (512 B or 4 KiB) straight
// into the frame (FatFs reads them without its window) and stays within one SpiDma transfer.
constexpr uint32_t ChunkBytes = 4096;
static_assert(FileBytes == 153616, "BOOT.RGB is 320 x 240 RGB565 behind a 16-byte header");

uint16_t little16(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t little32(const uint8_t *p) { return little16(p) | (uint32_t(little16(p + 2)) << 16); }

bool readExactly(FIL &file, void *data, uint32_t bytes) {
    UINT read = 0;
    return f_read(&file, data, bytes, &read) == FR_OK && read == bytes;
}

bool readPixels(FIL &file, uint8_t *pixels, uint32_t expectedCrc) {
    Crc32 crc;
    for (uint32_t offset = 0; offset < PixelBytes;) {
        const uint32_t position = HeaderBytes + offset;
        uint32_t chunk = ChunkBytes - position % ChunkBytes;
        if (chunk > PixelBytes - offset) chunk = PixelBytes - offset;
        if (!readExactly(file, pixels + offset, chunk)) return false;
        crc.update(pixels + offset, chunk);
        offset += chunk;
    }
    return crc.value() == expectedCrc;
}
} // namespace

bool loadCustom(Filesystem &filesystem, uint16_t *pixels) {
    if (!pixels || !filesystem.mounted()) return false;
    const storage::ReadDeadline::Scope deadline(Board::milliseconds(), CustomBudgetMs);
    OpenFile file;
    if (!file.open(storage::Layout::BootSplashFile, FA_READ)) return false; // Missing or unreadable.
    if (f_size(&file.file()) != FileBytes) return false;
    uint8_t header[HeaderBytes];
    if (!readExactly(file.file(), header, sizeof header) || std::memcmp(header, Magic, sizeof Magic)
        || little16(header + 8) != Display::Width || little16(header + 10) != Display::Height) return false;
    if (!readPixels(file.file(), reinterpret_cast<uint8_t *>(pixels), little32(header + 12))) return false;
    return file.close() && !storage::ReadDeadline::expired(Board::milliseconds());
}
} // namespace openosc::boot_splash
#endif
