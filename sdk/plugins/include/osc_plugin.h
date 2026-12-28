#ifndef OSC_PLUGIN_H
#define OSC_PLUGIN_H
/* What a plugin includes: the ABI, its two entry points and short helpers for the output (docs/PLUGINS.md). */
#include "openosc/plugin/abi.h"
#include <stdbool.h>

/* OSC_EVAL double name(double x, double p0, double p1, double p2, double p3) */
#define OSC_EVAL __attribute__((export_name(OSC_EVAL_EXPORT)))
/* OSC_STEP uint32_t name(uint32_t input_bytes) */
#define OSC_STEP __attribute__((export_name(OSC_STEP_EXPORT)))

/* "No result": the instrument leaves the value empty. */
#define OSC_NAN __builtin_nan("")

static inline const OscInput *osc_input(void) { return (const OscInput *)OSC_INPUT_OFFSET; }
static inline OscOutput *osc_output(void) { return (OscOutput *)OSC_OUTPUT_OFFSET; }

/*
 * Copies a string literal into a field of the output, whole and with its NUL, in a few instructions. A literal
 * that does not fit is a compile error: "array size is negative".
 */
#define OSC_COPY_TEXT(field, text) \
    ((void)sizeof(struct { char too_long[sizeof(text) <= sizeof(field) ? 1 : -1]; }), (void)__builtin_memcpy(field, "" text, sizeof(text)))

/* osc_status("...") sets the one line under the picture: up to 47 characters. A step without it leaves the line. */
#define osc_status(text) OSC_COPY_TEXT(osc_output()->status, text)

/*
 * osc_readout("label", value, decimals, "unit") adds a number under the picture, the first call of a step the
 * first one: a label of up to 11 characters, a unit of up to 7.
 */
#define osc_readout(name, number, places, unit_text) \
    do { \
        OscReadout *const osc_next = osc_next_readout(number, places); \
        OSC_COPY_TEXT(osc_next->label, name); \
        OSC_COPY_TEXT(osc_next->unit, unit_text); \
    } while (0)
static inline OscReadout *osc_next_readout(double value, unsigned decimals) {
    OscOutput *out = osc_output();
    /* A call too many replaces the last one. */
    OscReadout *r = &out->readouts[out->readout_count < OSC_READOUTS ? out->readout_count++ : OSC_READOUTS - 1];
    r->value = value;
    r->decimals = decimals;
    return r;
}

/* Room for `count` rows of the picture from row `first` on. One call a step. */
static inline uint8_t *osc_rows(unsigned first, unsigned count) {
    OscOutput *out = osc_output();
    out->first_row = first;
    out->row_count = count;
    return out->rows[0];
}
#endif
