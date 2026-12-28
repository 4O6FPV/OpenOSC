#include "osc_plugin.h"

/* The operator connects the signal and enables the generator. One F3 press runs one check. */
enum Stage { Idle, Tuning, Settling, Starting, Measuring, Restoring };
static enum Stage stage;
static uint32_t since, previous;
static double low, high, vpp;
static enum { Ready, Measured, Refused, TimedOut, BadInput, RestoreFailed } outcome;

/* Every new record starts a fresh result. Keep the last outcome visible until the next check. */
static void report(void) {
    switch (outcome) {
    case Measured:
        osc_readout("Vpp", vpp, 3, "V");
        if (vpp >= osc_param(1)) osc_status("PASS");
        else osc_status("FAIL");
        break;
    case Refused: osc_status("Request refused or busy"); break;
    case TimedOut: osc_status("No new record"); break;
    case BadInput: osc_status("Need calibrated voltage"); break;
    case RestoreFailed: osc_status("Check restored settings"); break;
    case Ready:
        if (stage == Idle) osc_status("Press F3 to start");
        else if (stage == Starting || stage == Measuring) osc_status("Waiting for Single");
        else osc_status("Setting frequency");
        break;
    }
}
static void restore(void) {
    stage = Restoring;
    osc_control(OSC_CONTROL_RESTORE, 0, 0);
}
OSC_STEP uint32_t step(uint32_t bytes) {
    (void)bytes;
    const OscEvent *event = osc_event();
    const OscInput *in = osc_input();
    const uint32_t now = osc_context()->now_ms;
    if (!(osc_context()->flags & OSC_CONTEXT_ARMED)) {
        stage = Idle;
        outcome = Ready;
        osc_status("Allow actions, enable GEN, then F3");
        return OSC_DONE;
    }
    if (event->kind == OSC_EVENT_KEY && event->key == 3 && stage == Idle) {
        outcome = Ready;
        osc_control(OSC_CONTROL_FREQUENCY, 0, osc_param(0));
        stage = Tuning;
    } else if (event->kind == OSC_EVENT_RESULT) {
        if (stage == Restoring) {
            if (event->result != OSC_RESULT_OK) outcome = RestoreFailed;
            stage = Idle;
        } else if (event->result != OSC_RESULT_OK) {
            outcome = Refused;
            restore();
        } else if (stage == Tuning) {
            stage = Settling;
            since = now;
        } else if (stage == Starting) {
            stage = Measuring;
            since = now;
        }
    } else if (event->kind == OSC_EVENT_TIMER) {
        if (stage == Settling && now - since >= 250) {
            stage = Starting;
            osc_control(OSC_CONTROL_SINGLE, 0, 0);
        } else if (stage == Measuring && now - since >= 5000) {
            outcome = TimedOut;
            restore();
        }
    } else if (event->kind == OSC_EVENT_RECORD) {
        if (stage != Measuring || previous == in->sequence || !(osc_context()->flags & OSC_CONTEXT_HELD)) {
            previous = in->sequence;
            report();
            return OSC_DONE;
        }
        if (in->flags & OSC_INPUT_FIRST) { low = 255; high = 0; }
        if (event->minimum < low) low = event->minimum;
        if (event->maximum > high) high = event->maximum;
        if (!(in->flags & OSC_INPUT_LAST)) return OSC_MORE;
        previous = in->sequence;
        if (!(in->volts_per_code > 0) || (in->flags & OSC_INPUT_AMPERES)) outcome = BadInput;
        else {
            outcome = Measured;
            vpp = (high - low) * in->volts_per_code;
        }
        restore();
    }
    report();
    return OSC_DONE;
}
