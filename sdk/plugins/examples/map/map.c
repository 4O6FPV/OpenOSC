/*
 * A colour map: every row is one record or the next slice of a record, the colour is the
 * level. A signal that repeats once a row draws vertical bands, a drift slants them, a glitch stands out.
 *
 * Slices use one pass. The block gives 512 samples and 4096 instructions, so a row is at least
 * MIN_STEP samples apart from the next one: of shorter slices only every second, third... is drawn.
 */
#include "osc_plugin.h"

#define WIDTH OSC_CANVAS_WIDTH
#define HEIGHT OSC_CANVAS_HEIGHT
#define MIN_STEP 540u     /* 120 rows from 64K samples. Above 512: two rows never end in one block. */
#define MAX_STRETCH 4u    /* Picture rows a slice of a short record may fill. */
#define POSITION_BITS 12u /* Record positions are fixed point: 524288 samples fit 32 bits. */
#define LEVELS 64u

static struct {
    double start, step; /* Samples to the first row and between rows. */
    uint32_t pixel;    /* Samples of one pixel, in fixed point. */
    uint32_t position; /* The next pixel's place in the record, in fixed point. */
    uint32_t x, row, rows, stretch;
    bool mean;         /* A pixel is wide enough to average four samples. */
    double row_time;
    uint32_t skipped;
    uint8_t line[WIDTH];
    uint8_t colour[LEVELS]; /* By the upper six bits of a code. */
} map;

/* Black, blue, cyan, green, yellow, red, white. */
#define C(r, g, b) OSC_RGB332(r, g, b)
static const uint8_t heat[32] = {
    C(0, 0, 0),      C(0, 0, 64),     C(0, 0, 128),    C(0, 0, 192),    C(0, 0, 255),    C(0, 32, 255),   C(0, 64, 255),
    C(0, 96, 255),   C(0, 128, 255),  C(0, 160, 255),  C(0, 192, 255),  C(0, 255, 255),  C(0, 255, 192),  C(0, 255, 128),
    C(0, 255, 64),   C(0, 255, 0),    C(64, 255, 0),   C(96, 255, 0),   C(128, 255, 0),  C(192, 255, 0),  C(224, 255, 0),
    C(255, 255, 0),  C(255, 192, 0),  C(255, 160, 0),  C(255, 128, 0),  C(255, 96, 0),   C(255, 64, 0),   C(255, 0, 0),
    C(255, 64, 64),  C(255, 128, 128), C(255, 192, 192), C(255, 255, 255)};

/* The colours of the levels from `low` to `high` volts; of the whole converter range without a scale. */
static void colours(const OscInput *in, double low, double high) {
    double first = 0, width = 256;
    if (in->volts_per_code > 0 && low < high) {
        first = (low - in->volts_offset) / in->volts_per_code;
        width = (high - low) / in->volts_per_code;
    }
    const double scale = 32 * 65536 / (width < 1 ? 1 : width);
    const double start = (2 - first) * scale; /* The middle of codes 0..3. */
    int32_t level = start > 1e8 ? 100000000 : start < -1e9 ? -1000000000 : (int32_t)start;
    const int32_t add = (int32_t)(4 * scale);
    for (unsigned i = 0; i < LEVELS; ++i, level += add) {
        const int32_t index = level >> 16;
        map.colour[i] = heat[index < 0 ? 0 : index > 31 ? 31 : index];
    }
}

