/*
 * A grey picture and the line and field rates of a composite video signal (CVBS): 625 lines at 50 Hz, as
 * PAL and SECAM use, or 525 lines at 60 Hz, as NTSC does. The signal's own sync is found in the record,
 * the trigger does not matter.
 *
 * The record passes once, 512 samples and at most 4096 instructions a step, so the work is a pipeline:
 *   levels   the first lines give the lowest level, the sync tip, and a first threshold;
 *   sync     sums of eight samples, one in every sixteen, are compared with the threshold: that passes over
 *            noise and the colour carrier. A pulse's width tells a line sync from an equalising pulse and
 *            from the field sync. After a line sync the rest of the line is skipped;
 *   capture  the picture part of a line that a row needs is copied into one of two buffers;
 *   convert  the other buffer becomes a row of the picture, in every step as much of it as there is time for.
 * Rows from before the first field sync are kept until it tells where in the picture they belong.
 *
 * Positions are indexes of the record.
 */
#include "osc_plugin.h"

#define WIDTH OSC_CANVAS_WIDTH
#define HEIGHT OSC_CANVAS_HEIGHT
#define MIN_RATE 6u /* MS/s */
#define MAX_RATE 30u
#define FOUR_TAP_RATE 10e6 /* From here a pixel is the mean of four samples, which also hides the colour carrier. */
#define ACTIVE_US 52u      /* The visible part of a line... */
#define ACTIVE_FROM_US 10.4 /* ...from the falling edge of its sync. */
#define NOMINAL_LINE_US 63.78
#define GUARD 16           /* Codes the levels may drift from line to line, on both sides of the table. */
#define SHADES (256 + 2 * GUARD)
#define WINDOW 8u          /* Samples the search adds up... */
#define WINDOW_STEP 16u    /* ...at every sixteenth one: at MIN_RATE a line sync has 28. */
#define BEFORE 32u         /* Samples kept of the block before, for what lies between two blocks. */
#define NONE 0xFFFFFFFFu

/*
 * A step has 4096 instructions. What must be done in it, the search and the copy, comes first and takes its share off
 * v.spare; the pixels, the early rows and the table of greys get the rest. The shares are measured: osc-plugin.mjs scope
 * prints the count of the longest step. BUDGET leaves some hundred instructions for another compiler.
 */
enum {
    BUDGET = 3280, /* Without what every step does. */
    WINDOW_WORK = 37, EDGE_WORK = 190, LINE_WORK = 560, FIELD_WORK = 220, COPY_WORK = 190, /* And 3/4 a sample. */
    PIXELS_WORK = 30, FOUR_PIXELS_WORK = 52, FOUR_MEANS_WORK = 106, ROW_WORK = 285,
    EARLY_WORK = 220, EARLY_ROW_WORK = 135, SHADES_WORK = 100, SHADE_WORK = 34
};

/* What the sync search is in: a high level, a pulse, or a low level whose beginning it has not seen. */
enum { LEVELS, HIGH, PULSE, UNKNOWN };
/*
 * The rows: none until the line rate is known; EARLY ones, whose place in the picture only the first field sync
 * will tell; the PICTURE from the top; every row has its line. So 22 ms of signal fill the picture anywhere
 * in a field: its upper part comes from after the field sync, the lower part from before it.
 */
enum { WAIT, EARLY, PICTURE, FULL };
#define EARLY_ROWS 136u    /* More than a field has. */
#define EARLY_ROW 0x1000u  /* Added to the number of an early row in the pipeline. */

