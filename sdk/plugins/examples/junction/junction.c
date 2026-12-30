#include "osc_plugin.h"

/* Inclusive rules need the previous binary64 value at a positive, exclusive upper limit. */
static double below(double limit) {
    union { double value; uint64_t bits; } n = {.value = limit};
    --n.bits;
    return n.value;
}

/* Classify the measured forward drop only. Neither the material nor the test current is known. */
static void install(void) {
    const unsigned palette = (unsigned)osc_param(1);
    const bool sound = osc_has(OSC_PORT_SOUND) && osc_param(2) >= 1;
    const double boundary = ((unsigned)osc_param(3) - 0.5) / 1000;
    OscRule rule = {
        .function = OSC_DMM_DIODE, .source = OSC_SOURCE_DC_VOLTAGE,
        .on_ms = 80, .off_ms = 80, .confirm = osc_param(0) >= 1 ? 2 : 1,
        .low = 0.1005, .high = below(boundary),
        .pulses = 2, .pitch_hz = sound ? 1600 : 0, .caption = "Schottky?"
    };
    /* Half-millivolt ties go to the upper band. */
    rule.rgb = palette == 1 ? 0x66eaff : palette == 2 ? 0 : 0xffdc00;
    OscRule upper = rule;
    upper.low = boundary;
    upper.high = below(0.9005);
    upper.rgb = palette == 1 ? 0xffffff : palette == 2 ? 0 : 0x22ee66;
    upper.pulses = 1;
    upper.pitch_hz = sound ? 2400 : 0;
    osc_text(upper.caption, sizeof upper.caption, "Si?");
    upper.flags = rule.flags = osc_param(4) >= 1 ? OSC_RULE_BODY : 0;
    osc_rule(&upper);
    osc_rule(&rule);
}
OSC_STEP uint32_t step(uint32_t bytes) {
    (void)bytes;
    const unsigned kind = osc_event()->kind;
    if (kind == OSC_EVENT_START) {
        const char *profiles[] = {"Fast", "Stable"};
        const char *colours[] = {"Green/Gold", "White/Cyan", "Label only"};
        const char *sounds[] = {"Off", "On"};
        const char *areas[] = {"Band", "Body"};
        osc_menu(4, areas, 2);
        osc_menu(0, profiles, 2);
        osc_menu(1, colours, 3);
        osc_menu(2, sounds, 2);
    }
    if (kind == OSC_EVENT_START || kind == OSC_EVENT_SETTINGS) install();
    if (kind == OSC_EVENT_METER) {
        const OscInstrument *i = osc_instrument();
        if (i->function != OSC_DMM_DIODE) osc_status("Select diode test");
        else if (i->status == OSC_READING_OVERLOAD) osc_status("OL");
        else if (i->status == OSC_READING_OK) osc_status("Forward drop");
        else osc_status("No reading");
    }
    return OSC_DONE;
}
