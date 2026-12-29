#pragma once
#include "openosc/plugin/stream.hpp"
#include <algorithm>
#include <cstring>
#if defined(__ARM_FEATURE_DSP)
#include <arm_acle.h>
#endif

namespace openosc::plugin {
// The interpreter has returned. Check the entire span with widened arithmetic before
// the first access. The result is disjoint so even a strided read needs no scratch.
class StreamProcessor {
public:
    explicit StreamProcessor(uint8_t *page)
        : page_(page), request_(*reinterpret_cast<OscStream *>(page + OSC_STREAM_OFFSET)),
          result_(*reinterpret_cast<OscStreamResult *>(page + OSC_STREAM_RESULT_OFFSET)) {}
    void prepare(bool first) {
        request_ = {};
        if (first) result_ = {};
    }
    bool process(bool done) {
        const auto &r = request_;
        if (r.format > OSC_STREAM_PLANAR) return false;
        if (!r.count) { result_ = {}; return true; }
        if (done || r.count > OSC_BLOCK_SAMPLES || r.taps > OSC_STREAM_TAPS ||
            r.bias < -65536 || r.bias > 65536 || r.threshold > 255) return false;
        const uint64_t end = r.source + ((uint64_t(r.count - 1) * r.stride) >> 16) + std::max<uint32_t>(1, r.taps);
        if (end > OSC_MEMORY_BYTES ||
            (r.source < OSC_STREAM_RESULT_OFFSET + sizeof result_ && end > OSC_STREAM_RESULT_OFFSET)) return false;
        unsigned low = 255, high = 0, sum = 0, crossing = 0, previous = 255;
        const Filter filter(r);
        // The checked last index fits in a 16.16 accumulator. Each product is at most 255 * 32768.
        uint32_t position = r.source << 16;
        for (unsigned i = 0; i < r.count; ++i, position += r.stride) {
            const uint8_t *p = page_ + (position >> 16);
            const unsigned sample = filter(p);
            result_.samples[i] = uint8_t(sample);
            low = std::min(low, sample);
            high = std::max(high, sample);
            sum += sample;
            if (!crossing && previous < r.threshold && sample >= r.threshold) crossing = i;
            previous = sample;
        }
        std::memset(result_.samples + r.count, 0, sizeof result_.samples - r.count);
        result_.minimum = low;
        result_.maximum = high;
        result_.sum = sum;
        result_.crossing = crossing;
        return true;
    }
    bool draw(StreamFrame frame, const OscOutput &out) const {
        if (request_.format == OSC_STREAM_PLANAR) {
            for (unsigned i = 0; i < out.row_count; ++i) {
                const auto &p = out.planes[i];
                if (!valid(p.y, OSC_STREAM_WIDTH) || !valid(p.u, OSC_STREAM_WIDTH / 2) ||
                    !valid(p.v, OSC_STREAM_WIDTH / 2)) return false;
            }
        }
        for (unsigned i = 0; i < out.row_count; ++i) {
            auto *to = frame.row(out.first_row + i);
            if (request_.format == OSC_STREAM_RGB565) std::memcpy(to, out.stream[i], StreamFrame::RowBytes);
            else if (request_.format == OSC_STREAM_GRAY8) {
                for (unsigned x = 0; x < OSC_STREAM_WIDTH; ++x) {
                    const int y = out.gray[i][x];
                    const uint16_t color = rgb(y, y, y);
                    std::memcpy(to + x * 2, &color, 2);
                }
            } else if (request_.format == OSC_STREAM_PLANAR) {
                const auto &p = out.planes[i];
                if (p.u >= OSC_STREAM_CONSTANT && p.v >= OSC_STREAM_CONSTANT) {
                    const Chroma colour(sample(p.u, 0), sample(p.v, 0));
                    for (unsigned x = 0; x < OSC_STREAM_WIDTH; x += 2)
                        colour.store(to + x * 2, sample(p.y, x), sample(p.y, x + 1));
                } else {
                    for (unsigned x = 0; x < OSC_STREAM_WIDTH; x += 2)
                        Chroma(sample(p.u, x / 2), sample(p.v, x / 2)).store(to + x * 2, sample(p.y, x), sample(p.y, x + 1));
                }
            } else {
                const auto *p = reinterpret_cast<const uint8_t *>(out.stream[i]);
                for (unsigned x = 0; x < OSC_STREAM_WIDTH; x += 2, p += 4)
                    Chroma(p[1], p[3]).store(to + x * 2, p[0], p[2]);
            }
        }
        return true;
    }
private:
    class Filter {
    public:
        explicit Filter(const OscStream &request) : r(request) {
#if defined(__ARM_FEATURE_DSP)
            // UXTB16 takes bytes 0 and 2. Arrange the coefficients once for the whole row.
            if (box) return;
            for (unsigned i = 0; i < groups; ++i) {
                const int16_t *w = r.weights + 4 * i;
                pairs[i] = {pack(w[0], w[2]), pack(w[1], w[3])};
            }
#endif
        }
        unsigned operator()(const uint8_t *p) const {
            if (!r.taps) return *p;
            int32_t v = r.bias + 128;
            unsigned j = 0;
#if defined(__ARM_FEATURE_DSP)
            if (box) {
                uint32_t four;
                std::memcpy(&four, p, sizeof four);
                return clip((v + int32_t(__usad8(four, 0)) * r.weights[0]) >> 8);
            }
            // Only fetch complete words. The scalar tail may end at the last byte of the page.
            for (unsigned i = 0; i < groups; ++i, j += 4) {
                uint32_t four;
                std::memcpy(&four, p + j, sizeof four);
                v = __smlad(__uxtb16(four), pairs[i].even, v);
                v = __smlad(__uxtb16(four >> 8), pairs[i].odd, v);
            }
#endif
            for (; j < r.taps; ++j) v += r.weights[j] * p[j];
            return clip(v >> 8);
        }
    private:
        const OscStream &r;
#if defined(__ARM_FEATURE_DSP)
        static uint32_t pack(int16_t a, int16_t b) { return uint16_t(a) | (uint32_t(b) << 16); }
        struct Weights { uint32_t even, odd; };
        Weights pairs[OSC_STREAM_TAPS / 4];
        const unsigned groups = r.taps / 4;
        const bool box = r.taps == 4 && r.weights[0] == r.weights[1] &&
                         r.weights[0] == r.weights[2] && r.weights[0] == r.weights[3];
#endif
    };
    static bool valid(uint32_t plane, unsigned size) {
        return plane <= OSC_MEMORY_BYTES - size ||
               (plane >= OSC_STREAM_CONSTANT && plane <= OSC_STREAM_CONSTANT + 255);
    }
    [[gnu::always_inline]] uint8_t sample(uint32_t plane, unsigned x) const {
        return plane >= OSC_STREAM_CONSTANT ? uint8_t(plane - OSC_STREAM_CONSTANT) : page_[plane + x];
    }
    struct Chroma {
        Chroma(int cb, int cr) {
            const int u = cb - 128, v = cr - 128;
            red = (359 * v + 128) >> 8;
            green = (-88 * u - 183 * v + 128) >> 8;
            blue = (454 * u + 128) >> 8;
        }
        [[gnu::always_inline]] void store(uint8_t *to, unsigned y0, unsigned y1) const {
#if defined(__ARM_FEATURE_DSP)
            // Add and saturate both pixels in independent signed halfwords, then pack RGB565.
            const auto channel = [y = y0 | (y1 << 16)](int delta) {
                return uint32_t(__usat16(__sadd16(y, uint16_t(delta) * 0x10001U), 8));
            };
            const uint32_t pixels = ((channel(red) & 0x00f800f8U) << 8) |
                                    ((channel(green) & 0x00fc00fcU) << 3) |
                                    ((channel(blue) & 0x00f800f8U) >> 3);
            std::memcpy(to, &pixels, sizeof pixels);
#else
            const auto color = [&](int y) { return rgb(clip(y + red), clip(y + green), clip(y + blue)); };
            const uint16_t pixels[] = {color(y0), color(y1)};
            std::memcpy(to, pixels, sizeof pixels);
#endif
        }
        int red, green, blue;
    };
    static unsigned clip(int value) {
#if defined(__ARM_FEATURE_DSP)
        return __usat(value, 8);
#else
        return unsigned(std::clamp(value, 0, 255));
#endif
    }
    static uint16_t rgb(unsigned r, unsigned g, unsigned b) {
        return uint16_t((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
    }
    uint8_t *page_;
    OscStream &request_;
    OscStreamResult &result_;
};
} // namespace openosc::plugin
