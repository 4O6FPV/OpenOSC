#pragma once
#include "driver/gpio.h"
#include "esp_sleep.h"
#include "soc/soc_caps.h"
#if !SOC_GPIO_SUPPORT_DEEPSLEEP_WAKEUP
#include "driver/rtc_io.h"
#endif

namespace openosc::companion {
// A high level on the instrument link's receive pin wakes the module from deep sleep.
// ESP32-C3 and ESP32-C6 use digital GPIO wakeup. ESP32-S3 uses the EXT0 source of its RTC IO.
class InstrumentWake {
public:
    explicit constexpr InstrumentWake(gpio_num_t pin) : pin_(pin) {}

    // The pin keeps its pull-down during deep sleep.
    esp_err_t arm() const {
#if SOC_GPIO_SUPPORT_DEEPSLEEP_WAKEUP
        return esp_deep_sleep_enable_gpio_wakeup(1ull << pin_, ESP_GPIO_WAKEUP_GPIO_HIGH);
#else
        if (const esp_err_t result = rtc_gpio_pullup_dis(pin_); result != ESP_OK) return result;
        if (const esp_err_t result = rtc_gpio_pulldown_en(pin_); result != ESP_OK) return result;
        return esp_sleep_enable_ext0_wakeup(pin_, 1);
#endif
    }

    bool caused(esp_sleep_wakeup_cause_t cause) const {
#if SOC_GPIO_SUPPORT_DEEPSLEEP_WAKEUP
        return cause == ESP_SLEEP_WAKEUP_GPIO;
#else
        return cause == ESP_SLEEP_WAKEUP_EXT0;
#endif
    }

    // Returns the pin from the RTC IO domain to the GPIO matrix after deep sleep so the UART can use it.
    void release() const {
#if !SOC_GPIO_SUPPORT_DEEPSLEEP_WAKEUP
        if (rtc_gpio_is_valid_gpio(pin_)) rtc_gpio_deinit(pin_);
#endif
    }

private:
    gpio_num_t pin_;
};
}