/* False: this record cannot be drawn, the status says why. The first block is used up here. */
static bool begin(const OscInput *in) {
    uint32_t left = in->total - in->count;
    double slice = (in->params[0] * 1e-3 + in->params[1] * 1e-6) * in->sample_rate; /* Samples a row. */
    if (slice <= 0) {
        slice = left / HEIGHT;
        if (slice < MIN_STEP) slice = MIN_STEP;
    }
    if (slice < 16) return osc_status("Row time is too short for this sample rate"), false;
    if (slice > left) return osc_status("The record is shorter than one row"), false;
    map.start = in->count;
    if (osc_context()->params[5] >= 0.5 && in->trigger < in->total) {
        /* The trigger falls at a row boundary, even if it lies in a skipped slice. */
        const double phase = (in->trigger - map.start) / slice;
        map.start += (phase - __builtin_floor(phase)) * slice;
        left = in->total - (uint32_t)map.start;
        if (slice > left) return osc_status("No complete aligned row"), false;
    }
    const uint32_t every = slice >= MIN_STEP ? 1 : (uint32_t)((MIN_STEP - 1) / slice) + 1;
    map.skipped = every - 1;
    map.step = slice * every;
    map.row_time = slice / in->sample_rate;
    const double fit = (left - slice) / map.step + 1;
    map.rows = fit > HEIGHT ? HEIGHT : (uint32_t)fit;
    map.stretch = HEIGHT / map.rows;
    if (map.stretch > MAX_STRETCH) map.stretch = MAX_STRETCH;
    map.pixel = (uint32_t)(slice * ((1u << POSITION_BITS) / (double)WIDTH));
    map.mean = map.pixel >= 16u << POSITION_BITS;
    map.position = (uint32_t)(map.start * (1u << POSITION_BITS));
    map.x = map.row = 0;
    colours(in, in->params[2], in->params[3]);
    return true;
}

static uint32_t finish(void) {
    const double ms = map.row_time * 1e3;
    if (ms < 1) osc_readout("Row", ms * 1e3, 2, "us");
    else osc_readout("Row", ms, 3, "ms");
    osc_readout("Rows", map.row, 0, "");
    if (map.skipped) osc_status("Rows are close: some slices are skipped");
    else osc_status("Each row is the next slice");
    return OSC_DONE;
}

/* Draws from `at` on, a position inside the block, up to the end of the row or of the block. */
static uint32_t draw(const uint8_t *samples, uint32_t at, uint32_t end) {
    const uint32_t pixel = map.pixel;
    uint32_t x = map.x;
    if (map.mean) {
        const uint32_t quarter = pixel >> 2, last = end - 1;
        /* Four samples spread over the pixel. The ones past this block repeat its last one. */
        for (; x < WIDTH && at < end; ++x, at += pixel) {
            const uint32_t b = at + quarter, c = b + quarter, d = c + quarter;
            const uint32_t sum = samples[at >> POSITION_BITS] + samples[(b < end ? b : last) >> POSITION_BITS] +
                                 samples[(c < end ? c : last) >> POSITION_BITS] + samples[(d < end ? d : last) >> POSITION_BITS];
            map.line[x] = map.colour[sum >> 4];
        }
    } else {
        /* Four pixels at a time: their distances from the first one stay the same to within a sample. */
        const uint32_t second = pixel >> POSITION_BITS, third = 2 * pixel >> POSITION_BITS, fourth = 3 * pixel >> POSITION_BITS;
        for (const uint32_t four = 4 * pixel; x + 4 <= WIDTH && at + four < end; x += 4, at += four) {
            const uint8_t *const from = samples + (at >> POSITION_BITS);
            uint8_t *const out = map.line + x;
            out[0] = map.colour[from[0] >> 2];
            out[1] = map.colour[from[second] >> 2];
            out[2] = map.colour[from[third] >> 2];
            out[3] = map.colour[from[fourth] >> 2];
        }
        for (; x < WIDTH && at < end; ++x, at += pixel) map.line[x] = map.colour[samples[at >> POSITION_BITS] >> 2];
    }
    map.x = x;
    return at;
}

/* Seek to one sample per column. Stage the whole new line until the last step. An interrupted
 * job cannot move the ring, and a setting change on HOLD replaces the most recent row. */
static struct {
    uint8_t rows[HEIGHT][WIDTH];
    uint32_t used, next, sequence, channel, length, x, y;
    double rate, scale, offset, low, high;
    int32_t shift;
    bool aligned, replace;
} history;

