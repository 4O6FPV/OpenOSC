#include "osc_plugin.h"

/* Signed charge by trapezoidal integration. Ignore missing intervals and never integrate across a restart. */
OSC_STEP uint32_t step(uint32_t bytes) {
    (void)bytes;
    static double mah, last;
    static uint32_t time, sequence, gaps;
    static bool ready;
    const OscEvent *e = osc_event();
    switch (e->kind) {
    case OSC_EVENT_START:
        if (e->store_size == sizeof mah) {
            __builtin_memcpy(&mah, osc_store(), sizeof mah);
            if (!__builtin_isfinite(mah)) mah = 0;
        }
        break;
    case OSC_EVENT_KEY:
    case OSC_EVENT_COMMAND:
        if (e->kind == OSC_EVENT_KEY ? e->key == 3 : !__builtin_memcmp(e->command, "RESET", 6)) {
            ready = false;
            mah = 0;
            gaps = 0;
        }
        break;
    case OSC_EVENT_METER: {
        const bool dc = e->meter_source == OSC_SOURCE_DC_CURRENT && (e->meter_flags & OSC_METER_VALID) &&
                        !(e->meter_flags & OSC_METER_RELATIVE);
        /* Toggling HOLD can report a new flag on the same live sample. No interval has elapsed. */
        if (ready && dc && sequence == e->meter_sequence && time == e->meter_ms && last == e->meter_value) break;
        const uint32_t elapsed = e->meter_ms - time;
        if (ready) {
            if (dc && !(e->meter_flags & OSC_METER_GAP) && elapsed <= 2000)
                mah += (last + e->meter_value) * elapsed / 7200.0;
            else ++gaps;
        }
        ready = dc;
        sequence = e->meter_sequence;
        last = e->meter_value;
        time = e->meter_ms;
        break;
    }
    default: return OSC_DONE;
    }
    if (osc_has(OSC_PORT_STORE)) {
        __builtin_memcpy(osc_store(), &mah, sizeof mah);
        osc_store_update(sizeof mah);
    }
    if (osc_has(OSC_PORT_PANEL)) {
        osc_clear_panel();
        osc_widget(OSC_WIDGET_TEXT, 10, 24, 0, 0, 0xffffff, "DC charge");
        osc_widget(OSC_WIDGET_LINE, 10, 43, 146, 43, 0x27bbdd, "");
        osc_widget(OSC_WIDGET_TEXT, 10, 60, 0, 0, 0x27bbdd, ready ? "Integrating" : "Waiting for DC A");
    }
    osc_readout("Charge", mah, 4, "mAh");
    osc_readout("Gaps", gaps, 0, "-");
    if (!ready) osc_status("Select DC A, REL off");
    else if (gaps) osc_status("Missing intervals excluded");
    else osc_status("DC A / F3 resets");
    return OSC_DONE;
}
