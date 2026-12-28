#pragma once
#include "esp_app_format.h"
#include "sdkconfig.h"

// The Wireless Module target. Each target accepts only its own application and Recovery images.
#if CONFIG_IDF_TARGET_ESP32C3
#define OPENOSC_COMPANION_CHIP "ESP32-C3"
#elif CONFIG_IDF_TARGET_ESP32S3
#define OPENOSC_COMPANION_CHIP "ESP32-S3"
#elif CONFIG_IDF_TARGET_ESP32C6
#define OPENOSC_COMPANION_CHIP "ESP32-C6"
#else
#error "The OpenOSC Wireless Module supports ESP32-C3, ESP32-S3 and ESP32-C6."
#endif

namespace openosc::companion {
inline constexpr esp_chip_id_t ChipId = static_cast<esp_chip_id_t>(CONFIG_IDF_FIRMWARE_CHIP_ID);
}
