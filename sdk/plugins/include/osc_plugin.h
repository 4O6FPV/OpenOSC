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

/* What plugin.json asks for: osc-plugin.mjs gives both to the compiler. */
#ifndef OSC_PLUGIN_ABI_MINOR
/* A standalone include has no manifest. Keep the previous default for existing extension sources. */
#define OSC_PLUGIN_ABI_MINOR 3
#define OSC_PLUGIN_FEATURES 255
#endif
#if OSC_PLUGIN_ABI_MINOR < 2
#define OSC_SINCE_0_2 __attribute__((unavailable("needs \"abi\": \"0.2\" in plugin.json")))
#else
#define OSC_SINCE_0_2
#endif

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
#if OSC_PLUGIN_ABI_MINOR == 4
__attribute__((unavailable("use osc_stream_rows for a foreground stream")))
#endif
static inline uint8_t *osc_rows(unsigned first, unsigned count) {
    OscOutput *out = osc_output();
    out->first_row = first;
    out->row_count = count;
    return out->rows[0];
}

/*
 * The status put together from texts and numbers. What does not fit is left out:
 *     OscLine line = osc_line();
 *     osc_add(&line, "FAIL ");
 *     osc_add_number(&line, failed);
 */
typedef struct OscLine { char *at, *end; } OscLine;
static inline OscLine osc_line(void) {
    char *const status = osc_output()->status;
    return (OscLine){status, status + sizeof osc_output()->status - 1}; /* The host cleared it: the NUL is there. */
}
static inline void osc_add(OscLine *line, const char *text) {
    while (*text && line->at < line->end) *line->at++ = *text++;
}
static inline void osc_add_number(OscLine *line, uint32_t value) {
    uint32_t digits = 1;
    for (uint32_t rest = value; rest > 9; rest /= 10) ++digits;
    if (digits > (uint32_t)(line->end - line->at)) return;
    line->at += digits;
    for (char *to = line->at; digits; --digits, value /= 10) *--to = (char)('0' + value % 10);
}

/* ---- ABI 0.2, Scope and generator ------------------------------------------------------------------ */

/* The clock, the state of the instrument and all twelve settings; the other channel; the reference. */
OSC_SINCE_0_2 static inline const OscContext *osc_context(void) { return (const OscContext *)OSC_CONTEXT_OFFSET; }
/* What the plugin asks for in this step. */
OSC_SINCE_0_2 static inline OscRequest *osc_request(void) { return (OscRequest *)OSC_REQUEST_OFFSET; }
/* Setting `index` of plugin.json, from 0. */
OSC_SINCE_0_2 static inline double osc_param(unsigned index) { return osc_context()->params[index]; }

/* A call between two records, without samples. Test it first: OSC_INPUT_FIRST and OSC_INPUT_LAST are set too. */
OSC_SINCE_0_2 static inline bool osc_is_tick(void) { return osc_input()->flags & OSC_INPUT_TICK; }

/* return osc_seek(sample): the next step begins with this sample of the record. */
OSC_SINCE_0_2 static inline uint32_t osc_seek(uint32_t sample) {
    osc_request()->next_offset = sample;
    return OSC_SEEK;
}

/*
 * osc_act(OSC_ACTION_LOG | OSC_ACTION_HOLD), in the step that returns OSC_DONE. The instrument follows while the user
 * allows it: osc_context()->flags & OSC_CONTEXT_ARMED. An action without its feature does not compile.
 */
#define OSC_ALLOWED_ACTIONS \
    ((OSC_PLUGIN_FEATURES & OSC_FEATURE_HOLD ? OSC_ACTION_HOLD : 0u) | (OSC_PLUGIN_FEATURES & OSC_FEATURE_LOG ? OSC_ACTION_LOG : 0u) | \
     (OSC_PLUGIN_FEATURES & OSC_FEATURE_SAVE ? OSC_ACTION_RAW | OSC_ACTION_CSV | OSC_ACTION_PNG : 0u))
OSC_SINCE_0_2 static inline void osc_act(uint32_t actions)
#if OSC_PLUGIN_ABI_MINOR != 3 && OSC_PLUGIN_ABI_MINOR != 5
    __attribute__((diagnose_if(actions & ~OSC_ALLOWED_ACTIONS, "plugin.json lacks the feature: \"hold\", \"log\" or \"save\"", "error")))
#endif
 {
    osc_request()->actions |= actions;
}

