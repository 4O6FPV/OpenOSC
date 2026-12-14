#pragma once
#include "openosc/ui/scope/options.hpp"
#include "openosc/ui/scope/channel_view.hpp"
#include "openosc/ui/editors/property_list.hpp"
#include <cstddef>

namespace openosc::plot {
class Controls {
public:
    enum Row : unsigned {
        Channel,
        View,
        TraceStyle,
        GridStyle,
        Persistence,
        Average,
        PeakHold,
        Glow,
        Zoom,
        Pan,
        CenterTrigger,
        Visible,
        Invert,
        Gain,
        Position,
        TimeCursors,
        VoltageCursors,
        CursorAX,
        CursorBX,
        CursorAY,
        CursorBY,
        MathTrace,
        MathCoupling,
        Reference,
        Clear,
        SampleReduction,
        TraceInterpolation,
        FftSource,
        FftWindow,
        FftScale,
        FftDc,
        FftFullRate,
        CounterSource,
        CounterAverage,
        CounterPpm,
        GridBrightness,
        CounterEstimate, // No edges counted: No signal, Trace f (~) (GitHub #172).
        CounterTimed,    // CH1 below 5 kHz: Gate, Timed edges (GitHub #173).
        SquareGrid,      // 10 x 6 square divisions or the standard 10 x 8 grid.
        CounterDecimals, // GitHub #229: Auto, or 2 to 6 digits after the decimal point.
        FftAverages,     // GitHub #335: Off, 4, 16 or 64 frames in the FFT's power mean.
        FftThd,
        ResetPan,        // Zoom & pan: the horizontal shift back to the trigger reference (Analyze > Position & reset too).
        Section,
        Count
    };
    // Display's pages (GitHub #201 menu map), then Measurements > Frequency counter. Channel holds the
    // view and the per-channel rows a host reaches (DISP:CONT); the keys edit those in Display's first
    // row and in the Channel menu, so no list opens it.
    enum class Group { Channel, Trace, Grid, Math, Zoom, Fft, Cursors, History, Counter, Count };
    Group group = Group::Trace;
    bool listing = true; // Display's own list (DisplayProperties); false: the group's own rows.
    // The rows of the group (Section past the last).
    unsigned count() const;
    unsigned row(unsigned index) const;
    unsigned index(unsigned row) const;
    void open(unsigned row); // The group holding `row`.
    const char *section() const;
    static TextId groupId(unsigned group); // Count: MATH, the same in every language (groupName).
    static const char *groupName(unsigned group);
    // A channel's own view rows (Visible, Invert, Gain, Position), shared with the Channel menu.
    static void adjustChannel(ChannelOptions &channel, unsigned row, int direction);
    static bool channelValue(const ChannelOptions &channel, unsigned row, char *output, size_t capacity);
    Options options;
    int32_t savedPanPpb = 0; // An edit's exact pan (DisplayProperties: the list is rebuilt per key).
    unsigned channel = 0;
    bool enabled[2] = {true, true};
    ChannelView view; // Swap CH1/CH2: rows and choices name each input by its on-screen number.
    // One row (Row) as a property: what it is, its name and value, its options, its steps.
    ui::PropertyKind kind(unsigned row) const;
    TextId nameId(unsigned row) const; // Count: a channel's row, or MATH (name()).
    void name(unsigned row, char *output, size_t capacity) const;
    void value(unsigned row, char *output, size_t capacity) const;
    unsigned choices(unsigned row) const;
    unsigned choice(unsigned row) const;
    void choiceName(unsigned row, unsigned index, char *output, size_t capacity) const;
    bool chooseFftSource(unsigned index);
    void adjust(unsigned row, int direction, bool fine = true);
    int32_t number(unsigned row) const;
    void setNumber(unsigned row, int32_t value);
private:
    static constexpr int32_t PpbPerPermille = Options::PanFull / 1000;
    unsigned fftInput(unsigned index) const;
    void adjustPan(int direction, bool fine);
    int8_t panEditSign_ = 0;
    uint8_t panEditRepeats_ = 0;
};
} // namespace openosc::plot
