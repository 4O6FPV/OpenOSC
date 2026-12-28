#pragma once
#include "openosc/companion/beeper.hpp"

namespace openosc::companion {
class Buzzer {
public:
    bool play(const uint8_t *data, size_t size, uint32_t now);
    bool hold(const uint8_t *data, size_t size, uint32_t now);
    bool setup(const uint8_t *data, size_t size); // BuzzerSetup: the duty (Beeper::Duties).
    bool playing() const { return count_ || heldFrequency_; }
    void poll(uint32_t now);
    void stop();

private:
    bool startNote(uint32_t now);
    bool output(unsigned frequencyHz);

    BuzzerNote notes_[MaxBuzzerNotes]{};
    size_t count_ = 0, index_ = 0;
    uint32_t deadline_ = 0;
    uint16_t heldFrequency_ = 0;
    unsigned duty_ = ((1u << 10) * Beeper::DefaultDuty + 50) / 100; // LEDC counts of the 10-bit timer.
    bool configured_ = false;
};
}
