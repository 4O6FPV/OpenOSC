#pragma once
#include "openosc/companion/buzzer.hpp"
#include <cstdint>

namespace openosc::companion {
// Settings > Wireless Module > Beeper (GitHub #730): the Wireless Module drives the meter's own buzzer
// (GPIO1, often through an optocoupler), and buzzers and couplers vary. The pitch of the meter's own
// tones (diode tones, DMM QC check) and the module's duty for every tone, SCPI ones included.
// Saved as the instrument's settings (0: the default, as in files before them).
struct Beeper {
    static constexpr uint16_t DefaultHz = 2700, MinimumHz = 1000, MaximumHz = 5000, StepHz = 100;
    static constexpr unsigned PitchCount = (MaximumHz - MinimumHz) / StepHz + 1;
    static constexpr uint8_t Duties[] = {10, 15, 20, 25, 30, 35, 40, 45, 50}; // Percent of each period on.
    static constexpr uint8_t DefaultDuty = 25;
    static constexpr unsigned DutyCount = sizeof Duties / sizeof *Duties;
    static constexpr bool pitchValid(unsigned hz) { return hz >= MinimumHz && hz <= MaximumHz && !(hz % StepHz); }
    static constexpr bool dutyValid(unsigned percent) {
        for (unsigned i = 0; i < DutyCount; ++i) if (Duties[i] == percent) return true;
        return false;
    }
    // A saved byte (hundreds of hertz; 0 or out of range: the default) to hertz, and back.
    static constexpr uint16_t pitch(uint8_t stored) { return pitchValid(stored * 100u) ? uint16_t(stored * 100u) : DefaultHz; }
    static constexpr uint8_t storedPitch(uint16_t hz) { return pitchValid(hz) && hz != DefaultHz ? uint8_t(hz / 100) : 0; }
    static constexpr uint8_t duty(uint8_t stored) { return dutyValid(stored) ? stored : DefaultDuty; }
    static constexpr uint8_t storedDuty(uint8_t percent) { return dutyValid(percent) && percent != DefaultDuty ? percent : 0; }
    static constexpr unsigned pitchIndex(uint16_t hz) { return pitchValid(hz) ? (hz - MinimumHz) / StepHz : (DefaultHz - MinimumHz) / StepHz; }
    static constexpr uint16_t pitchAt(unsigned index) { return index < PitchCount ? uint16_t(MinimumHz + index * StepHz) : DefaultHz; }
    static constexpr unsigned dutyIndex(uint8_t percent) {
        for (unsigned i = 0; i < DutyCount; ++i) if (Duties[i] == percent) return i;
        return 3;
    }
    // A tone written for DefaultHz at the chosen pitch: the same interval (the QC check's low FAIL tone
    // stays as far below), rests stay rests, and the result stays within the module's range.
    static constexpr BuzzerNote scaled(BuzzerNote note, uint16_t hz) {
        if (!note.frequencyHz || hz == DefaultHz) return note;
        unsigned f = (unsigned(note.frequencyHz) * hz + DefaultHz / 2) / DefaultHz;
        f = f < MinBuzzerHz ? MinBuzzerHz : f > MaxBuzzerHz ? MaxBuzzerHz : f;
        return {uint16_t(f), note.durationMs};
    }
    // The module's LEDC duty for `percent` of a timer with `resolutionBits`.
    static constexpr unsigned counts(uint8_t percent, unsigned resolutionBits) {
        return ((1u << resolutionBits) * duty(percent) + 50) / 100;
    }
};
}