static uint32_t record(const OscInput *in) {
    if (in->flags & OSC_INPUT_FIRST) {
        const bool align = osc_context()->params[5] >= 0.5;
        if (history.channel != in->channel || history.length != in->total || history.aligned != align ||
            history.rate != in->sample_rate || history.scale != in->volts_per_code ||
            history.offset != in->volts_offset || history.low != in->params[2] || history.high != in->params[3]) {
            history.used = history.next = 0;
            history.channel = in->channel;
            history.length = in->total;
            history.aligned = align;
            history.rate = in->sample_rate;
            history.scale = in->volts_per_code;
            history.offset = in->volts_offset;
            history.low = in->params[2];
            history.high = in->params[3];
        }
        history.shift = align && in->trigger < in->total ? (int32_t)in->trigger - (int32_t)(in->total / 2) : 0;
        history.x = history.y = 0;
        history.replace = history.used && history.sequence == in->sequence;
        colours(in, in->params[2], in->params[3]);
        return OSC_AGAIN;
    }
    if (history.x < WIDTH) {
        for (unsigned n = 0; n < 32 && history.x < WIDTH; ++n, ++history.x) {
            const uint32_t at = history.x * in->total / WIDTH + history.shift;
            if (at >= in->total) map.line[history.x] = 0;
            else if (at - in->offset >= in->count) {
                osc_request()->next_offset = at;
                return OSC_SEEK;
            } else map.line[history.x] = map.colour[in->samples[at - in->offset] >> 2];
        }
        return OSC_AGAIN;
    }
    const uint32_t target = (history.next + HEIGHT - history.replace) % HEIGHT;
    const uint32_t used = history.used + (!history.replace && history.used < HEIGHT);
    const uint32_t n = used - history.y < 8 ? used - history.y : 8;
    uint8_t *out = osc_rows(HEIGHT - used + history.y, n);
    for (unsigned i = 0; i < n; ++i, ++history.y, out += WIDTH) {
        const uint32_t age = used - history.y - 1;
        __builtin_memcpy(out, age ? history.rows[(target + HEIGHT - age) % HEIGHT] : map.line, WIDTH);
    }
    if (history.y < used) return OSC_AGAIN;
    __builtin_memcpy(history.rows[target], map.line, WIDTH);
    history.used = used;
    history.sequence = in->sequence;
    history.next = (target + 1) % HEIGHT;
    osc_readout("Records", used, 0, "");
    osc_readout("Dropped", osc_context()->dropped, 0, "");
    if (history.aligned && in->trigger >= in->total) osc_status("No trigger: showing from record start");
    else osc_status("Newest record at the bottom");
    return OSC_DONE;
}

OSC_STEP uint32_t map_step(uint32_t input_bytes) {
    (void)input_bytes;
    const OscInput *in = osc_input();
    if (osc_context()->params[4] >= 0.5) return record(in);
    if (in->flags & OSC_INPUT_FIRST) {
        history.used = history.next = 0;
        if (in->flags & OSC_INPUT_LAST) return osc_status("The record is too short"), OSC_DONE;
        return begin(in) ? OSC_MORE : OSC_DONE;
    }
    const uint32_t start = in->offset << POSITION_BITS, end = in->count << POSITION_BITS;
    /* A row may end and the next one begin in this block. */
    while (map.position - start < end) {
        map.position = start + draw(in->samples, map.position - start, end);
        if (map.x < WIDTH) break;
        uint8_t *out = osc_rows(map.row * map.stretch, map.stretch);
        for (unsigned i = 0; i < map.stretch; ++i, out += WIDTH) __builtin_memcpy(out, map.line, WIDTH);
        if (++map.row == map.rows) return finish();
        map.x = 0;
        map.position = (uint32_t)((map.start + map.row * map.step) * (1u << POSITION_BITS));
    }
    return in->flags & OSC_INPUT_LAST ? finish() : OSC_MORE;
}
