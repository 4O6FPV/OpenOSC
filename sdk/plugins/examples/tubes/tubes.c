/*
 * Nixie tubes for the DMM's digits: the lit wire with a soft glow, over the other wires of the tube.
 * The picture has the digits 0..4 above 5..9, 32 x 60 pixels each. A pixel is an intensity from 0 to 255: the
 * instrument draws the digits in the reading's own colour.
 */
#include "digits.h"
#include "osc_plugin.h"

#define COLUMNS 5u
#define WIDTH (OSC_CANVAS_WIDTH / COLUMNS)
#define HEIGHT (OSC_CANVAS_HEIGHT / 2)

/* The intensity by the unlit wires behind a pixel (0..3) and its level in the digit (0..15). */
static uint8_t shade[4][16];

static float brighter(float a, float b) { return a > b ? a : b; }

static void prepare(float glow_percent, float wires_percent) {
    for (int level = 0; level < 16; ++level) {
        const float glow = (level < 7 ? level : 7) * glow_percent / 7, core = level > 8 ? (level - 8) * (100.0f / 7) : 0;
        const float own = brighter(core, glow);
        for (int wire = 0; wire < 4; ++wire) shade[wire][level] = (uint8_t)(brighter(own, wire * wires_percent / 3) * 2.55f);
    }
}

/* The first step prepares, each of the others draws one row of the picture. */
OSC_STEP uint32_t tubes(uint32_t input_bytes) {
    (void)input_bytes;
    const OscInput *in = osc_input();
    if (in->flags & OSC_INPUT_FIRST) {
        prepare((float)in->params[0], (float)in->params[1]);
        return OSC_MORE;
    }
    const uint32_t row = in->step - 1, y = row % HEIGHT, first = row / HEIGHT * COLUMNS;
    uint8_t *out = osc_rows(row, 1), behind[WIDTH]; /* The unlit wires are the same in every digit. */
    for (uint32_t x = 0; x < WIDTH; ++x) behind[x] = (unlit[y][x / 16] >> (30 - x % 16 * 2) & 3) << 4;
    for (uint32_t digit = first; digit < first + COLUMNS; ++digit) {
        const uint16_t *four = lit[digit][y];
        for (const uint8_t *wire = behind; wire < behind + WIDTH; wire += 4, out += 4, ++four) {
            out[0] = shade[0][wire[0] | *four >> 12];
            out[1] = shade[0][wire[1] | (*four >> 8 & 15)];
            out[2] = shade[0][wire[2] | (*four >> 4 & 15)];
            out[3] = shade[0][wire[3] | (*four & 15)];
        }
    }
    return row + 1 < OSC_CANVAS_HEIGHT ? OSC_MORE : OSC_DONE;
}
