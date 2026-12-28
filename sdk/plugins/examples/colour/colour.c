/*
 * A colour picture from composite video (CVBS): PAL, NTSC and SECAM, with the rates and levels of the signal.
 *
 * Where cvbs.c reads the whole record once, this plugin goes to the samples it wants with osc_seek():
 *   LEVELS, FIRST   the lowest level is the sync tip; the first line sync is searched from there;
 *   TRACK           every second line sync, at the place the ones before predict, until a field sync comes;
 *   BACK, AHEAD     the first pulse of that field sync, and the next field sync if the record has it;
 *   TABLE, LOCK     the colour carrier as weights for the samples; the bursts of eight lines tell the system;
 *   ROW .. PAINT    for each row of the picture the sync and burst of its line, its samples, its pixels.
 * A sync that is not where it should be is replaced by the prediction, so noise and lost pulses do not tear the
 * picture. Without a colour burst the picture is grey.
 *
 * A step does as many of these phases as its samples and its instructions allow. A phase that needs other samples
 * returns osc_seek(), one that runs out of instructions returns OSC_AGAIN and goes on in the next step.
 */
#include "osc_math.h"
#include "osc_plugin.h"

#define WIDTH OSC_CANVAS_WIDTH
#define HEIGHT OSC_CANVAS_HEIGHT
#define CELLS (WIDTH / 2) /* Two pixels share a colour. */
#define MIN_RATE 6        /* MS/s */
#define MAX_RATE 36       /* A block still holds a sync, its burst and the margin around them. */
#define PAL_CARRIER 4.43361875
#define NTSC_CARRIER 3.579545
#define SECAM_BLUE 4.25   /* The resting carriers of the two kinds of SECAM lines, MHz. */
#define SECAM_RED 4.40625
#define SAMPLES_PER_CYCLE 2.4 /* Fewer cannot tell the carrier's phase. */
#define MARGIN_US 2.0     /* A pulse is searched this far on both sides of its place. */
#define BROAD_US 9.2      /* Low for longer than this: a field sync. */
#define LINE_BETWEEN_US 63.78 /* Lines are 64 us in 625 line systems and 63.56 us in 525 line ones. */
#define BURSTS 8          /* Windows over the burst, and lines that tell the system. */
#define MOST_LOOKS 2500   /* At pulses in a record: one that is no video ends here. A picture takes about 600. */
#define NO_POSITION 0xFFFFFFFFu

/*
 * Instructions a phase takes at most, or takes for one cell of a row. They are measured: osc-plugin.mjs scope prints the
 * longest step. ENTER_WORK is the way into a phase and out of it.
 */
enum {
    BUDGET = 3500, ENTER_WORK = 160, BEGIN_WORK = 700, WAVE_WORK = 190, LIMITS_WORK = 1500, PALETTE_WORK = 1400, LEVELS_WORK = 1600,
    LOOK_WORK = 300, LOOK_SAMPLE_WORK = 5, START_WORK = 1500, PLACE_WORK = 200, WINDOW_WORK = 1500, FAST_WINDOW_WORK = 2400,
    BURST_WORK = 1200, DECIDE_WORK = 2600,
    CELL_WORK = 136, GREY_CELL_WORK = 74, COLOUR_WORK = 78, SECAM_WORK = 186, PAINT_WORK = 72, FINISH_WORK = 1500
};
/* For what runs a few times in a picture: small code. The rest is compiled for speed. */
#define SELDOM __attribute__((noinline, minsize)) static

enum { NEXT = 100 }; /* A phase is done: go on with v.phase in this step. */
enum { LEVELS, FIRST, TRACK, BACK, AHEAD, START, PLACE, TABLE, LOCK, ROW, BURST, SAMPLES, COLOURS, PAINT, FINISH };
enum { GREY, PAL, NTSC, SECAM };
enum { WAIT, END, NONE, SHORT, LINE, BROAD, LOW }; /* What pulse_at() found. */

/* The sums of a window's samples times cosine and sine of the carrier, prepared for dot8(). */
typedef struct { uint64_t cos_even, cos_odd, sin_even, sin_odd; } Window;
typedef struct { int32_t u, v; } Colour;
typedef struct { double x, y; } Vector;

/* Kept from job to job. The windows are for the rate, carrier and place in `table`. */
static Window window[WIDTH], burst_window[BURSTS];
static uint8_t wave[256];         /* 16 + 15 cos: a weight has five bits. */
static uint8_t palette[15 * 16 * 32]; /* [V][U][Y] to RGB332. */
static uint8_t tint[2048], level[2048]; /* U or V to 0..14 and brightness to 0..31, both with their limits. */
static uint32_t prepared;         /* Entries of the four tables above, from 0 to PREPARED. */
static uint32_t chosen, presses;  /* The quality in the settings, and how often F3 was pressed since. */
static struct { double rate, carrier; uint32_t taps, active_from, built; bool is_525; } table;
#define WAVES 65
#define LIMITS (WAVES + 2048)
#define PREPARED (LIMITS + 15 * 15)
#define U_STEP 0.0623 /* Of white. The palette has 15 steps of U and V: seven to each side reach a bar of full colour. */
#define V_STEP 0.0879
#define TINT_ZERO 1024
#define LEVEL_ZERO 1000

/* Of the row under way. */
static uint64_t raw[CELLS + 2];   /* Sums of a cell: brightness in bits 0..15, cosine in 16..39, sine in 40..63. */
static uint16_t luma[WIDTH];
static Colour colour[CELLS];      /* The sixteenth part of a step of the palette. */