static struct {
    /* Of the record. */
    double rate;       /* Samples a microsecond. */
    uint32_t active, active_from, porch;
    uint32_t pixel;    /* Samples a pixel, Q12. */
    bool average;
    int32_t spare;     /* Instructions this step still has. */
    /* Sync. */
    uint32_t mode, at, pulse, levels_until, last_pulse; /* `at` is the next window, a multiple of WINDOW. */
    uint32_t lowest, highest, threshold; /* These and the levels below are eight times the code. */
    int32_t tip, blank, line_tip;
    uint32_t porch_at;            /* Where the blanking level of the last line is still to be read. */
    uint32_t last_line, lines;    /* The last line sync, and the line periods summed below. */
    double line_sum;
    uint32_t broad, broad_before; /* The first field sync pulse of a run; how many the run has. */
    /* Field. `field` is the last field sync, 0: none yet. */
    uint32_t field, half, stage, field_samples, interlaced, standard_lines;
    double line_step;             /* Picture lines a row. */
    uint32_t top_line;            /* The first picture line, from the first field sync pulse. */
    /* Rows: `row` is the next one, for line `next_line`. Lines are counted from `origin`, `first_line` is row 0. */
    uint32_t origin, origin_half, first_line, row, next_line, rows_done;
    uint32_t early_taken, early_count, early_shown;
    int32_t early_shift;          /* From the number of an early row to its place. */
    /* Pipeline: buffer `write` is filled for write_row, the other one is converted. */
    uint32_t clamp_now;           /* Where the levels of the last line lie in the table of greys. */
    uint32_t write, write_row, from, filled;
    uint32_t converting, clamp, x, position;
    uint32_t shades;              /* The next entry of the table to write, from 1; 0: not yet. */
    bool finished;
} v;
static uint8_t buffers[2][ACTIVE_US * MAX_RATE + 8];
static uint8_t row_pixels[WIDTH];
static uint8_t early_pixels[EARLY_ROWS][WIDTH], early_row[EARLY_ROWS];
static uint8_t shade[2][SHADES]; /* A code to a grey, the two tables half a grey step apart. */
static uint8_t joint[BEFORE + WINDOW_STEP]; /* The end of the block before and the beginning of this one. */

static double line_samples(void) { return v.lines ? v.line_sum / v.lines : NOMINAL_LINE_US * v.rate; }

/* Eight samples added up. */
static uint32_t sum8(const uint8_t *p) {
    uint64_t w;
    __builtin_memcpy(&w, p, 8);
    w = (w & 0x00FF00FF00FF00FFull) + ((w >> 8) & 0x00FF00FF00FF00FFull);
    return (uint32_t)((w * 0x0001000100010001ull) >> 48);
}

static uint32_t begin(const OscInput *in) {
    if (in->sample_rate < MIN_RATE * 1e6 || in->sample_rate > MAX_RATE * 1e6)
        return osc_status("Set the sample rate to 6..30 MS/s"), OSC_DONE;
    __builtin_memset(&v, 0, sizeof v);
    v.rate = in->sample_rate * 1e-6;
    v.active = (uint32_t)(ACTIVE_US * v.rate);
    v.active_from = (uint32_t)(ACTIVE_FROM_US * v.rate);
    v.porch = (uint32_t)(5.7 * v.rate); /* Over the colour burst, whose mean is the blanking level. */
    v.pixel = v.active * 4096 / WIDTH;
    v.average = in->sample_rate >= FOUR_TAP_RATE;
    v.lowest = NONE;
    v.levels_until = (uint32_t)(2.3 * NOMINAL_LINE_US * v.rate);
    v.last_line = v.broad = v.porch_at = v.converting = v.write_row = NONE;
    return OSC_MORE;
}

/* The lowest and the highest level of two lines: the sync tip lies at the bottom. */
static void learn_levels(const uint8_t *samples, uint32_t offset, uint32_t count) {
    uint32_t low = v.lowest, high = v.highest, i = v.at - offset;
    v.spare = 0; /* There are no rows yet. */
    for (; i + WINDOW <= count; i += WINDOW_STEP) {
        const uint32_t sum = sum8(samples + i);
        low = sum < low ? sum : low;
        high = sum > high ? sum : high;
    }
    v.at = offset + i;
    v.lowest = low;
    v.highest = high;
    if (v.at < v.levels_until) return;
    v.levels_until = v.at + (uint32_t)(2.3 * NOMINAL_LINE_US * v.rate);
    v.lowest = NONE;
    v.highest = 0;
    if (high - low < 8 * WINDOW) return; /* No signal yet: look at the next two lines. */
    /* Sync is 30 % of a white line and all of a black one: this lies inside it either way. */
    v.threshold = low + (high - low) / 5;
    v.tip = v.blank = 0;
    v.last_pulse = v.at;
    v.mode = UNKNOWN;
}

/* The level at a position of this block or of the end of the one before. */
static int32_t level_at(const OscInput *in, uint32_t position) {
    if (position >= in->offset) return (int32_t)sum8(in->samples + (position - in->offset));
    const uint32_t back = in->offset - position;
    return (int32_t)sum8(joint + BEFORE - (back < BEFORE ? back : BEFORE));
}

/* The sync tip of a line whose sync ended in this block or just before it. */
static void read_tip(const OscInput *in, uint32_t pulse, uint32_t width) {
    v.line_tip = level_at(in, pulse + width / 2 - WINDOW / 2);
    v.porch_at = pulse + v.porch;
}

