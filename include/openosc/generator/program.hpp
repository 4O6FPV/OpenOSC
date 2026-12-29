#pragma once
#include <cstdint>

namespace openosc::generator {
// ZT703S DAC programs (based on Nikonist's #666). The editor's 1-2-5 scale includes
// each waveform and timer profile's upper limit in whole hertz. A single mode keeps
// sweeps and repeating bursts mutually exclusive.
struct Program {
    enum class Mode : uint8_t { Continuous, Linear, Log, Burst };
    enum class Direction : uint8_t { Up, Down, UpDown };
    static constexpr unsigned MaximumCycles = 36;
    static constexpr uint32_t Hertz[] = {1,2,5,10,20,50,100,200,500,1000,2000,5000,10000,20000,50000,100000,
                                         129000,200000,223214,294000,344000};
    static constexpr unsigned Bounds = sizeof Hertz / sizeof *Hertz;
    Mode mode = Mode::Continuous;
    Direction direction = Direction::Up;
    uint8_t low = 6, high = 12; // 100 Hz .. 10 kHz
    uint16_t tenths = 50;
    uint8_t cycles = 3, idle = 4;

#if defined(OPENOSC_LITE)
    // LITE plays continuously. The fields stay for the callers both builds share. Any other mode is
    // refused, and the constant answers drop the program branches at compile time.
    static constexpr bool sweeping() { return false; }
    static constexpr bool bursting() { return false; }
    static constexpr bool active() { return false; }
    static constexpr unsigned periods() { return 1; }
    bool valid() const { return mode == Mode::Continuous; }
#else
    bool sweeping() const { return mode == Mode::Linear || mode == Mode::Log; }
    bool bursting() const { return mode == Mode::Burst; }
    bool active() const { return mode != Mode::Continuous; }
    unsigned periods() const { return bursting() ? cycles + idle : 1; }
    bool valid() const {
        return mode <= Mode::Burst && direction <= Direction::UpDown && low < high && high < Bounds &&
               tenths >= 1 && tenths <= 6000 && cycles && cycles + idle <= MaximumCycles;
    }
#endif
    bool sameOutput(const Program &p) const {
        if (mode != p.mode) return false;
        if (sweeping()) return direction == p.direction && low == p.low && high == p.high && tenths == p.tenths;
        return !bursting() || (cycles == p.cycles && idle == p.idle);
    }
    bool same(const Program &p) const {
        return mode == p.mode && direction == p.direction && low == p.low && high == p.high &&
               tenths == p.tenths && cycles == p.cycles && idle == p.idle;
    }
    uint32_t firstHz() const { return Hertz[direction == Direction::Down ? high : low]; }
#if !defined(OPENOSC_LITE)
    double frequency(uint32_t elapsedMs) const;
#endif
};
} // namespace openosc::generator