static struct {
    uint32_t phase, wanted;       /* `wanted`: the first sample a phase waits for, or NO_POSITION. */
    int32_t spare, look_work;     /* Instructions this step still has, and those of pulse_at(). */
    uint32_t quality;
    /* The settings of the record, in samples. */
    double rate;                  /* Samples a microsecond. */
    uint32_t margin, reach, broad, shortest, porch, porch_windows;
    uint32_t pitch, taps, active_from, burst_from, burst_step;
    /* Sync. Levels are sums of eight samples. */
    uint32_t low, high, threshold, levels_from, at;
    double blank, height;         /* Of the last line, and the mean height of the sync. */
    uint32_t edge, first_edge, missed, lines, steady; /* `steady`: line syncs within half a microsecond of their time. */
    double line, expected;
    uint32_t looks;               /* Of pulse_at(). */
    uint32_t seen, lost;          /* Line syncs of the picture found, and replaced by their prediction. */
    /* Field: `field` is its first sync pulse, 0 without one. Lines count from `origin`. */
    uint32_t field, half, tries, field_samples;
    bool is_525;
    double origin;
    /* Rows. The line `number` begins at `edge`; the next ones are predicted from there. */
    uint32_t row, pass, row_passes, cell, drawn, tinted_row, total;
    bool coloured, too_slow;
    int32_t number, reference;
    double blank_sum;
    /* Colour. Phases are in turns. */
    uint32_t system;
    double carrier, cycles;       /* MHz, and turns a sample: corrected by the bursts. */
    bool second_carrier, locked;
    uint32_t bursts, flip;        /* flip: what the line `lock_number` is, for lines of two kinds. */
    int32_t lock_number;
    Vector now, halves[2];        /* The last burst, and the turn between its halves in even and odd lines. */
    Vector burst[BURSTS];
    double strength, activity;    /* Of the bursts; `activity` of their windows one by one, for a carrier of any frequency. */
    double axis;                  /* The phase of the V axis at sample 0 of the record. */
    double cosine, sine;          /* Of the axis in the line under way. */
    double pole, held, filtered;  /* The SECAM filter. */
} v;

/* The conversion with its checks takes 30 bytes: here they are once. */
SELDOM uint32_t whole(double x) { return (uint32_t)x; }
static uint32_t samples_of(double us) { return whole(us * v.rate + 0.5); }
static double wrapped(double turns) { return turns - __builtin_rint(turns); }
/* A function of its own, because the compiler would copy osc_sin() to every place that calls it. */
SELDOM double sine(double turns) { return osc_sin(6.283185307179586 * wrapped(turns)); }
static double cosine(double turns) { return sine(turns + 0.25); }

/* A setting of whole numbers. */
static uint32_t choice(unsigned index) { return whole(osc_param(index)); }

/* A direction, and the sum of the turns from one direction to another. */
SELDOM void add_turn(Vector *sum, const Vector *from, const Vector *to) {
    sum->x += to->x * from->x + to->y * from->y;
    sum->y += to->y * from->x - to->x * from->y;
}

/* Eight samples added up: four and four in 16-bit lanes, and those in the highest lane of a product. */
#define EVEN 0x00FF00FF00FF00FFull
#define ONES 0x0001000100010001ull
static inline uint32_t sum8(const uint8_t *p) {
    uint64_t w;
    __builtin_memcpy(&w, p, 8);
    return (uint32_t)((((w & EVEN) + ((w >> 8) & EVEN)) * ONES) >> 48);
}

/* The angle of x + jy in turns, to 0.0006. */
static double angle(double y, double x) {
    const double wide = __builtin_fabs(x), tall = __builtin_fabs(y);
    if (wide + tall == 0) return 0;
    const double slope = tall > wide ? wide / tall : tall / wide;
    double turns = slope * (0.125 + 0.0434 * (1 - slope));
    if (tall > wide) turns = 0.25 - turns;
    if (x < 0) turns = 0.5 - turns;
    return y < 0 ? -turns : turns;
}

/* Whether this step still has the instructions. If not, the phase returns OSC_AGAIN and is called again. */
static bool enough(int32_t work) {
    if (v.spare < work + ENTER_WORK) return false;
    v.spare -= work + ENTER_WORK;
    return true;
}
/* The same, and whether this block has the samples. If not, the phase returns wait_for(). */
static bool ready(const OscInput *in, uint32_t from, uint32_t count, int32_t work) {
    const bool here = from >= in->offset && from + count <= in->offset + in->count;
    v.wanted = here ? NO_POSITION : from;
    return here && enough(work);
}
static uint32_t wait_for(void) { return v.wanted == NO_POSITION ? OSC_AGAIN : osc_seek(v.wanted); }

/* ---- Tables --------------------------------------------------------------------------------------- */

/* An index of `level` for a brightness in steps of 0..7, with 14 bits behind the point. */
static uint32_t fixed(double x) { return (uint32_t)((LEVEL_ZERO + 4 * x) * 16384); }

/* Once after the plugin is enabled. */
SELDOM uint32_t prepare(void) {
    /* A quarter turn, and the three others from it. */
    for (; prepared < WAVES; ++prepared) {
        if (!enough(WAVE_WORK)) return OSC_AGAIN;
        const uint32_t i = prepared;
        const int32_t up = (int32_t)__builtin_rint(15 * sine(i / 256.0));
        wave[64 - i] = wave[(192 + i) & 255] = (uint8_t)(16 + up);
        wave[64 + i] = wave[192 - i] = (uint8_t)(16 - up);
    }
    for (; prepared < LIMITS; prepared += 32) {
        if (!enough(LIMITS_WORK)) return OSC_AGAIN;
        for (uint32_t i = prepared - WAVES, end = i + 32; i < end; ++i) {
            const int32_t step = ((int32_t)i - TINT_ZERO + 120) >> 4, bright = (int32_t)i - LEVEL_ZERO;
            tint[i] = (uint8_t)(step < 0 ? 0 : step > 14 ? 14 : step);
            level[i] = (uint8_t)(bright < 0 ? 0 : bright > 31 ? 31 : bright);
        }
    }
    /* One pair of U and V in all 32 brightnesses. */
    while (prepared < PREPARED) {
        if (!enough(PALETTE_WORK)) return OSC_AGAIN;
        const uint32_t pair = prepared++ - LIMITS, red = pair / 15, blue = pair % 15;
        const double y = 7.0 / 31, x = (double)red - 7, z = (double)blue - 7; /* In steps of the three-bit colours. */
        const uint32_t one = (uint32_t)(y * 65536);
        uint32_t r = fixed(0.7015 * x + 0.5), g = fixed(-0.1722 * z - 0.3575 * x + 0.5), b = fixed(0.8861 * z + 0.5);
        uint8_t *out = palette + (red << 9 | blue << 5);
        /* A quarter of a step is one step of brightness, so its table also keeps these three within their limits. */
        for (uint8_t *const end = out + 32; out != end; ++out, r += one, g += one, b += one)
            *out = (uint8_t)((level[r >> 14] & 28) << 3 | (level[g >> 14] & 28) | level[b >> 14] >> 3);
    }
    return NEXT;
}