/* Its blanking level, once a block holds it: the threshold stays in the middle of the sync. */
static void read_porch(const OscInput *in) {
    if (v.porch_at == NONE || v.porch_at + WINDOW > in->offset + in->count) return;
    const int32_t tip = v.line_tip, blank = level_at(in, v.porch_at);
    v.porch_at = NONE;
    if (blank - tip < 24) return;
    if (!v.blank) { /* The table of greys belongs to these levels. */
        v.tip = tip;
        v.blank = blank;
        v.shades = 1;
    }
    v.threshold = (uint32_t)(tip + blank) / 2;
    const int32_t drift = (v.blank - blank) / 8;
    v.clamp_now = (uint32_t)(GUARD + (drift < -GUARD ? -GUARD : drift > GUARD ? GUARD : drift));
}

/* The system follows from the line rate, 15625 or 15734 Hz, once a few lines are measured. */
static void set_system(const OscInput *in) {
    const uint32_t wanted = (uint32_t)in->params[0];
    const bool is_525 = wanted ? wanted == 2 : line_samples() < 63.78 * v.rate;
    v.standard_lines = is_525 ? 525 : 625;
    v.top_line = is_525 ? 18 : 23;
    v.line_step = (is_525 ? 240.0 : 287.0) / HEIGHT;
}

static void start_rows(uint32_t stage, uint32_t origin, uint32_t half, uint32_t first_line) {
    v.stage = stage;
    v.origin = origin;
    v.origin_half = half;
    v.first_line = v.next_line = first_line;
    v.row = v.rows_done = 0;
}

/* The line that begins at `pulse` is the next row. A row whose own line was lost is left out. */
static void take_line(uint32_t pulse, uint32_t number) {
    uint32_t row = v.row;
    double next = v.first_line + (row + 1) * v.line_step;
    while (next <= number) next += v.line_step, ++row;
    v.row = row + 1;
    v.next_line = (uint32_t)next;
    if (v.stage == EARLY) {
        if (v.early_taken == EARLY_ROWS) return;
        early_row[v.early_taken] = (uint8_t)row;
        v.write_row = EARLY_ROW + v.early_taken++;
    } else {
        if (v.row >= HEIGHT) v.stage = FULL;
        if (row >= HEIGHT) return;
        v.write_row = row;
    }
    v.from = pulse + v.active_from;
    v.filled = 0;
}

/* A line sync at `pulse` of the record. */
static void line_sync(const OscInput *in, uint32_t pulse) {
    const double line = line_samples();
    v.spare -= LINE_WORK;
    if (v.last_line != NONE) {
        const double distance = pulse - v.last_line, count = __builtin_rint(distance / line);
        if (count >= 1 && count <= 3 && __builtin_fabs(distance - count * line) < line * 0.02) {
            v.line_sum += distance;
            v.lines += (uint32_t)count;
        }
    }
    v.last_line = pulse;
    v.mode = UNKNOWN;
    v.at = pulse + (uint32_t)(line - 2 * v.rate); /* Before the next line's sync. */
    if (v.stage == FULL) return;
    if (v.stage == WAIT) {
        if (v.lines < 10) return;
        set_system(in);
        if (v.field) start_rows(PICTURE, v.field, v.half, v.top_line);
        else start_rows(EARLY, pulse, 0, 0);
    }
    if (v.shades <= SHADES) return; /* The table of greys is not ready. */
    /* The second field of a picture begins in the middle of a line. */
    const uint32_t number = (uint32_t)((pulse - v.origin) / line + (v.origin_half ? 0 : 0.5));
    if (number >= v.next_line && v.write_row == NONE) take_line(pulse, number);
    /* Up to two lines between the rows need no look at all. */
    if (v.next_line > number + 1 && v.stage != FULL) v.at += (uint32_t)((v.next_line > number + 2 ? 2 : 1) * line);
}

