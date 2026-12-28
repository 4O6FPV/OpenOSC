#pragma once
#include "openosc/input/key_input.hpp"

namespace openosc {
class InputService {
public:
    static void enable();
    static void tick(uint32_t now);
    static uint32_t keys();
    static uint32_t activity();               // The keys changed since the last call (KeyInput::activity).
    static bool take(TimedKeyEvents &event);
    static bool overflowed();
    static void suppress();
    static void wake(uint32_t taken);         // Takes these keys' strokes (KeyInput::wake).
    static bool powerHold(uint32_t &elapsed);
    // Holds `key` (Keypad bits) down for `ms` as if it were pressed, through the same sampling as the
    // physical keys. False while an earlier one is still held or its events are not taken (injecting).
    static bool inject(uint32_t key, uint32_t ms);
    static bool injecting();
    // The event taken last is a tap of the instrument's own keys, made after `since` (a question's own
    // appearance: a key queued for the screen before it is no answer). Never while an injected key was
    // held at any time a tap can last: a host answers no question that asks for a person.
    static bool physicalSince(uint32_t since);
};
} // namespace openosc