/*
 * How many samples make the brightness of a pixel: about as many as it is wide, and close to whole cycles of the
 * carrier, whose sum is zero. That keeps the colour out of the brightness without another filter.
 */
SELDOM uint32_t best_taps(void) {
    const double half_turns = v.carrier / v.rate / 2, one = __builtin_fabs(sine(half_turns));
    uint32_t best = 2;
    double least = 1e9;
    for (uint32_t taps = 2; taps <= 8; ++taps) {
        const double wide = __builtin_fabs(taps - v.pitch / 2.0);
        const double left = __builtin_fabs(sine(half_turns * taps)) / (taps * one) + 0.02 * wide;
        if (wide <= 4 && left < least) least = left, best = taps;
    }
    return best;
}

/* Takes the mean out of a window's weights: a steady level then adds up to nothing. */
static void balance(int32_t *weight, uint32_t taps, int32_t excess) {
    while (excess) {
        const int32_t mean = excess / (int32_t)taps, share = mean ? mean : excess > 0 ? 1 : -1;
        for (int32_t *w = weight; w != weight + taps && excess; ++w) {
            const int32_t wanted = *w - share, next = wanted < 0 ? 0 : wanted > 31 ? 31 : wanted;
            excess += next - *w;
            *w = next;
        }
    }
}

/* The weights of a window that begins `from` samples after the edge of the line sync, where the phase is zero. */
SELDOM void build_window(Window *w, uint32_t from) {
    int32_t across[8], up[8], across_sum = 0, up_sum = 0;
    const double turns = from * v.cycles;
    uint32_t phase = (uint32_t)((turns - __builtin_floor(turns)) * 4294967295.0);
    const uint32_t step = (uint32_t)(v.cycles * 4294967296.0), taps = v.taps;
    for (uint32_t i = 0; i < taps; ++i, phase += step) {
        across_sum += across[i] = wave[(phase + 0x800000) >> 24];
        up_sum += up[i] = wave[(phase + 0xC0800000) >> 24];
    }
    balance(across, taps, across_sum - 16 * (int32_t)taps);
    balance(up, taps, up_sum - 16 * (int32_t)taps);
    uint64_t c[2] = {0, 0}, s[2] = {0, 0};
    for (uint32_t i = 0; i < taps; ++i) {
        const uint32_t byte = i + 8 - taps, shift = 16 * (3 - byte / 2);
        c[byte & 1] |= (uint64_t)(uint32_t)across[i] << shift;
        s[byte & 1] |= (uint64_t)(uint32_t)up[i] << shift;
    }
    w->cos_even = c[0], w->cos_odd = c[1], w->sin_even = s[0], w->sin_odd = s[1];
}

SELDOM uint32_t build_table(void) {
    if (table.rate != v.rate || table.carrier != v.carrier || table.taps != v.taps || table.active_from != v.active_from) {
        table.rate = v.rate;
        table.carrier = v.carrier;
        table.taps = v.taps;
        table.active_from = v.active_from;
        table.is_525 = v.is_525;
        table.built = 0;
    }
    for (; table.built < BURSTS + WIDTH; ++table.built) {
        if (!enough(v.rate > 26 ? FAST_WINDOW_WORK : WINDOW_WORK)) return OSC_AGAIN;
        const uint32_t i = table.built;
        if (i < BURSTS) build_window(burst_window + i, v.burst_from + i * v.burst_step);
        else build_window(window + i - BURSTS, v.active_from + (i - BURSTS) / 2 * v.pitch + (i & 1) * (v.pitch / 2));
    }
    v.phase = LOCK;
    return NEXT;
}

/* ---- Sync ------------------------------------------------------------------------------------------ */

static void restart_levels(uint32_t at) {
    v.phase = LEVELS;
    v.at = v.levels_from = at;
    v.low = 0xFFFF;
    v.high = 0;
}

/* The lowest and the highest level of two lines. */
static uint32_t learn_levels(const OscInput *in) {
    if (v.at + 8 > in->total) return v.phase = FINISH, NEXT;
    if (!ready(in, v.at, 8, LEVELS_WORK)) return wait_for();
    const uint32_t end = in->offset + in->count;
    uint32_t low = v.low, high = v.high, at = v.at;
    for (; at + 8 <= end; at += 16) {
        const uint32_t sum = sum8(in->samples + (at - in->offset));
        low = sum < low ? sum : low;
        high = sum > high ? sum : high;
    }
    v.low = low;
    v.high = high;
    v.at = at;
    if (at - v.levels_from < samples_of(2.3 * 64)) return NEXT;
    if (high - low < 64) return restart_levels(at), NEXT; /* No signal yet. */
    /* Sync is 30 % of a white line and all of a black one: this lies inside it either way. */
    v.threshold = low + (high - low) / 5;
    v.expected = v.levels_from + v.margin;
    v.missed = 0;
    v.phase = FIRST;
    return NEXT;
}

