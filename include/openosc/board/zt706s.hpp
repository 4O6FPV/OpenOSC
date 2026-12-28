#pragma once
#include "openosc/board/capabilities.hpp"
#include "openosc/board/generated/zt706s.hpp"
#include "openosc/board/gpio.hpp"

namespace openosc::board {
// Not yet run on hardware. See docs/BOARDS.md.
struct Zt706s : Zt706sIdentity {
    // Active high on both boards.
    static constexpr InputPin PowerKey{{Port::A, 6}, Pull::None};
    static constexpr Pin ChargeStatus{Port::C, 6};
    static constexpr bool Pe10LowInGenerator = true;
    // The generator is an external module on USART3 (PC10 TX / PC11 RX, generator::ModuleOutput); PA6
    // is the power key and PC6 the charge-status input, so neither 703S output driver runs here.
    // DMM: 66000 counts (ZT-706S manual, multimeter specifications, pp. 31-34).
    static constexpr Capabilities Features{GeneratorDriver::SerialModule, false, true, DmmCounts::Counts66000, false, false};
    // Match the factory bootloader's power hold and leave the generator module control bit clear.
    static constexpr uint16_t BootPowerControlWord = 0x1000;
    // Control-word bit that supplies the module, in every word after the boot. The factory DMM word clears
    // it (0x32xx; zt_fw docs/hardware/control_word.md), but each return of the supply makes the module play
    // its own 1 kHz square of about 5 V until it takes a frame (GitHub #763, #572).
    static constexpr uint16_t GeneratorControlBits = 1u << 10;
};
} // namespace openosc::board