/* The field sync that began at `pulse`. */
static void field_sync(const OscInput *in, uint32_t pulse) {
    const double line = line_samples();
    v.spare -= FIELD_WORK;
    double from_line = (pulse - v.last_line) / line;
    from_line -= __builtin_floor(from_line);
    const uint32_t half = from_line > 0.25 && from_line < 0.75;
    if (v.field && pulse - v.field > 200 * line && pulse - v.field < 340 * line) {
        v.field_samples = pulse - v.field;
        v.interlaced = half != v.half;
        if (v.stage == FULL) return;
    }
    v.field = pulse;
    v.half = half;
    if (v.stage == WAIT) return;
    set_system(in);
    if (v.stage == EARLY) /* Where the first early row lies in the field that has just ended. */
        v.early_shift = (int32_t)__builtin_rint((v.standard_lines / 2.0 - (pulse - v.origin) / line - v.top_line) / v.line_step);
    start_rows(PICTURE, pulse, half, v.top_line);
}

static void pulse_ended(const OscInput *in, uint32_t pulse, uint32_t width) {
    const double us = width / v.rate;
    if (us < 1.2) return; /* Noise. */
    if (us >= 3.4 && us < 9) {
        v.broad_before = 0;
        read_tip(in, pulse, width);
        read_porch(in);
        v.last_pulse = pulse;
        line_sync(in, pulse);
    } else if (us >= 15 && us < 700) {
        /* The first pulse of the record may be a field sync cut in two: something must come before it. */
        v.last_pulse = pulse;
        if (++v.broad_before == 1) v.broad = pulse;
        /* Two broad pulses, or one as long as three lines from a source without serrations. */
        if ((v.broad_before == 2 || us > 100) && v.broad != NONE) {
            if (v.last_line != NONE) field_sync(in, v.broad);
            v.broad = NONE;
        }
    } else {
        v.broad_before = 0;
    }
}

/* Where the level crossed the threshold on its way to the window at `i` of the block. */
static uint32_t edge_before(const uint8_t *samples, uint32_t i, bool low) {
    const uint8_t *const from = i < WINDOW_STEP ? joint + BEFORE - WINDOW_STEP + i : samples + i - WINDOW_STEP;
    /* The last sample on the other side of the threshold, looked for from the middle of the window back. Eight
     * samples at a time: every second one is a 16-bit lane, whose bit 8 tells that it reaches the threshold. */
    const uint64_t lanes = 0x0001000100010001ull, reached = lanes << 8;
    const uint32_t threshold = v.threshold / WINDOW;
    const uint64_t add = lanes * (256 - threshold), other = low ? 0 : reached;
    for (uint32_t at = WINDOW_STEP + WINDOW / 2 - 8; at < WINDOW_STEP; at -= 8) {
        uint64_t w;
        __builtin_memcpy(&w, from + at, 8);
        w = (((w & lanes * 255) + add) ^ other) & reached;
        if (!w) continue;
        const uint32_t next = at + (uint32_t)(63 - __builtin_clzll(w)) / 8;
        return i + next + ((from[next] < threshold) != low) - WINDOW_STEP;
    }
    return i + WINDOW / 2 - WINDOW_STEP;
}

/* Follows the pulses through this block. */
static void search_sync(const OscInput *in) {
    const uint8_t *const samples = in->samples;
    const uint32_t offset = in->offset, count = in->count;
    while (v.at + WINDOW <= offset + count) {
        const uint32_t threshold = v.threshold;
        const bool low = v.mode == HIGH; /* What it looks for. */
        const uint32_t first = v.at - offset;
        uint32_t i = first;
        if (low) while (i + WINDOW <= count && sum8(samples + i) >= threshold) i += WINDOW_STEP;
        else while (i + WINDOW <= count && sum8(samples + i) < threshold) i += WINDOW_STEP;
        v.at = offset + i;
        v.spare -= EDGE_WORK + (int32_t)((i - first) / WINDOW_STEP * WINDOW_WORK);
        if (i + WINDOW > count) return;
        v.at += WINDOW_STEP;
        const uint32_t before = v.mode;
        v.mode = low ? PULSE : HIGH;
        if (before == UNKNOWN) continue;
        const uint32_t edge = offset + edge_before(samples, i, low);
        if (low) v.pulse = edge;
        else pulse_ended(in, v.pulse, edge - v.pulse);
        v.at &= ~(WINDOW - 1);
    }
}

/* Copies this block's part of the line a row waits for. */
static void capture(const OscInput *in) {
    if (v.write_row == NONE) return;
    const uint32_t end = in->offset + in->count, wanted = v.from + v.filled;
    if (wanted >= end) return;
    uint32_t size = end - wanted;
    if (size > v.active + 8 - v.filled) size = v.active + 8 - v.filled;
    /* `wanted` lies in this block: a line is asked for before its picture part begins. */
    __builtin_memcpy(buffers[v.write] + v.filled, in->samples + (wanted - in->offset), size);
    v.filled += size;
    v.spare -= COPY_WORK + (int32_t)size * 3 / 4;
}