/* The pulse that begins within the margin around `position`; v.edge is its falling edge. */
static int pulse_at(const OscInput *in, double position) {
    const uint32_t from = position > v.margin ? whole(position - v.margin) : 0;
    if (from + v.reach > in->total || v.looks == MOST_LOOKS) return END;
    if (!ready(in, from, v.reach, v.look_work)) return WAIT;
    ++v.looks;
    const uint8_t *const samples = in->samples + (from - in->offset);
    const uint32_t threshold = v.threshold, last = 2 * v.margin;
    uint32_t i = 0;
    while (i < v.broad && sum8(samples + i) < threshold) i += 8; /* The end of a pulse from before. */
    if (i >= v.broad) return LOW;
    for (;;) {
        while (i <= last && sum8(samples + i) >= threshold) i += 4;
        if (i > last) return NONE;
        uint32_t edge = i + 7;
        while (edge > i - 4 && edge && samples[edge] < threshold / 8) --edge;
        ++edge;
        const uint32_t end = edge + v.broad;
        for (i += 8; i < end && sum8(samples + i) < threshold;) i += 8;
        if (i >= end) return v.edge = from + edge, BROAD;
        const uint32_t width = i + 4 - edge;
        if (width < v.shortest) continue; /* Noise. */
        v.edge = from + edge;
        if (width < v.shortest * 3) return SHORT; /* An equalising pulse. */
        /* A line sync: its levels, and the threshold in their middle. */
        const uint32_t tip = sum8(samples + edge + width / 2 - 4);
        uint32_t blank = 0;
        for (uint32_t k = 0; k < v.porch_windows; ++k) blank += sum8(samples + edge + v.porch + 8 * k);
        const double level_now = (double)blank / v.porch_windows, height = level_now - tip;
        if (height < 24) return NONE;
        v.blank = level_now;
        v.height += (height - v.height) * (v.height > 0 ? 0.1 : 1);
        v.threshold = whole(tip + level_now) / 2;
        return LINE;
    }
}

SELDOM uint32_t find_first(const OscInput *in) {
    const int found = pulse_at(in, v.expected);
    if (found == WAIT) return wait_for();
    if (found == END) return v.phase = FINISH, NEXT;
    if (found == LINE) {
        v.first_edge = v.edge;
        v.line = LINE_BETWEEN_US * v.rate;
        v.expected = v.edge + 2 * v.line;
        v.lines = 2;
        v.missed = 0;
        v.phase = TRACK;
    } else if (++v.missed > 200) {
        restart_levels(v.edge > v.levels_from ? whole(v.expected) : v.at);
    } else {
        v.expected += 2 * v.margin - 8; /* A pulse at the edge of one window lies inside the next. */
    }
    return NEXT;
}

/* Every second line: a field sync is at least two and a half lines long. */
SELDOM uint32_t track(const OscInput *in) {
    const int found = pulse_at(in, v.expected);
    if (found == WAIT) return wait_for();
    if (found == END) { /* No field sync: the lines from the first one on. */
        v.is_525 = v.line < LINE_BETWEEN_US * v.rate;
        v.origin = v.first_edge;
        v.phase = START;
        return NEXT;
    }
    if (found == BROAD || found == LOW) {
        v.field = found == BROAD ? v.edge : whole(v.expected);
        v.expected = v.field - v.line / 2;
        v.tries = 0;
        v.phase = BACK;
        return NEXT;
    }
    if (found == NONE) {
        if (++v.missed > 8) return restart_levels(whole(v.expected)), NEXT; /* The level has moved, or the signal has gone. */
        v.expected += 2 * v.line;
    } else {
        v.missed = 0;
        v.steady += __builtin_fabs(v.edge - v.expected) < 0.5 * v.rate;
        v.line = (double)(v.edge - v.first_edge) / v.lines;
        v.expected = v.edge + 2 * v.line;
    }
    v.lines += 2;
    return NEXT;
}

/* Half a line back at a time to the first pulse of the field sync. */
SELDOM uint32_t go_back(const OscInput *in) {
    const int found = pulse_at(in, v.expected);
    if (found == WAIT) return wait_for();
    if ((found == BROAD || found == LOW) && ++v.tries < 12) {
        if (found == BROAD) v.field = v.edge;
        v.expected = (found == BROAD ? v.edge : v.expected) - v.line / 2;
        return NEXT;
    }
    /* The second field of a picture begins in the middle of a line. */
    const double lines = (v.field - v.first_edge) / v.line, part = lines - __builtin_floor(lines);
    v.half = part > 0.25 && part < 0.75;
    v.is_525 = v.line < LINE_BETWEEN_US * v.rate;
    v.origin = v.field + v.half * v.line / 2;
    v.tries = 0;
    v.phase = AHEAD;
    return NEXT;
}

/* The next field sync: 312.5 or 262.5 lines on in an interlaced signal, whole lines in a progressive one. */
SELDOM uint32_t look_ahead(const OscInput *in) {
    const int found = pulse_at(in, v.field + ((v.is_525 ? 262.5 : 312.5) + (v.tries - 3.0) / 2) * v.line);
    if (found == WAIT) return wait_for();
    if (found == BROAD) v.field_samples = v.edge - v.field;
    else if (found != END && ++v.tries < 9) return NEXT;
    v.phase = START;
    return NEXT;
}

/* ---- Colour ---------------------------------------------------------------------------------------- */

/* The same with a weight of up to 31 for each sample. */
static inline uint32_t dot8(uint64_t even, uint64_t odd, uint64_t even_weights, uint64_t odd_weights) {
    return (uint32_t)((even * even_weights + odd * odd_weights) >> 48);
}
static inline uint64_t load_taps(const uint8_t *p, uint32_t shift) {
    uint64_t w;
    __builtin_memcpy(&w, p, 8);
    return w << shift; /* The samples past the window fall out. */
}

/* The burst after v.edge, in this block: its phase, and how the phase changes from the first half to the second. */
SELDOM void read_burst(const OscInput *in) {
    const uint8_t *p = in->samples + (v.edge + v.burst_from - in->offset);
    const uint32_t shift = 64 - 8 * v.taps;
    int32_t sums[2][2] = {{0, 0}, {0, 0}}, power = 0;
    for (uint32_t i = 0; i < BURSTS; ++i, p += v.burst_step) {
        const uint64_t w = load_taps(p, shift), even = w & EVEN, odd = (w >> 8) & EVEN;
        const int32_t steady = 16 * (int32_t)dot8(even, odd, ONES, ONES);
        int32_t *const sum = sums[i >= BURSTS / 2];
        const int32_t x = (int32_t)dot8(even, odd, burst_window[i].cos_even, burst_window[i].cos_odd) - steady;
        const int32_t y = (int32_t)dot8(even, odd, burst_window[i].sin_even, burst_window[i].sin_odd) - steady;
        sum[0] += x;
        sum[1] += y;
        power += x * x + y * y;
    }
    v.activity += power;
    const Vector before = {sums[0][0], -sums[0][1]}, after = {sums[1][0], -sums[1][1]};
    v.now = (Vector){before.x + after.x, before.y + after.y};
    add_turn(&v.halves[v.bursts & 1], &before, &after);
}

