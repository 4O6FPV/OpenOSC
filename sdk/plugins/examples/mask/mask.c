/* Per-column envelope, including narrow spikes. Every sample of a finished job contributes.
 * Learn the first complete record or use the instrument's REF. F3 starts a fresh series.
 * No file name, hardware register or pointer into a capture ever enters the module. */
#include "osc_plugin.h"

#define W OSC_CANVAS_WIDTH
#define H OSC_CANVAS_HEIGHT

typedef struct {
    uint8_t low[W], high[W];
} Envelope;

static struct {
    Envelope reference;
    double rate, scale, offset;
    uint32_t samples, channel, sequence, time, lastSeen, lastSignal, passes, failures, saves;
    bool ready, external, timedOut;
} series;

static struct {
    Envelope trace, band;
    uint32_t x, index, row;
    int margin;
    bool learn, repeat, drawing;
} job;

static unsigned setting(unsigned i) { return (unsigned)(osc_param(i) + 0.5); }

static void counts(void) {
    osc_readout("PASS", series.passes, 0, "");
    osc_readout("FAIL", series.failures, 0, "");
}

static bool finished(void) {
    const unsigned limit = setting(6);
    return limit && series.passes + series.failures >= limit;
}

static uint32_t idle(const OscContext *ctx) {
    const unsigned timeout = setting(7) * 1000;
    if (series.ready && !finished() && timeout && !(ctx->flags & OSC_CONTEXT_HELD) &&
        ctx->now_ms - series.lastSignal >= timeout && !series.timedOut) {
        series.timedOut = true;
        ++series.failures;
        osc_status("No signal");
        if (setting(9) && (ctx->flags & OSC_CONTEXT_ARMED)) osc_act(OSC_ACTION_LOG);
    }
    counts();
    return OSC_DONE;
}

static void learn(const OscInput *in) {
    series.ready = true;
    series.external = setting(4);
    series.rate = in->sample_rate;
    series.scale = in->volts_per_code;
    series.offset = in->volts_offset;
    series.channel = in->channel;
    series.samples = in->total;
    series.passes = series.failures = series.saves = 0;
    if (!series.external) series.reference = job.trace;
}

/* Each column costs at most ten neighbouring columns to either side. */
static void compare(unsigned x, const OscContext *ctx) {
    const bool external = setting(4);
    const uint8_t *low = external ? ctx->ref_low : series.reference.low;
    const uint8_t *high = external ? ctx->ref_high : series.reference.high;
    int a = 255, b = 0;
    if (job.learn && !external) {
        a = job.trace.low[x];
        b = job.trace.high[x];
    } else {
        const int left = (int)x - (int)setting(3);
        const int right = (int)x + (int)setting(2);
        for (int i = left < 0 ? 0 : left; i <= right && i < (int)W; ++i) {
            if (low[i] < a) a = low[i];
            if (high[i] > b) b = high[i];
        }
    }
    a -= (int)setting(1);
    b += (int)setting(0);
    job.band.low[x] = a < 0 ? 0 : a;
    job.band.high[x] = b > 255 ? 255 : b;
    int below = job.trace.low[x] - a, above = b - job.trace.high[x];
    if (below < job.margin) job.margin = below;
    if (above < job.margin) job.margin = above;
}

/* Read all the codes. A block can span several columns or end in the middle of one.
 * Yield after a bounded amount of work, including on the last block. */
static uint32_t reduce(const OscInput *in, const OscContext *ctx) {
    const uint32_t x = job.x, end = (x + 1) * in->total / W;
    uint32_t stop = job.index + 80;
    if (stop > end) stop = end;
    if (stop > in->offset + in->count) stop = in->offset + in->count;
    unsigned a = job.trace.low[x], b = job.trace.high[x];
    for (uint32_t at = job.index; at < stop; ++at) {
        const uint8_t code = in->samples[at - in->offset];
        if (code < a) a = code;
        if (code > b) b = code;
    }
    job.trace.low[x] = a;
    job.trace.high[x] = b;
    job.index = stop;
    if (stop == end) {
        compare(x, ctx);
        if (++job.x == W) {
            job.drawing = true;
            job.row = job.x = 0;
            return OSC_AGAIN;
        }
    }
    return stop == in->offset + in->count ? OSC_MORE : OSC_AGAIN;
}

static unsigned row(uint8_t code) { return (255u - code) * (H - 1) / 255; }

