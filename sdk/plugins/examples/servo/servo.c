#include "osc_plugin.h"
#include "osc_decode.h"

/* Width and period in microseconds. A cursor pair selects complete high pulses inside the interval. */
OSC_STEP uint32_t step(uint32_t bytes) {
    (void)bytes;
    const OscEvent *e = osc_event();
    const OscInput *in = osc_input();
    static OscPulse pulse;
    static unsigned count, dropped, cursor;
    static double minimum, maximum, width, period;
    if (e->kind == OSC_EVENT_START || e->kind == OSC_EVENT_SETTINGS) osc_threshold(116, 140);
    if (e->kind != OSC_EVENT_RECORD || !(in->sample_rate > 0)) return OSC_DONE;
    if (in->flags & OSC_INPUT_FIRST) {
        pulse = (OscPulse){0};
        count = dropped = cursor = 0;
        width = minimum = maximum = period = OSC_NAN;
    }
    const double us = 1e6 / in->sample_rate;
    const uint32_t a = e->cursor_a, b = e->cursor_b;
    /* Keep even alternating full-scale noise within the step budget. */
    const unsigned end = cursor + 16;
    for (; cursor < e->edge_count; ++cursor) {
        if (cursor == end) return OSC_AGAIN;
        const OscEdge edge = e->edges[cursor];
        if (!osc_pulse(&pulse, edge.index, edge.level)) continue;
        if (a < in->total && b < in->total &&
            (pulse.rise < (a < b ? a : b) || edge.index > (a < b ? b : a))) continue;
        const double high = pulse.width * us;
        if (high < 400 || high > 2600) continue;
        if (!count || high < minimum) minimum = high;
        if (!count || high > maximum) maximum = high;
        if (!count && osc_has(OSC_PORT_MARKER)) osc_marker(pulse.rise, "PWM");
        width = high;
        period = pulse.period ? pulse.period * us : OSC_NAN;
        ++count;
        if (!osc_packet(pulse.rise, edge.index - 1, (uint32_t)(high + 0.5), 0, "us")) ++dropped;
    }
    cursor = 0;
    if (!(in->flags & OSC_INPUT_LAST)) return OSC_MORE;
    osc_readout("Width", width, 1, "us");
    osc_readout("Period", period, 1, "us");
    if (osc_has(OSC_PORT_PANEL)) {
        osc_clear_panel();
        if (count) {
            osc_widget(OSC_WIDGET_TEXT, 4, 8, 4, 8, 0xffffff, "High time");
            osc_widget(OSC_WIDGET_BOX, 4, 28, 4 + (int)(width / 18), 40, 0x48dd88, "");
        }
    }
    if (dropped) osc_status("Some pulses omitted");
    else if (!count) osc_status("No complete servo pulse");
    else {
        OscLine line = osc_line();
        osc_add(&line, "Spread us: ");
        osc_add_number(&line, (uint32_t)(maximum - minimum + 0.5));
    }
    return OSC_DONE;
}