/* The place of a line of the picture, from the last one that was found. */
static double line_place(int32_t number) { return v.edge + (number - v.reference) * v.line; }

static uint32_t use_grey(void) {
    v.system = GREY;
    v.locked = true;
    v.phase = ROW;
    return NEXT;
}

/* Eight lines are read: which system is it, how far is the carrier off, and where is the V axis? */
SELDOM uint32_t decide_system(void) {
    if (!enough(DECIDE_WORK)) return OSC_AGAIN;
    double power = 0;
    Vector sum = {0, 0}, second = {0, 0}, step[2] = {{0, 0}, {0, 0}};
    for (const Vector *b = v.burst; b != v.burst + BURSTS; ++b) {
        power += b->x * b->x + b->y * b->y;
        sum.x += b->x;
        sum.y += b->y;
        const uint32_t line = (uint32_t)(b - v.burst);
        if (line + 1 < BURSTS) add_turn(&step[line & 1], b, b + 1);
        if (line + 2 < BURSTS) add_turn(&second, b, b + 2); /* Only the error of the carrier is left. */
    }
    /* From a line to the next: no change in NTSC, a quarter turn to and fro in PAL. */
    const double same_x = step[0].x + step[1].x, same_y = step[0].y + step[1].y, swing = step[0].y - step[1].y;
    const uint32_t wanted = choice(1);
    const double mean = __builtin_sqrt(power / BURSTS);
    /* A burst swings half as far as the sync is high. A quarter of that is still taken for one. */
    const double least = 0.125 * v.height / 8 * 15 * v.taps / 2; /* In one window. */
    const bool present = mean > least * BURSTS, any = v.activity > least * least * BURSTS * BURSTS;
    const double apart = 4.0 * v.burst_step / v.rate; /* The halves of a burst, in microseconds. */
    const double even = angle(v.halves[0].y, v.halves[0].x) / apart, odd = angle(v.halves[1].y, v.halves[1].x) / apart;
    const bool two_carriers = __builtin_fabs(even - odd) > 0.6 * (SECAM_RED - SECAM_BLUE) && even + odd < 0;
    v.strength = mean;
    if (present && (wanted == SECAM || (!wanted && !v.is_525 && two_carriers))) {
        v.system = SECAM;
        v.flip = even > odd; /* The even lines have the higher carrier: red. */
    } else {
        const bool steady = second.x * second.x + second.y * second.y > 0.25 * power * power * 9 / 16;
        if (!present || !steady) {
            if (wanted || v.second_carrier || !any) return use_grey();
            v.second_carrier = true; /* PAL colour in 525 lines or NTSC colour in 625: some consoles and players. */
            v.carrier = v.carrier == PAL_CARRIER ? NTSC_CARRIER : PAL_CARRIER;
            if (v.rate < SAMPLES_PER_CYCLE * v.carrier) return use_grey();
            v.cycles = v.carrier / v.rate;
            v.taps = best_taps();
            v.locked = false;
            v.bursts = 0;
            v.phase = TABLE;
            return NEXT;
        }
        const double error = angle(second.y, second.x) / 2 / v.line;
        const double middle = line_place(v.lock_number) + (BURSTS - 1) / 2.0 * v.line;
        const bool swings = __builtin_fabs(swing) > __builtin_sqrt(same_x * same_x + same_y * same_y);
        v.system = wanted ? wanted : swings ? PAL : NTSC;
        v.flip = swing < 0;
        v.axis = angle(sum.y, sum.x) - 0.25 - error * middle;
        v.cycles += error;
    }
    v.second_carrier = true; /* The search is over, also for the field before. */
    v.locked = true;
    v.phase = ROW;
    return NEXT;
}

/* The bursts of eight lines from the row's own on. */
SELDOM uint32_t lock_colour(const OscInput *in) {
    if (v.bursts == BURSTS) return decide_system();
    if (v.bursts == 0) {
        v.lock_number = v.number;
        while (line_place(v.lock_number + BURSTS + 1) > v.total) --v.lock_number;
        __builtin_memset(v.halves, 0, sizeof v.halves);
        v.activity = 0;
        if (line_place(v.lock_number) < 0) return use_grey(); /* The record is shorter than that. */
    }
    const int32_t number = v.lock_number + (int32_t)v.bursts;
    const double place = line_place(number);
    const int found = pulse_at(in, place);
    if (found == WAIT) return wait_for();
    if (found == END) return use_grey();
    if (found != LINE) v.edge = whole(place);
    v.reference = number;
    v.phase = BURST;
    return NEXT;
}

/* Keeps a burst as it would be with the phase counted from sample 0 of the record. */
SELDOM void keep_burst(void) {
    const double back = v.edge * v.cycles, c = cosine(back), s = sine(back), x = v.now.x, y = v.now.y;
    v.burst[v.bursts++] = (Vector){x * c + y * s, y * c - x * s};
}

/* Which of two kinds a line is: the sign of V in PAL, the carrier in SECAM. */
static uint32_t kind_of(int32_t number) { return ((uint32_t)(number - v.lock_number) & 1) ^ v.flip; }

/* The phase of this line's colours: the burst corrects the prediction, a weak one is left out. */
SELDOM void line_colour(void) {
    const bool pal = v.system == PAL, inverted = pal && kind_of(v.number);
    double axis = v.axis + v.edge * v.cycles;
    if (v.now.x * v.now.x + v.now.y * v.now.y > 0.2 * v.strength * v.strength) {
        const double expected = axis + (!pal ? 0.25 : inverted ? 0.375 : 0.125);
        const double error = wrapped(angle(v.now.y, v.now.x) - expected) / 2;
        v.axis += error;
        axis += error;
    }
    axis += osc_param(5) / 360;
    v.cosine = cosine(axis);
    v.sine = sine(axis);
}

