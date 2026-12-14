#pragma once
#include "openosc/ui/scope/model.hpp"

namespace openosc::plot {
class Source {
public:
    Source(const scope::FrameView &frame, const Options &options, Statistics &statistics);
    bool sample(uint32_t index, int32_t (&values)[3]);
    bool interpolate(int64_t positionQ16, int32_t (&values)[3]);
    bool enabled(unsigned channel) const { return channel < 3 && enabled_[channel]; }
    double mathDivisionQ8(int divisions) const;
    static constexpr int32_t MathLimitQ8 = (1 << 30) - 1;
    // MATH's combination of the two inputs, a value whose constants a sample loop keeps in registers.
    // Both inputs are signed ADC codes in Q8, including any per-sample correction.
    struct Combination {
        int64_t ratioQ24 = 16777216;
        int32_t zero1Q8 = 0, zero2Q8 = 0; // Bounded by 2^23 (|zero code| <= 32768).
        __attribute__((always_inline)) int32_t operator()(int32_t first, int32_t second) const {
            return clamp(first - zero1Q8 + int64_t(second - zero2Q8) * ratioQ24 / 16777216);
        }
        // A ratio within 32 bits (below 128 in magnitude) lets narrow() give the same value.
        bool narrowRatio() const { return ratioQ24 == int32_t(ratioQ24); }
        // One 32 x 32-bit product for codes of at most 32768 in magnitude: both differences stay
        // within 2^23 + 2^15 and the scaled one within 2^30 + 2^22, so the sum fits 32 bits. The
        // bias truncates toward zero as the division does.
        __attribute__((always_inline)) int32_t narrow(int32_t first, int32_t second) const {
            const int64_t product = int64_t(second - zero2Q8) * int32_t(ratioQ24);
            return clamp(first - zero1Q8 + int32_t((product + (product < 0 ? 0xFFFFFF : 0)) >> 24));
        }
        template <class T> __attribute__((always_inline)) static int32_t clamp(T value) {
            return int32_t(value < -MathLimitQ8 ? -MathLimitQ8 : value > MathLimitQ8 ? MathLimitQ8 : value);
        }
    };
    // Inline in the projection's sample loop, with the limits compared directly (no call).
    __attribute__((always_inline)) int32_t combine(int32_t first, int32_t second) const { return combination_(first, second); }
    const Combination &combination() const { return combination_; }

private:
    uint8_t byteAt(uint32_t index, unsigned channel) const;
    uint8_t resolved(uint8_t byte, uint32_t index, unsigned channel) const;
    uint16_t word(uint32_t position) const { // FourBanks: lane position & 3, lane offset position >> 2.
        // (Not InterleavedCh1: its points come from FrameView::code.)
        return split_.historyWords ? split_.word(banks_, position & 3, position >> 2, ring_ >> 2) : banks_[position & 3][position >> 2];
    }
    const scope::FrameView &frame_; // InterleavedCh1 is read through it (its pairs and correction).
    const uint16_t *banks_[4]{};
    scope::SplitHistory split_{};
    uint32_t count_ = 0, origin_ = 0, ring_ = 0, mask_ = 0;
    scope::Layout layout_ = scope::Layout::Linear;
    bool valid_ = false, powerOfTwo_ = false;
    const Options &options_;
    Statistics &statistics_;
    bool enabled_[3]{}, read_[2]{};
    Combination combination_;
};
} // namespace openosc::plot
