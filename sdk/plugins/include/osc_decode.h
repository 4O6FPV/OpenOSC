#ifndef OSC_DECODE_H
#define OSC_DECODE_H
#include <stdbool.h>
#include <stdint.h>

/* Keep one state per input across consecutive blocks. Zero it at the start of each record or seek. */
typedef struct OscPulse {
    uint32_t rise, width, period;
    bool started, complete;
} OscPulse;

static inline bool osc_pulse(OscPulse *p, uint32_t index, bool high) {
    if (high) {
        p->period = p->started ? index - p->rise : 0;
        p->rise = index;
        p->started = true;
        p->complete = false;
    } else if (p->started && !p->complete && index > p->rise) {
        p->width = index - p->rise;
        p->complete = true;
        return true;
    }
    return false;
}

/* 8N1, 8E1 and 8O1, LSB first. Supply one ADC code at a time, including the first idle level.
 * A completed character includes its absolute sample indices and independent error flags. */
enum { OSC_UART_NONE, OSC_UART_EVEN, OSC_UART_ODD };
typedef struct OscUart {
    double bit_samples;
    uint32_t first, last;
    unsigned step, parity;
    uint8_t byte, threshold;
    bool inverted, high, parity_error, framing_error;
} OscUart;

static inline bool osc_uart_init(OscUart *u, double rate, unsigned baud, uint8_t threshold, unsigned parity, bool inverted) {
    *u = (OscUart){0};
    if (!baud || !(rate >= 2.0 * baud && rate <= 16777216.0 * baud) || !threshold || parity > OSC_UART_ODD) return false;
    u->bit_samples = rate / baud;
    u->threshold = threshold;
    u->parity = parity;
    u->inverted = inverted;
    return true;
}
static inline bool osc_uart_sample(OscUart *u, uint32_t index, uint8_t code) {
    const bool high = (code >= u->threshold) != u->inverted;
    const bool start = !high && u->high;
    u->high = high;
    if (!u->step) {
        if (!start || !u->bit_samples) return false;
        u->first = index;
        u->step = 1;
        u->byte = 0;
        u->parity_error = u->framing_error = false;
    }
    if (index - u->first < (u->step - 0.5) * u->bit_samples) return false;
    const unsigned bit = u->step++;
    if (bit == 1) {
        if (high) u->step = 0; /* False start. */
    } else if (bit <= 9) u->byte |= (unsigned)high << (bit - 2);
    else if (bit == 10 && u->parity)
        u->parity_error = (__builtin_parity((unsigned)u->byte) ^ high) != (u->parity == OSC_UART_ODD);
    else {
        u->framing_error = !high;
        u->last = index;
        u->step = 0;
        return true;
    }
    return false;
}

/* Give the frame its own byte buffer and capacity. Set count to zero after consuming a frame.
 * On failure discard the partial frame, then let the protocol decide where to resynchronize.
 * max_gap counts samples from the previous stop bit centre to the next start edge, zero disables it. */
typedef struct OscByteFrame {
    uint8_t *bytes;
    unsigned capacity, count;
    uint32_t first, last;
} OscByteFrame;

static inline bool osc_frame_push(OscByteFrame *f, const OscUart *u, uint32_t max_gap) {
    if (!f->bytes || f->count >= f->capacity || u->framing_error || u->parity_error ||
        (f->count && (u->first <= f->last || (max_gap && u->first - f->last > max_gap)))) {
        f->count = 0;
        return false;
    }
    if (!f->count) f->first = u->first;
    f->last = u->last;
    f->bytes[f->count++] = u->byte;
    return true;
}

/* Incremental checksums. The caller chooses the initial value and the covered bytes. */
static inline uint8_t osc_sum8(uint8_t sum, uint8_t byte) { return (uint8_t)(sum + byte); }
static inline uint8_t osc_fold8(uint8_t sum, uint8_t byte) {
    const unsigned next = (unsigned)sum + byte;
    return (uint8_t)(next + (next >> 8));
}
#endif