/* The burst of the line that ROW or LOCK has just found: its samples are in the same block. */
static uint32_t take_burst(const OscInput *in) {
    if (!enough(BURST_WORK)) return OSC_AGAIN;
    read_burst(in);
    if (v.locked) line_colour();
    else keep_burst();
    v.phase = v.locked ? SAMPLES : LOCK;
    return NEXT;
}

/* The next cells of a PAL or NTSC line: each mixed with its neighbours, turned to the axis and added to the row. */
static void mix_colours(uint32_t count) {
    /* The burst has the length of 0.2143 of white. A sixteenth of a palette step in 16 bits behind the point; a very weak
     * burst gives paler colours, so that the products below stay within 32 bits. */
    const double wanted = 65536 * 16 * 0.2143 / U_STEP * osc_param(4) / 100 / v.strength / v.row_passes, most = 32000.0 / v.taps;
    const double scale = wanted < most ? wanted : most;
    const double lean = scale * U_STEP / V_STEP * (v.system == PAL && kind_of(v.number) ? -1 : 1);
    const int32_t ui = (int32_t)(v.sine * scale), uq = (int32_t)(v.cosine * scale), vi = (int32_t)(v.cosine * lean), vq = (int32_t)(v.sine * lean);
    const int32_t keep = v.pass ? -1 : 0;
    const uint64_t *r = raw + v.cell;
    Colour *out = colour + v.cell;
    for (const Colour *const end = out + count; out != end; ++out, ++r) {
        const uint64_t sum = r[0] + 2 * r[1] + r[2];
        const int32_t steady = 16 * (int32_t)(sum & 0xFFFF);
        const int32_t i = (int32_t)(sum >> 16 & 0xFFFFFF) - steady, q = (int32_t)(sum >> 40) - steady;
        out->u = (out->u & keep) + ((i * ui + q * uq) >> 16);
        out->v = (out->v & keep) + ((i * vi - q * vq) >> 16);
    }
}

/* The next cells of a SECAM line: how fast the carrier turns from cell to cell is U in one line and V in the next. */
static void follow_carrier(uint32_t count) {
    const bool red = kind_of(v.number);
    const double megahertz = v.rate / v.pitch; /* Of one turn a cell. */
    const double scale = (red ? -1.6468 / V_STEP : 1.4243 / U_STEP) * 16 * osc_param(4) / 100;
    const double rest = (red ? SECAM_RED : SECAM_BLUE) - v.carrier;
    /* De-emphasis: a pole at 85 kHz and a zero at three times that. */
    const double pole = v.pole, zero = pole * pole * pole, share = (1 - pole) / (1 - zero);
    double held = v.held, filtered = v.filtered;
    const uint64_t *r = raw + v.cell;
    for (Colour *out = colour + v.cell, *const end = out + count; out != end; ++out, ++r) {
        const int32_t steady = 16 * (int32_t)(r[1] & 0xFFFF), after = 16 * (int32_t)(r[2] & 0xFFFF);
        const double i = (int32_t)(r[1] >> 16 & 0xFFFFFF) - steady, q = (int32_t)(r[1] >> 40) - steady;
        const double ni = (int32_t)(r[2] >> 16 & 0xFFFFFF) - after, nq = (int32_t)(r[2] >> 40) - after;
        const double level_now = angle(ni * q - nq * i, i * ni + q * nq) * megahertz - rest;
        filtered = pole * filtered + share * (level_now - zero * held);
        held = level_now;
        const double value = filtered * scale;
        const int32_t steps = (int32_t)(value < -TINT_ZERO + 1 ? -TINT_ZERO + 1 : value > TINT_ZERO - 1 ? TINT_ZERO - 1 : value);
        if (red) out->v = steps;
        else out->u = steps;
    }
    v.held = held;
    v.filtered = filtered;
    if (v.cell + count == CELLS) colour[CELLS - 1] = colour[CELLS - 2]; /* Nothing comes after the last cell. */
}

/* ---- The picture ---------------------------------------------------------------------------------- */

/* The line of the next row: after the field sync, or in the field before it. A row the record does not have is left out. */
SELDOM uint32_t next_row(void) {
    if (!enough(PLACE_WORK)) return OSC_AGAIN;
    if (v.row == HEIGHT) return v.phase = FINISH, NEXT;
    const uint32_t first = !v.field ? 0 : v.is_525 ? 18 : 23, field = (v.is_525 ? 262 : 312) + v.half;
    const double step = (v.is_525 ? 240.0 : 287.0) / HEIGHT, room = 66.5 * v.rate + v.line + v.margin;
    int32_t number = (int32_t)(first + v.row * step);
    if (v.field && line_place(number) + room > v.total) number -= (int32_t)field;
    const double place = line_place(number);
    if (place < 0 || place + room > v.total) return ++v.row, NEXT;
    const int32_t distance = number - v.reference;
    v.number = number;
    v.pass = 0;
    v.blank_sum = 0;
    /* Over a longer way the phase of the carrier is not certain any more. */
    if (v.locked && v.system != GREY && (distance > 8 || distance < 0)) v.locked = false, v.bursts = 0;
    v.phase = v.locked ? ROW : TABLE;
    return NEXT;
}

SELDOM uint32_t start_picture(void) {
    if (!enough(START_WORK)) return OSC_AGAIN;
    if (v.lines > 16 && v.steady < v.lines / 4) return v.phase = FINISH, NEXT; /* Noise has pulses too, at any time. */
    v.edge = whole(v.origin);
    v.reference = 0;
    v.row = 0;
    v.tinted_row = NO_POSITION;
    const uint32_t wanted = choice(1);
    v.carrier = (wanted ? wanted == NTSC : v.is_525) ? NTSC_CARRIER : PAL_CARRIER;
    /* Begin with the carrier of the picture before: that saves its table where it is the unusual one. */
    if (!wanted && table.rate == v.rate && table.is_525 == v.is_525) v.carrier = table.carrier;
    v.cycles = v.carrier / v.rate;
    v.taps = best_taps();
    v.too_slow = v.rate < SAMPLES_PER_CYCLE * v.carrier;
    if (!v.quality || v.too_slow) v.locked = true; /* Grey. */
    v.phase = PLACE;
    return NEXT;
}

