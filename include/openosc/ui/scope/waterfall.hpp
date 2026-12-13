#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace openosc::plot {
// The FFT waterfall's history (GitHub #571): one row of colour levels per FFT, frequency across and
// time down. New rows sweep from the top and wrap. Existing rows remain in place. The history is a
// view over borrowed bytes that the view owns exclusively. The Scope view lends the persistence
// bitmap, whose trails are unused in this view. All-zero bytes are an empty history, so a cleared
// bitmap clears the waterfall too. Rows store levels only. Frequency and time come from the record
// that made each row, and the history clears when the frequency axis changes.
class WaterfallHistory {
public:
    static constexpr unsigned Levels = 64;
    // The axis strip below the rows: the frequency labels and division ticks.
    static constexpr unsigned StripHeight = 16;
    // The record and frequency axis of a row. A new record adds a row. Another axis clears the rows.
    struct Key {
        uint64_t timestampUs = 0;
        uint32_t sequence = 0, bins = 0;
        double binHz = 0;
    };
    // The rows changed since the last take(): `rows` from `first` (wrapping) plus the sweep marker
    // after them. `whole`: anything else changed, so the whole plot needs a repaint.
    struct Change {
        bool whole = false;
        uint16_t first = 0, rows = 0;
    };
    WaterfallHistory(uint8_t *bytes, size_t size);
    // The rows a plot `height` rows high shows: the strip takes its bottom when there is room.
    static constexpr unsigned rows(unsigned height) { return height >= 3 * StripHeight ? height - StripHeight : height; }
    // A level 0..Levels-1 from 0 (the scale's bottom) to 1 (its top), clamped.
    static uint8_t level(float normalized);
    unsigned width() const;
    unsigned height() const; // The rows it keeps: those asked for, or fewer when the bytes do not hold them.
    unsigned count() const;  // Rows written, at most height(): rows 0..count()-1.
    unsigned head() const;   // The row the next record writes: the sweep marker's row.
    bool empty() const { return !count(); }
    // Whether `key` adds a row: its record differs from the newest row's, its axis or the geometry
    // differs, or the history is empty.
    bool wants(const Key &key, unsigned width, unsigned height) const;
    // The row to fill with `width` levels for `key`. A different geometry or axis clears the rows
    // first. Returns null when no row fits.
    uint8_t *append(const Key &key, unsigned width, unsigned height);
    const uint8_t *row(unsigned y) const; // Null for a row not written.
    void clear();
    void redraw(); // The next take() asks for the whole plot (labels or the scale changed).
    Change take();

private:
    struct Header {
        double binHz;
        uint64_t timestampUs;
        uint32_t sequence, bins;
        uint16_t width, height, count, head, pendingFirst, pendingRows;
        uint8_t whole, reserved[3];
    };
    template <typename T> T read(size_t offset) const {
        T value{};
        if (header_) std::memcpy(&value, header_ + offset, sizeof value);
        return value;
    }
    unsigned fit(unsigned width, unsigned height) const; // The rows the bytes hold, at most `height`.
    uint8_t *bytes_;
    // The persistence bitmap contains uint32_t objects. Keep the header as bytes there and
    // copy its fields to values of the proper type, without requiring extra alignment.
    uint8_t *header_;
};
namespace detail {
constexpr uint16_t rgb565(uint32_t rgb) {
    return uint16_t(((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f));
}
constexpr std::array<uint16_t, WaterfallHistory::Levels> waterfallPalette() {
    constexpr uint32_t stops[] = {0x000000, 0x1d4ed8, 0x06b6d4, 0x22c55e, 0xfacc15, 0xef4444, 0xffffff};
    constexpr unsigned segments = sizeof stops / sizeof *stops - 1, last = WaterfallHistory::Levels - 1;
    std::array<uint16_t, WaterfallHistory::Levels> colors{};
    for (unsigned level = 0; level <= last; ++level) {
        const unsigned position = level * segments, segment = position / last < segments ? position / last : segments - 1;
        const unsigned t = position - segment * last; // 0..last within the segment.
        uint32_t rgb = 0;
        for (unsigned shift = 0; shift < 24; shift += 8) {
            const int a = int((stops[segment] >> shift) & 255), b = int((stops[segment + 1] >> shift) & 255);
            rgb |= uint32_t(a + (b - a) * int(t) / int(last)) << shift;
        }
        colors[level] = rgb565(rgb);
    }
    return colors;
}
} // namespace detail
// The waterfall's colours as RGB565, level 0 (the scale's bottom) to Levels-1: black, blue, cyan,
// green, yellow, red, white, in equal steps.
inline constexpr auto WaterfallPalette = detail::waterfallPalette();
static_assert(WaterfallPalette[0] == 0 && WaterfallPalette[WaterfallHistory::Levels - 1] == 0xffff,
              "The waterfall palette runs from black to white");
} // namespace openosc::plot
