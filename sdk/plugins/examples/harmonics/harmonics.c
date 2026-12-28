/*
 * A generator table: one period of a sine with one harmonic added. The sines take more than one step, so
 * each step writes a few codes. What a module writes to `codes` stays there until the job is done.
 */
#include "osc_math.h"
#include "osc_plugin.h"

#define POINTS_PER_STEP 12u
#define TWO_PI 6.283185307179586

static uint32_t points, done;

OSC_STEP uint32_t harmonics_step(uint32_t input_bytes) {
    (void)input_bytes;
    const OscInput *in = osc_input();
    OscOutput *out = osc_output();
    const double order = __builtin_rint(in->params[0]), share = in->params[1] / 100, amplitude = in->params[2] / 100;
    if (in->flags & OSC_INPUT_FIRST) {
        const uint32_t wanted = (uint32_t)in->params[3];
        points = wanted < in->awg_min_points ? in->awg_min_points : wanted > in->awg_max_points ? in->awg_max_points : wanted;
        done = 0;
        if (points < 4 * order) return osc_status("Too few points for this harmonic"), OSC_DONE;
    }
    /* The two peaks never add up to more than the full scale. */
    const double middle = OSC_AWG_MAX_CODE / 2.0, swing = middle * amplitude / (1 + share), angle = TWO_PI / points;
    const uint32_t end = points - done < POINTS_PER_STEP ? points : done + POINTS_PER_STEP;
    for (uint32_t i = done; i < end; ++i) {
        const double level = osc_sin(i * angle) + share * osc_sin(i * angle * order);
        out->codes[i] = (uint16_t)(int32_t)(middle + swing * level + 0.5);
    }
    done = end;
    if (done < points) return OSC_MORE;
    out->awg_count = points;
    osc_readout("Points", points, 0, "");
    osc_readout("Harmonic", share * 100, 1, "%");
    osc_status("One period of the fundamental");
    return OSC_DONE;
}