/* The sync of the row's line, or its place if the pulse is lost, and the burst. */
static uint32_t find_line(const OscInput *in) {
    const double place = line_place(v.number);
    const int found = pulse_at(in, place);
    if (found == WAIT) return wait_for();
    if (found == LINE) ++v.seen;
    else ++v.lost, v.edge = whole(place);
    v.reference = v.number;
    if (!v.pass) {
        /* Fast colour is that of every second row. */
        v.coloured = v.system != GREY && (v.quality == 2 || !(v.row & 1) || v.tinted_row != v.row - 1);
        v.row_passes = v.coloured && (v.quality == 2 || v.system == SECAM) ? 2 : 1;
        if (v.coloured) v.tinted_row = v.row;
    }
    v.blank_sum += v.blank;
    v.cell = 0;
    v.held = v.filtered = 0;
    v.phase = v.coloured && v.system != SECAM ? BURST : SAMPLES;
    return NEXT;
}

/* The next cells of the line: the brightness of two pixels, added to that of a line before, and the sums with the carrier. */
static inline void sample_cells(const uint8_t *from, uint32_t count) {
    const uint32_t shift = 64 - 8 * v.taps, pitch = v.pitch, half = pitch / 2, keep = v.pass ? 0xFFFF : 0;
    const bool coloured = v.coloured;
    const Window *w = window + 2 * v.cell;
    uint64_t *r = raw + 1 + v.cell;
    uint16_t *y = luma + 2 * v.cell;
    for (const uint16_t *const end = y + 2 * count; y != end; y += 2, from += pitch) {
        const uint64_t a = load_taps(from, shift), even = a & EVEN, odd = (a >> 8) & EVEN;
        const uint64_t b = load_taps(from + half, shift), even2 = b & EVEN, odd2 = (b >> 8) & EVEN;
        const uint32_t sum = dot8(even, odd, ONES, ONES), sum2 = dot8(even2, odd2, ONES, ONES);
        y[0] = (uint16_t)((y[0] & keep) + sum);
        y[1] = (uint16_t)((y[1] & keep) + sum2);
        if (!coloured) continue;
        const uint64_t i = dot8(even, odd, w[0].cos_even, w[0].cos_odd) + dot8(even2, odd2, w[1].cos_even, w[1].cos_odd);
        const uint64_t q = dot8(even, odd, w[0].sin_even, w[0].sin_odd) + dot8(even2, odd2, w[1].sin_even, w[1].sin_odd);
        *r++ = (sum + sum2) | i << 16 | q << 40;
        w += 2;
    }
}

static uint32_t take_samples(const OscInput *in) {
    const uint32_t first = v.edge + v.active_from + v.cell * v.pitch, need = v.pitch / 2 + 8;
    const int32_t work = v.coloured ? CELL_WORK : GREY_CELL_WORK;
    if (!ready(in, first, need, work)) return wait_for();
    const uint32_t here = (in->offset + in->count - first - need) / v.pitch + 1, time = 1 + (uint32_t)(v.spare / work);
    uint32_t count = here < time ? here : time;
    if (count > CELLS - v.cell) count = CELLS - v.cell;
    v.spare -= (int32_t)(count - 1) * work;
    sample_cells(in->samples + (first - in->offset), count);
    v.cell += count;
    if (v.cell < CELLS) return NEXT;
    raw[0] = raw[1];
    raw[CELLS + 1] = raw[CELLS];
    v.cell = 0;
    v.phase = v.coloured ? COLOURS : PAINT;
    return NEXT;
}

/* How many cells there are instructions for; 0: go on in the next step. */
static uint32_t cells_in_time(int32_t work) {
    if (!enough(work)) return 0;
    const uint32_t time = 1 + (uint32_t)(v.spare / work), left = CELLS - v.cell, count = time < left ? time : left;
    v.spare -= (int32_t)(count - 1) * work;
    return count;
}

static uint32_t find_colours(void) {
    const uint32_t count = cells_in_time(v.system == SECAM ? SECAM_WORK : COLOUR_WORK);
    if (!count) return OSC_AGAIN;
    if (v.system == SECAM) follow_carrier(count);
    else mix_colours(count);
    v.cell += count;
    if (v.cell < CELLS) return NEXT;
    v.cell = 0;
    v.phase = PAINT;
    if (++v.pass < v.row_passes) {
        ++v.number;
        v.phase = ROW;
    }
    return NEXT;
}

/* Brightness and colour to pixels. A pattern of two by two pixels gives the steps between the few colours. */
static uint32_t paint(void) {
    if (osc_output()->row_count) return OSC_AGAIN; /* A step hands over one row. */
    const uint32_t count = cells_in_time(PAINT_WORK);
    if (!count) return OSC_AGAIN;
    /* White is 0.7 V over blanking where the sync is 0.3 V; in 525 lines 100 and 40 IRE, and black lies above blanking. */
    const double setup = v.is_525 ? osc_param(6) : 0, taps = v.taps / 8.0, height = v.height * taps * v.row_passes;
    const double white = v.is_525 ? (100 - setup) / 40 : 0.7 / 0.3, most = 900 * 65536.0 / (255 * v.taps * v.row_passes);
    const double wanted = 31 * 65536 * osc_param(3) / 100 / (height * white), scale = wanted < most ? wanted : most;
    const double start = (LEVEL_ZERO + 0.5 + 0.31 * osc_param(2)) * 65536 - scale * (v.blank_sum * taps + height * setup / 40);
    const int32_t gain = (int32_t)scale, lower = v.row & 1;
    const int32_t left = (int32_t)(start + (lower ? 1.66 : -1.66) * 65536), right = (int32_t)(start + (lower ? -0.55 : 0.55) * 65536);
    uint8_t *out = osc_output()->rows[0] + 2 * v.cell;
    const uint16_t *y = luma + 2 * v.cell;
    const int32_t keep = v.system == GREY ? 0 : -1; /* The colours of a picture before are still there. */
    for (const Colour *c = colour + v.cell, *const end = c + count; c != end; ++c, y += 2, out += 2) {
        const uint32_t red = tint[((c->v & keep) + TINT_ZERO) & 2047], blue = tint[((c->u & keep) + TINT_ZERO) & 2047];
        const uint8_t *const shades = palette + (red << 9 | blue << 5);
        out[0] = shades[level[(uint32_t)(y[0] * gain + left) >> 16]];
        out[1] = shades[level[(uint32_t)(y[1] * gain + right) >> 16]];
    }
    v.cell += count;
    if (v.cell < CELLS) return NEXT;
    osc_rows(v.row, 1);
    ++v.drawn;
    ++v.row;
    v.phase = PLACE;
    return NEXT;
}