/* Hands a full buffer over to the conversion. False: there is none. */
static bool turn_buffers(void) {
    if (v.write_row == NONE || v.filled < v.active + 8) return false;
    v.converting = v.write_row;
    v.clamp = v.clamp_now;
    v.write_row = NONE;
    v.write ^= 1;
    v.x = v.position = 0;
    return true;
}

/* The mean of the four samples at `p`. */
static inline uint32_t mean4(const uint8_t *p) {
    uint32_t w;
    __builtin_memcpy(&w, p, 4);
    return (((w & 0x00FF00FF) + ((w >> 8) & 0x00FF00FF)) * 0x00010001) >> 18;
}

/* The next `count` pixels of the row, a multiple of four. The two tables alternate from pixel to pixel and from row
 * to row. */
static void convert_pixels(uint32_t count) {
    const uint8_t *const line = buffers[v.write ^ 1];
    const uint8_t *const even = shade[v.converting & 1] + v.clamp, *const odd = shade[~v.converting & 1] + v.clamp;
    uint8_t *out = row_pixels + v.x;
    const uint8_t *const end = out + count;
    /* Four pixels at a time: their distances from the first one stay the same to within a sample. */
    const uint32_t pixel = v.pixel, four = 4 * pixel;
    const uint32_t second = pixel >> 12, third = 2 * pixel >> 12, fourth = 3 * pixel >> 12;
    uint32_t position = v.position;
    if (v.average) {
        for (; out != end; out += 4, position += four) {
            const uint8_t *const from = line + (position >> 12);
            out[0] = even[mean4(from)];
            out[1] = odd[mean4(from + second)];
            out[2] = even[mean4(from + third)];
            out[3] = odd[mean4(from + fourth)];
        }
    } else {
        for (; out != end; out += 4, position += four) {
            const uint8_t *const from = line + (position >> 12);
            out[0] = even[from[0]];
            out[1] = odd[from[second]];
            out[2] = even[from[third]];
            out[3] = odd[from[fourth]];
        }
    }
    v.x += count;
    v.position = position;
}

/* Converts as many pixels as there is time for. A step puts out one row at the most. */
static void convert(void) {
    const int32_t four_work = v.average ? FOUR_MEANS_WORK : FOUR_PIXELS_WORK;
    bool put_out = false;
    while (v.converting != NONE || turn_buffers()) {
        const int32_t left = (int32_t)(WIDTH - v.x), time = (v.spare - PIXELS_WORK) / four_work * 4;
        int32_t count = time < left ? time : left;
        const int32_t work = PIXELS_WORK + count / 4 * four_work;
        if (count == left && (put_out || v.spare - work < ROW_WORK)) count -= 4;
        if (count <= 0) return;
        v.spare -= work;
        convert_pixels((uint32_t)count);
        if (v.x < WIDTH) return;
        v.spare -= ROW_WORK;
        if (v.converting >= EARLY_ROW) {
            __builtin_memcpy(early_pixels[v.early_count++], row_pixels, WIDTH);
        } else {
            __builtin_memcpy(osc_rows(v.converting, 1), row_pixels, WIDTH);
            v.rows_done = v.converting + 1;
        }
        v.converting = NONE;
        put_out = true;
    }
}

/* Early rows that follow each other, where the picture has none of its own yet. */
static void show_early_rows(void) {
    const int32_t time = (v.spare - EARLY_WORK) / EARLY_ROW_WORK;
    if (v.stage != PICTURE || osc_output()->row_count || time <= 0) return;
    const uint32_t most = time < (int32_t)OSC_OUTPUT_ROWS ? (uint32_t)time : OSC_OUTPUT_ROWS;
    const uint32_t count = v.early_count;
    uint32_t first = v.early_shown;
    while (first < count && early_row[first] + v.early_shift < (int32_t)v.rows_done) ++first;
    v.early_shown = first;
    if (first == count) return;
    const uint32_t row = (uint32_t)(early_row[first] + v.early_shift);
    uint32_t rows = 1;
    while (rows < most && first + rows < count && early_row[first + rows] == early_row[first] + rows) ++rows;
    v.early_shown += rows;
    v.spare -= EARLY_WORK + (int32_t)rows * EARLY_ROW_WORK;
    if (row + rows > HEIGHT) rows = row < HEIGHT ? HEIGHT - row : 0; /* Lines below the picture. */
    if (rows) __builtin_memcpy(osc_rows(row, rows), early_pixels[first], rows * WIDTH);
}

