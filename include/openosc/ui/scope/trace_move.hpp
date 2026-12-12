#pragma once
#include "openosc/acquisition/request.hpp"
#include "openosc/ui/scope/options.hpp"

namespace openosc::plot {
class Model;
// MOVE: the running trace moves through the analog zero of the next capture. A held Y-T record keeps
// its samples and metadata: its move is staged for the next capture (issue #501) and the record is
// drawn where that capture will put its zero. A held X-Y picture and MATH move only on the screen.
class TraceMove {
public:
    struct Change { bool request = false, view = false; };
    // The arrows (plan S09): pan steps one division of the shown window, whatever `fine` (which only
    // picks the vertical step); the caller multiplies `horizontal` for a held key. Held, `run` is the
    // view RUN returns to: a channel's move changes its position there as RUN would, and `options`
    // draws `model`'s record at heldPosition.
    static Change apply(ScopeRequest &request, Options &options, unsigned channel, bool held, int horizontal, int vertical, bool fine,
                        const Model *model = nullptr, Options *run = nullptr);
    // The digital position that draws a record captured at analog zero `recorded` where the next
    // capture, at analog zero `staged` and digital position `run`, will draw its own.
    static int16_t heldPosition(int16_t run, int recorded, int staged);
    // `horizontal` steps of panStep(model, fine) on the grid of whole steps from pan 0, within panLimits
    // (without them, +-PanFull); from between two grid points, the first step goes to the next one.
    static bool pan(Options &options, int horizontal, const Model *model = nullptr, bool fine = false);
    // The pans of a Y-T or Y-T+FFT time window on `model`'s record (issue #89): its window reaches at
    // most half its span past either end of the record (a zoomed-out window none), and pan 0 is always
    // in. False (no limits) without a finite record on show, or in X-Y and FFT.
    static bool panLimits(const Options &options, const Model &model, int32_t &low, int32_t &high);
    // One division (coarse) or one pixel (fine) of the window `model` shows, in ppb of its record, at
    // least 1; without a model or a record, 25 000 000 (2.5 % of it, the former step).
    static int32_t panStep(const Model *model, bool fine);
};
// The factory X-Y entry: a continuous free-running picture, whatever the capture was doing before.
class XyMode {
public:
    static constexpr uint64_t MaximumTimebaseNs = 100000000; // Roll starts above this.
    static void enter(ScopeRequest &request, Options &options);
    static void constrain(const Options &options, ScopeRequest &request);
    static bool crossed(Mode before, Mode after) { return (before == Mode::XY) != (after == Mode::XY); }
};
} // namespace openosc::plot
