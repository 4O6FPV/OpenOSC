/* Display 160 windows spaced evenly across one capture. Brightness follows the
 * signal. A blue-to-red tint marks time within the record. F3 toggles the tint. */
#include "osc_plugin.h"

static uint32_t frames, row, peak;
static bool toggle;

OSC_STEP uint32_t raster_step(uint32_t input_bytes) {
    (void)input_bytes;
    const OscInput *in = osc_input();
    if (in->flags & OSC_INPUT_FIRST) {
        if (in->total < OSC_BLOCK_SAMPLES) {
            osc_status("Select at least 512 samples");
            return OSC_DONE;
        }
        if (osc_context()->flags & OSC_CONTEXT_KEY) toggle = !toggle;
        row = peak = 0;
    } else {
        const OscStreamResult *line = osc_filtered();
        if (line->maximum > peak) peak = line->maximum;
        if (++row == OSC_STREAM_HEIGHT) {
            osc_readout("Frames", ++frames, 0, "");
            osc_readout("Peak", peak, 0, "code");
            return OSC_DONE;
        }
    }
    /* Draw this window directly from the filtered codes. The final window ends
     * at the last sample. Four adjacent codes always fit, even on that row. */
    const unsigned stride = ((OSC_BLOCK_SAMPLES - 4) << 16) / (OSC_STREAM_WIDTH - 1);
    osc_resample(in->samples, OSC_STREAM_WIDTH, stride);
    if (osc_param(1) >= 0.5) {
        OscStream *s = osc_stream();
        s->taps = 4;
        for (unsigned i = 0; i < 4; ++i) s->weights[i] = 64;
    }
    const int tint = ((osc_param(0) >= 0.5) != toggle) ? 80 - (int)row : 0;
    osc_filtered_row(row, OSC_STREAM_CONSTANT + (128 + tint), OSC_STREAM_CONSTANT + (128 - tint));
    if (row + 1 == OSC_STREAM_HEIGHT) return OSC_AGAIN;
    return osc_seek((uint64_t)(row + 1) * (in->total - OSC_BLOCK_SAMPLES) / (OSC_STREAM_HEIGHT - 1));
}
