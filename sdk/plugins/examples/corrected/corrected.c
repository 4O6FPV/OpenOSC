#include "osc_plugin.h"

/* A separate result. The instrument retains its own calibration and statistics. */
OSC_STEP uint32_t step(uint32_t bytes) {
    (void)bytes;
    const OscEvent *e = osc_event();
    const OscInstrument *i = osc_instrument();
    static bool show_range;
    if (e->kind == OSC_EVENT_KEY) show_range = !show_range;
    if (e->kind == OSC_EVENT_METER || e->kind == OSC_EVENT_KEY) {
        const bool voltage = i->function == OSC_DMM_DC_V || i->function == OSC_DMM_DC_MV;
        const bool ok = voltage && e->meter_source == OSC_SOURCE_DC_VOLTAGE &&
                        (e->meter_flags & OSC_METER_VALID) && !(e->meter_flags & OSC_METER_RELATIVE);
        osc_readout("Adjusted", ok ? e->meter_value * osc_param(0) + osc_param(1) / 1000 : OSC_NAN, 5, "V");
        if (show_range) osc_readout("Range", ok && i->range ? i->full_scale : OSC_NAN, 3, "V");
        else osc_readout("Raw", ok ? i->raw_value : OSC_NAN, 5, "V");
    }
    return OSC_DONE;
}