#if OSC_PLUGIN_ABI_MINOR == 4
/* A request is for this step. A result is from the preceding step of the same job, or all zero. */
static inline OscStream *osc_stream(void) { return (OscStream *)OSC_STREAM_OFFSET; }
static inline const OscStreamResult *osc_filtered(void) { return (const OscStreamResult *)OSC_STREAM_RESULT_OFFSET; }
static inline void osc_resample(const uint8_t *source, unsigned count, uint32_t stride_q16) {
    OscStream *s = osc_stream();
    s->source = (uint32_t)(uintptr_t)source;
    s->count = count;
    s->stride = stride_q16;
}
static inline void *osc_stream_rows(unsigned first, unsigned count, unsigned format) {
    osc_stream()->format = format;
    osc_output()->first_row = first;
    osc_output()->row_count = count;
    return osc_output()->stream;
}
/* Use the current native result for luma. U and V are page offsets or OSC_STREAM_CONSTANT + value. */
static inline void osc_filtered_row(unsigned row, uint32_t u, uint32_t v) {
    osc_stream_rows(row, 1, OSC_STREAM_PLANAR);
    osc_output()->planes[0] = (OscStreamPlanes){OSC_STREAM_RESULT_OFFSET + offsetof(OscStreamResult, samples), u, v};
}
#endif

#if OSC_PLUGIN_ABI_MINOR == 3 || OSC_PLUGIN_ABI_MINOR == 5
/* The host refreshes these packets each step. Never keep pointers to fields as event history. */
static inline const OscEvent *osc_event(void) { return (const OscEvent *)OSC_EVENT_OFFSET; }
static inline OscReply *osc_reply(void) { return (OscReply *)OSC_REPLY_OFFSET; }
static inline bool osc_has(uint32_t ports) { return (osc_event()->ports & ports) == ports; }
static inline uint8_t *osc_store(void) { return (uint8_t *)OSC_STORE_OFFSET; }
static inline void osc_store_update(unsigned size) { osc_reply()->store_size = size; }
static inline void osc_control(uint32_t op, uint32_t channel, double value) {
    osc_reply()->control = (OscControl){op, channel, value};
}
static inline bool osc_point(uint32_t index, float value) {
    OscReply *out = osc_reply();
    if (out->point_count >= OSC_STEP_POINTS) return false;
    out->points[out->point_count++] = (OscPoint){index, value};
    return true;
}
/* Return false on a full step. Text is clipped to the destination with room for a NUL. */
static inline void osc_text(char *out, unsigned capacity, const char *text) {
    while (capacity > 1 && *text) { *out++ = *text++; --capacity; }
    *out = 0;
}
static inline bool osc_marker(uint32_t index, const char *text) {
    OscReply *out = osc_reply();
    if (out->marker_count >= OSC_STEP_MARKERS) return false;
    OscMarker *m = &out->markers[out->marker_count++];
    m->index = index;
    osc_text(m->text, sizeof m->text, text);
    return true;
}
static inline bool osc_packet(uint32_t first, uint32_t last, uint32_t value, uint32_t flags, const char *text) {
    OscReply *out = osc_reply();
    if (out->packet_count >= OSC_STEP_PACKETS) return false;
    OscPacket *p = &out->packets[out->packet_count++];
    p->first = first; p->last = last; p->value = value; p->flags = flags;
    osc_text(p->text, sizeof p->text, text);
    return true;
}
static inline void osc_clear_panel(void) { osc_reply()->clear_panel = 1; }
static inline bool osc_widget(unsigned kind, int x, int y, int x2, int y2, uint32_t rgb, const char *text) {
    OscReply *out = osc_reply();
    if (out->widget_count >= OSC_STEP_WIDGETS) return false;
    OscWidget *w = &out->widgets[out->widget_count++];
    w->kind = kind; w->x = x; w->y = y; w->x2 = x2; w->y2 = y2; w->rgb = rgb;
    osc_text(w->text, sizeof w->text, text);
    return true;
}

#if OSC_PLUGIN_ABI_MINOR == 5
static inline const OscInstrument *osc_instrument(void) { return (const OscInstrument *)OSC_INSTRUMENT_OFFSET; }
static inline OscOptions *osc_options(void) { return (OscOptions *)OSC_OPTIONS_OFFSET; }
/* Publish menus on START. The matching parameter spans 0..count-1. */
static inline bool osc_menu(unsigned parameter, const char *const *labels, unsigned count) {
    OscOptions *o = osc_options();
    if (o->menu_count >= OSC_MENUS || count < 2 || count > OSC_CHOICES) return false;
    o->set |= OSC_SET_MENUS;
    OscMenu *m = &o->menus[o->menu_count++];
    m->parameter = parameter;
    m->count = count;
    for (unsigned i = 0; i < count; ++i) osc_text(m->labels[i], sizeof m->labels[i], labels[i]);
    return true;
}
/* Install on START or SETTINGS. An empty list clears the previous rules. */
static inline void osc_clear_rules(void) {
    osc_options()->set |= OSC_SET_RULES;
    osc_options()->rule_count = 0;
}
static inline bool osc_rule(const OscRule *rule) {
    OscOptions *o = osc_options();
    if (o->rule_count >= OSC_RULES) return false;
    o->set |= OSC_SET_RULES;
    o->rules[o->rule_count++] = *rule;
    return true;
}
static inline void osc_threshold(unsigned falling, unsigned rising) {
    OscOptions *o = osc_options();
    o->set |= OSC_SET_EDGES;
    o->falling = falling;
    o->rising = rising;
}
#endif
#endif
#endif