/* A part of the table from codes to greys. White is 0.7 V over blanking where the sync is 0.3 V. */
static void build_shades(const OscInput *in) {
    /* Eight greys of RGB332, each twice: neighbours give 15 steps in the two tables together. */
    static const uint8_t greys[17] = {0x00, 0x24, 0x24, 0x49, 0x49, 0x6D, 0x6D, 0x92, 0x92, 0xB6, 0xB6, 0xDB, 0xDB, 0xFF, 0xFF, 0xFF, 0xFF};
    const int32_t time = (v.spare - SHADES_WORK) / SHADE_WORK;
    if (!v.shades || v.shades > SHADES || time <= 0) return;
    const uint32_t first = v.shades - 1, end = first + (uint32_t)time < SHADES ? first + (uint32_t)time : SHADES;
    const double white = (v.blank - v.tip) * (0.7 / 0.3) / 8, gain = 65536 * 15 * (in->params[2] / 100) / white;
    const double start = ((double)first - GUARD - v.blank / 8.0) * gain + 65536 * 15 * (in->params[1] / 100);
    const int32_t add = (int32_t)gain;
    int32_t level = (int32_t)start;
    for (uint32_t i = first; i < end; ++i, level += add) {
        const int32_t step = level < 0 ? 0 : level >> 16;
        const uint8_t *const grey = greys + (step > 15 ? 15 : step);
        shade[0][i] = grey[0];
        shade[1][i] = grey[1];
    }
    v.shades = end + 1;
}

static uint32_t finish(void) {
    if (!v.lines) return osc_status("No video sync found"), OSC_DONE;
    osc_readout("H", v.rate * 1e3 / line_samples(), 3, "kHz");
    osc_readout("V", v.field_samples ? v.rate * 1e6 / v.field_samples : OSC_NAN, 2, "Hz");
    const bool is_525 = v.standard_lines == 525;
    const bool full = v.stage == FULL || (v.early_shown && v.early_shown == v.early_count && early_row[0] + v.early_shift <= (int32_t)v.rows_done);
    if (!v.field) osc_status("No field sync: the record needs 22 ms");
    else if (!full) osc_status("Part of a field: the record needs 22 ms");
    else if (!v.field_samples && is_525) osc_status("525 lines (NTSC timing)");
    else if (!v.field_samples) osc_status("625 lines (PAL timing)");
    else if (is_525 && v.interlaced) osc_status("525 lines, interlaced (NTSC timing)");
    else if (is_525) osc_status("525 lines, progressive (NTSC timing)");
    else if (v.interlaced) osc_status("625 lines, interlaced (PAL timing)");
    else osc_status("625 lines, progressive (PAL timing)");
    return OSC_DONE;
}

OSC_STEP uint32_t cvbs_step(uint32_t input_bytes) {
    (void)input_bytes;
    const OscInput *in = osc_input();
    if (in->flags & OSC_INPUT_FIRST && begin(in) == OSC_DONE) return OSC_DONE;
    if (v.finished) return finish();
    const uint32_t end = in->offset + in->count;
    /* No line sync and no field sync for longer than the equalising pulses: the level has moved, or the
     * signal has gone. */
    if (v.mode != LEVELS && end > v.last_pulse && end - v.last_pulse > (uint32_t)(12 * NOMINAL_LINE_US * v.rate)) {
        v.mode = LEVELS;
        v.at = in->offset;
        v.levels_until = v.at + (uint32_t)(2.3 * NOMINAL_LINE_US * v.rate);
    }
    v.spare = BUDGET;
    __builtin_memcpy(joint + BEFORE, in->samples, WINDOW_STEP);
    read_porch(in);
    capture(in);
    if (v.converting == NONE) turn_buffers();
    if (v.mode == LEVELS) learn_levels(in->samples, in->offset, in->count);
    else search_sync(in);
    if (in->flags & OSC_INPUT_LAST) return finish();
    capture(in);
    convert();
    show_early_rows();
    build_shades(in);
    v.finished = v.stage == FULL && v.write_row == NONE && v.converting == NONE && v.field_samples;
    __builtin_memcpy(joint, in->samples + in->count - BEFORE, BEFORE);
    return OSC_MORE;
}
