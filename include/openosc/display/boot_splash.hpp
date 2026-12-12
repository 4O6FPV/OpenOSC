#pragma once
#include <cstddef>
#include <cstdint>

namespace openosc {
class Filesystem;
}

namespace openosc::boot_splash {
struct Image {
    const uint16_t *colors;
    const uint8_t *commands;
    size_t size;
};

void draw(uint16_t *frame);
// The custom start screen, storage::Layout::BootSplashFile (application only), streamed into `pixels`
// (Display::Width x Display::Height RGB565, the caller's inactive frame). True only when the volume is
// mounted and the file is exactly the format below with a matching CRC; on false `pixels` holds an
// unknown partial image and must not be shown. Reads only, with a budget of CustomBudgetMs.
// File: "OSCRGB1\0", uint16 width, uint16 height, uint32 CRC-32 (zlib) of the pixels, all little
// endian, then width * height native little-endian RGB565 pixels, row-major, top row first.
constexpr uint32_t CustomBudgetMs = 450;
bool loadCustom(Filesystem &filesystem, uint16_t *pixels);
} // namespace openosc::boot_splash