/* Build a row in the output buffer, then publish it in one step. */
static bool draw(void) {
    uint8_t *pixels = osc_output()->rows[0];
    const unsigned y = job.row;
    for (unsigned i = 0; i < 20; ++i) {
        const unsigned x = job.x++;
        const bool inBand = y >= row(job.band.high[x]) && y <= row(job.band.low[x]);
        const bool onTrace = y >= row(job.trace.high[x]) && y <= row(job.trace.low[x]);
        /* A single code can cross a limit without crossing a pixel boundary. */
        const bool outside = !inBand ||
            (y == row(job.trace.high[x]) && job.trace.high[x] > job.band.high[x]) ||
            (y == row(job.trace.low[x]) && job.trace.low[x] < job.band.low[x]);
        pixels[x] = onTrace ? (outside ? OSC_RGB332(255, 32, 0) : OSC_RGB332(255, 255, 255))
                            : (inBand ? OSC_RGB332(0, 128, 128) : 0);
    }
    if (job.x < W) return false;
    osc_rows(job.row++, 1);
    job.x = 0;
    return job.row == H;
}

static void seen(const OscInput *in, const OscContext *ctx) {
    series.lastSeen = in->sequence;
    series.lastSignal = ctx->now_ms;
    series.timedOut = false;
}

static uint32_t publish(const OscInput *in, const OscContext *ctx) {
    if (job.learn) learn(in);
    const bool reference = job.learn && !series.external;
    const bool fail = job.margin < 0;
    if (!job.repeat) {
        series.time = ctx->now_ms;
        seen(in, ctx);
        series.sequence = in->sequence;
        if (!reference) {
            if (fail) ++series.failures;
            else ++series.passes;
            if (ctx->flags & OSC_CONTEXT_ARMED) {
                uint32_t actions = setting(9) >= (fail ? 1u : 2u) ? OSC_ACTION_LOG : 0;
                if (fail && setting(8)) actions |= OSC_ACTION_HOLD;
                if (fail && setting(10) && series.saves < setting(11)) {
                    actions |= OSC_ACTION_RAW << (setting(10) - 1);
                    ++series.saves;
                }
                osc_act(actions);
            }
        }
    }
    counts();
    if (reference) osc_status("Reference learned");
    else {
        OscLine line = osc_line();
        osc_add(&line, fail ? "FAIL outside by " : "PASS margin ");
        osc_add_number(&line, fail ? -job.margin : job.margin);
        osc_add(&line, " codes");
        if (finished()) osc_add(&line, " - finished");
    }
    return OSC_DONE;
}

OSC_STEP uint32_t mask_step(uint32_t bytes) {
    (void)bytes;
    const OscInput *in = osc_input();
    const OscContext *ctx = osc_context();
    if (in->flags & OSC_INPUT_FIRST) {
        if (ctx->flags & OSC_CONTEXT_KEY) {
            series.ready = false;
            series.passes = series.failures = series.saves = 0;
            if (osc_is_tick()) osc_status("Waiting for a new reference");
        }
        if (osc_is_tick()) return idle(ctx);
        if (in->total < W) return osc_status("Need at least 160 samples"), OSC_DONE;
        if (setting(4) && !(ctx->flags & OSC_CONTEXT_REFERENCE))
            return osc_status("Capture REF in the time view first"), OSC_DONE;
        job.learn = !series.ready || series.channel != in->channel || series.samples != in->total ||
                    series.rate != in->sample_rate || series.scale != in->volts_per_code ||
                    series.offset != in->volts_offset || series.external != setting(4);
        job.repeat = !job.learn && in->sequence == series.sequence;
        if (!job.learn && finished()) {
            counts();
            return osc_status("Finished - F3 to restart"), OSC_DONE;
        }
        if (!job.learn && !job.repeat && ctx->now_ms - series.time < setting(5) * 1000) {
            if (series.lastSeen != in->sequence) seen(in, ctx);
            counts();
            return osc_status("Waiting for the next check"), OSC_DONE;
        }
        job.x = job.index = 0;
        job.margin = 255;
        job.drawing = false;
        __builtin_memset(job.trace.low, 255, W);
        __builtin_memset(job.trace.high, 0, W);
        return OSC_AGAIN;
    }
    if (!job.drawing) return reduce(in, ctx);
    return draw() ? publish(in, ctx) : OSC_AGAIN;
}
