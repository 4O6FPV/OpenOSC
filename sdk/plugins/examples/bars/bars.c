/*
 * A line of black and white video for the generator, to try a monitor, a video input or the plugins cvbs and colour.
 *
 * A table is played at a rate the plugin asks for with osc_request()->awg_rate, so points and rate have to make up one
 * line together. The rates below are ones the clocks of the instruments divide down to:
 *   up to 1024 points (ZT703S)   PAL 320 at 5 MS/s = 64.000 us       NTSC 318 at 5 MS/s = 63.600 us
 *   up to  255 points (ZT706S)   PAL 200 at 3.125 MS/s = 64.000 us   NTSC 223 at 3.508772 MS/s = 63.555 us
 * The table is the same line over and over. There is no field sync, so a monitor may let the picture roll, and no
 * colour: a carrier of 4.43 or 3.58 MHz needs more points a microsecond.
 *
 * Code 0 is the sync tip. "Level %" is the way from there to white in parts of the full scale of the generator, with
 * its amplitude and offset as they are set. Video has 1 V from tip to white into 75 ohm: check it on the Scope.
 */
#include "osc_math.h"
#include "osc_plugin.h"

#define POINTS_PER_STEP 16u
#define SYNC_US 4.7
#define FRONT_PORCH_US 1.6

typedef struct { uint32_t points, rate; } Table;
static const Table tables[2][2] = {{{320, 5000000}, {318, 5000000}}, {{200, 3125000}, {223, 3508772}}}; /* [short][NTSC] */

enum { BARS, RAMP, BURSTS, WHITE };

static Table table;
static uint32_t done;

/* The brightness, 0 to 1, at `x` of the visible line, from 0 to 1. `point` counts the points of the table. */
static double brightness(uint32_t pattern, double x, uint32_t point) {
    static const uint8_t periods[] = {16, 8, 6, 4}; /* Of the bursts, in points. */
    switch (pattern) {
        case BARS: return 1 - (int32_t)(8 * x) / 7.0; /* Eight steps from white to black. */
        case RAMP: return x;
        case BURSTS: {
            const int32_t part = (int32_t)(5 * x) - 1;
            return part < 0 ? 1 : 0.5 + 0.5 * osc_cos(6.283185307179586 * (point % periods[part]) / periods[part]);
        }
        default: return 1;
    }
}

OSC_STEP uint32_t bars_step(uint32_t input_bytes) {
    (void)input_bytes;
    const OscInput *in = osc_input();
    const bool ntsc = osc_param(0) >= 0.5;
    const uint32_t pattern = (uint32_t)(osc_param(1) + 0.5);
    if (in->flags & OSC_INPUT_FIRST) {
        table = tables[in->awg_max_points < tables[0][ntsc].points][ntsc];
        if (table.points < in->awg_min_points || table.points > in->awg_max_points) return osc_status("No table of this length"), OSC_DONE;
        done = 0;
    }
    /* From the sync tip to white: 0.3 and 0.7 V, or 40 and 100 IRE with black a little above blanking. */
    const double full = OSC_AWG_MAX_CODE * osc_param(2) / 100, blank = full * (ntsc ? 40.0 / 140 : 0.3);
    const double black = ntsc ? blank + full * osc_param(3) / 140 : blank;
    const double step = 1e6 / table.rate, from = ntsc ? 9.4 : 10.5, length = table.points * step - FRONT_PORCH_US - from;
    const uint32_t end = table.points - done < POINTS_PER_STEP ? table.points : done + POINTS_PER_STEP;
    uint16_t *codes = osc_output()->codes; /* They stay from step to step. */
    for (uint32_t i = done; i < end; ++i) {
        const double us = i * step, x = (us - from) / length;
        const double code = us < SYNC_US ? 0 : x < 0 || x >= 1 ? blank : black + (full - black) * brightness(pattern, x, i);
        codes[i] = (uint16_t)(int32_t)(code + 0.5);
    }
    done = end;
    if (done < table.points) return OSC_MORE;

    osc_output()->awg_count = table.points;
    osc_request()->awg_rate = table.rate;
    osc_readout("Line", (double)table.rate / table.points / 1000, 3, "kHz");
    osc_readout("Points", table.points, 0, "");
    OscLine line = osc_line();
    osc_add(&line, ntsc ? "NTSC " : "PAL ");
    osc_add(&line, pattern == BARS ? "grey bars" : pattern == RAMP ? "ramp" : pattern == BURSTS ? "multiburst" : "white");
    osc_add(&line, ", one line, no field sync");
    return OSC_DONE;
}