/* ---- The result ----------------------------------------------------------------------------------- */

SELDOM uint32_t finish(const OscInput *in) {
    if (!enough(FINISH_WORK)) return OSC_AGAIN;
    const uint32_t action = choice(9);
    const bool picture = v.drawn > 0, sound = picture && v.field && v.lost * 10 <= v.seen;
    if (action == 1) osc_act(OSC_ACTION_LOG);
    if (action == 2 && !sound) osc_act(OSC_ACTION_LOG | OSC_ACTION_HOLD);
    if (!picture) return osc_status("No video sync found"), OSC_DONE;

    const double codes = in->volts_per_code > 0 ? in->volts_per_code * 1000 : OSC_NAN; /* In millivolts. */
    const bool colours = v.system != GREY;
    switch (choice(8)) {
        case 0:
            osc_readout("H", v.rate * 1e3 / v.line, 3, "kHz");
            osc_readout("V", v.field_samples ? v.rate * 1e6 / v.field_samples : OSC_NAN, 2, "Hz");
            break;
        case 1: /* The burst from peak to peak. */
            osc_readout("Sync", v.height / 8 * codes, 0, "mV");
            osc_readout("Burst", colours ? v.strength * 4 / (15.0 * BURSTS * v.taps) * codes : OSC_NAN, 0, "mV");
            break;
        default:
            osc_readout("Carrier", colours && v.system != SECAM ? v.cycles * v.rate : OSC_NAN, 5, "MHz");
            osc_readout("Lost syncs", v.lost, 0, "");
    }
    OscLine line = osc_line();
    osc_add(&line, v.system == PAL ? "PAL " : v.system == NTSC ? "NTSC " : v.system == SECAM ? "SECAM " : "");
    osc_add_number(&line, v.is_525 ? 525 : 625);
    osc_add(&line, " lines");
    if (v.field_samples) {
        const double lines = v.field_samples / v.line, part = lines - __builtin_floor(lines);
        osc_add(&line, part > 0.25 && part < 0.75 ? " interlaced" : " progressive");
    }
    osc_add(&line, !v.field ? ", no field sync" : v.drawn < HEIGHT ? ", part of a field" : "");
    if (!colours && v.quality) osc_add(&line, !v.too_slow ? ", no colour burst" : v.is_525 ? ", grey below 9 MS/s" : ", grey below 11 MS/s");
    return OSC_DONE;
}

SELDOM uint32_t begin(const OscInput *in) {
    if (in->sample_rate < MIN_RATE * 1e6 || in->sample_rate > MAX_RATE * 1e6)
        return osc_status("Set the sample rate to 6..36 MS/s"), OSC_DONE;
    __builtin_memset(&v, 0, sizeof v);
    if (chosen != choice(0)) chosen = choice(0), presses = 0;
    if (osc_context()->flags & OSC_CONTEXT_KEY) ++presses; /* F3 goes through grey, fast and high quality. */
    v.quality = (chosen + presses) % 3;
    v.total = in->total;
    v.rate = in->sample_rate * 1e-6;
    v.margin = samples_of(MARGIN_US);
    v.broad = samples_of(BROAD_US);
    v.shortest = samples_of(1.15); /* An equalising pulse has 2.35 us and a line sync 4.7. */
    v.reach = 2 * v.margin + v.broad + 24;
    v.look_work = LOOK_WORK + LOOK_SAMPLE_WORK * (int32_t)v.reach;
    v.porch = samples_of(5.7);
    v.porch_windows = samples_of(1.6) / 8;
    if (!v.porch_windows) v.porch_windows = 1;
    v.pitch = samples_of(52.0 / CELLS);
    /* The middle of the visible part lies 36.4 us after the sync. */
    v.active_from = samples_of(36.4 + osc_param(7)) - CELLS / 2 * v.pitch;
    v.burst_from = samples_of(5.7);
    v.burst_step = (samples_of(2.0) - 5) / (BURSTS - 1);
    v.pole = osc_exp(-6.283185307179586 * 0.085 * v.pitch / v.rate);
    restart_levels(0);
    return NEXT;
}

OSC_STEP uint32_t colour_step(uint32_t input_bytes) {
    (void)input_bytes;
    const OscInput *in = osc_input();
    if (in->flags & OSC_INPUT_FIRST && begin(in) == OSC_DONE) return OSC_DONE;
    v.spare = in->flags & OSC_INPUT_FIRST ? BUDGET - BEGIN_WORK : BUDGET;
    uint32_t answer = prepared < PREPARED ? prepare() : NEXT;
    while (answer == NEXT) {
        switch (v.phase) {
            case LEVELS: answer = learn_levels(in); break;
            case FIRST: answer = find_first(in); break;
            case TRACK: answer = track(in); break;
            case BACK: answer = go_back(in); break;
            case AHEAD: answer = look_ahead(in); break;
            case START: answer = start_picture(); break;
            case PLACE: answer = next_row(); break;
            case TABLE: answer = build_table(); break;
            case LOCK: answer = lock_colour(in); break;
            case ROW: answer = find_line(in); break;
            case BURST: answer = take_burst(in); break;
            case SAMPLES: answer = take_samples(in); break;
            case COLOURS: answer = find_colours(); break;
            case PAINT: answer = paint(); break;
            default: answer = finish(in);
        }
    }
    return answer;
}
