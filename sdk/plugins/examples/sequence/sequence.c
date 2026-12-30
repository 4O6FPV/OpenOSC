#include "osc_plugin.h"

/* Two acknowledged frequency changes on an already enabled output. F3 again requests restore. */
enum Stage { Idle, Tuning, Waiting, Restoring };
static enum Stage stage;
static unsigned index, direction;
static uint32_t since;
static void restore(void) {
    stage = Restoring;
    osc_control(OSC_CONTROL_RESTORE, 0, 0);
}
static void tune(void) {
    stage = Tuning;
    osc_control(OSC_CONTROL_FREQUENCY, 0, osc_param(direction == 1 ? 1 + index : 2 - index));
}
OSC_STEP uint32_t step(uint32_t bytes) {
    (void)bytes;
    const OscEvent *event = osc_event();
    const OscInstrument *i = osc_instrument();
    const uint32_t now = osc_context()->now_ms;
    if (event->kind == OSC_EVENT_START) {
        const char *names[] = {"Off", "Forward", "Reverse"};
        osc_menu(0, names, 3);
    }
    if (!(osc_context()->flags & OSC_CONTEXT_ARMED)) {
        stage = Idle;
        osc_status("Enable GEN and allow actions");
        return OSC_DONE;
    }
    if (event->kind == OSC_EVENT_RESULT) {
        if (stage == Restoring) {
            stage = Idle;
            if (event->result != OSC_RESULT_OK) osc_status("Check generator settings");
            else osc_status("Restored");
            return OSC_DONE;
        }
        if (event->result != OSC_RESULT_OK) restore();
        else if (stage == Tuning) { stage = Waiting; since = now; }
    } else if (event->kind == OSC_EVENT_KEY && event->key == 3) {
        if (stage != Idle) restore();
        else if ((i->generator_flags & OSC_GEN_CONFIRMED) && osc_param(0) >= 1) {
            index = 0;
            direction = (unsigned)osc_param(0);
            tune();
        }
    } else if (stage == Waiting && !(i->generator_flags & OSC_GEN_ENABLED)) restore();
    else if (stage == Waiting && now - since >= 1000) {
        if (++index == 2) restore();
        else tune();
    }
    if (stage == Idle) osc_status("F3 starts with GEN on");
    else if (stage == Restoring) osc_status("Restoring");
    else osc_status("F3 stops");
    osc_readout("Requested", i->frequency_hz, 1, "Hz");
    return OSC_DONE;
}
