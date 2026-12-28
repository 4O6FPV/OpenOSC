#include "osc_plugin.h"

/* Measurements use every synchronized pair. Only the displayed trace is thinned. */
OSC_STEP uint32_t step(uint32_t bytes) {
    (void)bytes;
    if (osc_event()->kind != OSC_EVENT_RECORD) return OSC_DONE;
    const OscInput *in = osc_input();
    const OscContext *c = osc_context();
    if (!(c->flags & OSC_CONTEXT_OTHER) || !(c->flags & OSC_CONTEXT_OTHER_AMPERES) ||
        (in->flags & OSC_INPUT_AMPERES) || !in->volts_per_code || !c->other_per_code) {
        osc_status("Select voltage, set other channel to A");
        return OSC_DONE;
    }
    const OscEvent *e = osc_event();
    static double sum, vv, ii, peak;
    static uint32_t next, pairs, peakAt;
    if (in->flags & OSC_INPUT_FIRST) {
        sum = vv = ii = 0;
        next = pairs = 0;
    }
    if (e->pair_count && (!pairs || e->peak_xy > peak)) {
        peak = e->peak_xy;
        peakAt = e->peak_index;
    }
    sum += e->sum_xy;
    vv += e->sum_xx;
    ii += e->sum_yy;
    pairs += e->pair_count;

    const uint32_t stride = (in->total + OSC_TRACE_POINTS - 1) / OSC_TRACE_POINTS;
    while (next < in->offset + in->count) {
        const uint32_t i = next - in->offset;
        const double v = in->volts_offset + in->samples[i] * in->volts_per_code;
        const double amps = c->other_offset + c->other[i] * c->other_per_code;
        osc_point(next, (float)(v * amps));
        next += stride;
    }
    if (!(in->flags & OSC_INPUT_LAST)) return OSC_MORE;
    if (pairs && osc_has(OSC_PORT_MARKER) && peak > osc_param(0)) osc_marker(peakAt, "Peak");
    osc_readout("Power", pairs ? sum / pairs : OSC_NAN, 4, "W");
    osc_readout("PF", vv && ii ? sum / __builtin_sqrt(vv * ii) : OSC_NAN, 3, "-");
    osc_status("Mean power and power factor");
    return OSC_DONE;
}
