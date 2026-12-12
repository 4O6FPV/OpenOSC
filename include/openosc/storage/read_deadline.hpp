#pragma once
#include <cstdint>

namespace openosc::storage {
// A time budget for an optional read. The application caps both the NOR busy wait and SPI DMA
// waits, including the disk accesses made by FatFs during path and cluster lookup. Without a Scope,
// the usual storage timeouts apply. Main loop only; elapsed time is safe across tick wrap.
class ReadDeadline {
public:
    class Scope {
    public:
        Scope(uint32_t now, uint32_t budgetMs) : armed_(ReadDeadline::armed_), start_(ReadDeadline::start_), budget_(ReadDeadline::budget_) {
            ReadDeadline::armed_ = true;
            ReadDeadline::start_ = now;
            ReadDeadline::budget_ = budgetMs;
        }
        ~Scope() { ReadDeadline::armed_ = armed_; ReadDeadline::start_ = start_; ReadDeadline::budget_ = budget_; }
        Scope(const Scope &) = delete;
        Scope &operator=(const Scope &) = delete;
    private:
        bool armed_;
        uint32_t start_, budget_;
    };
    static bool expired(uint32_t now) { return armed_ && now - start_ >= budget_; }
    // `timeoutMs` limited to what remains of the budget (0 once spent); unchanged without a Scope.
    static uint32_t cap(uint32_t now, uint32_t timeoutMs) {
        if (!armed_) return timeoutMs;
        const uint32_t elapsed = now - start_;
        const uint32_t remaining = elapsed < budget_ ? budget_ - elapsed : 0;
        return remaining < timeoutMs ? remaining : timeoutMs;
    }
private:
    static inline bool armed_ = false;
    static inline uint32_t start_ = 0, budget_ = 0;
};
} // namespace openosc::storage
