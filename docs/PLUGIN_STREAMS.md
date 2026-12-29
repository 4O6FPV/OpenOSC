# Foreground Scope streams

Use ABI 0.4 when a Scope plugin needs a full-colour picture or bulk filtering.
It runs on STM32 and GD32H737 builds of OpenOSC with stream support. Firmware
through v0.24.8 supports earlier plugin versions only. Build the plugin with
the SDK that matches the firmware.

The [signal raster](../sdk/plugins/examples/raster) draws 160 windows from one
record. Brightness comes from the input and the optional tint marks the row's
position in time. F3 toggles the tint. The example illustrates the data path.
A composite video decoder still needs to find sync and recover colour.

```sh
node sdk/plugins/osc-plugin.mjs scope sdk/plugins/examples/raster sine --png raster.png
node sdk/plugins/osc-plugin.mjs build sdk/plugins/examples/raster
```

Follow the [plugin guide](PLUGINS.md) to install the resulting file. Enable
the plugin, choose **Capture** if needed and open **View**. F2 switches between
a pixel-for-pixel picture and a wider picture with the same aspect ratio.
MENU returns to the card.

## Capture and resource ownership

**Current** keeps the instrument's settings. Declaring `video` adds the usual
video presets and one extra choice that names a CPU clock. The user selects
the preset on the card. An uploaded file cannot select a clock itself.

| Target | Record budget | Temporary CPU profile | Maximum sample rate of that profile |
| --- | ---: | ---: | ---: |
| STM32H7B0 | 512K | 360 MHz | 90 MS/s |
| GD32H737 | 256K | 560 MHz | 140 MS/s |

The clocked preset selects the chosen channel alone, voltage ×1, 500 mV/div,
2 ms/div, Auto trigger and interleave off. A faster profile already in use
stays in effect. Read `osc_input()->sample_rate` for the actual rate and
`total` for the available sample count. The capture plan depends on the board
and available memory.

> [!WARNING]
> 360 MHz exceeds the STM32's rated clock. The instrument uses its run-mode
> guard for this change. STM32 USB disconnects and reconnects when switching
> clock profiles. Finish transfers first. Use **Current** to avoid changing
> the clock.

The settings apply while the picture is open. Leaving it releases the
temporary settings. A busy instrument retries restoration. Explicit changes
made during the session take precedence. HOLD keeps the frozen record until
RUN even when the settings for the next acquisition have already changed.

When only one record fits in memory, a computer that sends SCPI `RUN`
has up to two seconds to read the first capture. The stream can display
that capture immediately, then waits for the computer to read it or for
the reservation to expire. The front-panel HOLD key resumes capture
without creating this reservation.

The stream borrows the Scope history and the normal plugin canvas for one
96,000-byte RGB565 image. Opening and closing the picture clears trace history,
including density, eye and waterfall history. Normal trace projection and
background decoding yield to the picture. The firmware can repaint the same
buffer while rows are changing. A complete job commits its readouts and clears
rows it omitted. Return no rows for a status-only result.

## Writing a stream

Set `"abi": "0.4"` and use `scope_ch1` or `scope_ch2` as the source in
[plugin.json](../sdk/plugins/examples/raster/plugin.json). The twelve settings,
context, key and permissions follow the [block API](PLUGINS.md#block-features).
Idle ticks and the event ports of ABI 0.3 are unavailable. Use
[extensions](PLUGIN_EXTENSIONS.md) for commands, widgets and protocol decoders.

The host runs a stream only in **View**. Each job sees a stable record while
keys, the display and communication still get time between batches of calls.
A capture change can revoke the record. Reset job state on `OSC_INPUT_FIRST`.
Each call still has at most 512 samples and 4096 WebAssembly instructions.
Use `OSC_MORE`, `OSC_AGAIN` or `osc_seek(index)` to continue, then
`OSC_DONE` to finish. A new record can start immediately after completion.
The host never guarantees a frame rate.

### Rows

Call `osc_stream_rows(first, count, format)` once per step that draws.
Rows are numbered 0–159. Each call may supply 1–4 complete rows, starting
at the returned pointer in the output union. The output header and stream
request are cleared before each step. Row bytes persist between calls.

| Format | Bytes per row | Layout |
| --- | ---: | --- |
| `OSC_STREAM_RGB565` | 600 | 300 little-endian words, red in bits 15–11 |
| `OSC_STREAM_YUYV` | 600 | 150 full-range Y0 U Y1 V groups |
| `OSC_STREAM_GRAY8` | 300 | One brightness byte per pixel |
| `OSC_STREAM_PLANAR` | 12 | One `OscStreamPlanes` descriptor with Y, U and V offsets |

YUYV and planar rows use full-range BT.601 conversion to RGB565. Y is 0–255.
U and V share one sample per pair of adjacent pixels, with neutral chroma at
128. For separate planes supply offsets into the module's 64 KiB page for
300 Y bytes and 150 bytes each of U and V. Use `OSC_STREAM_CONSTANT + value`
for a plane filled with a single byte. The host checks the entire span of
each plane before drawing any row. The Node host returns a `Uint16Array`
of 48,000 RGB565 pixels for streams.

### Sampling and filtering

`osc_resample(source, count, stride_q16)` requests 1–512 output bytes.
A stride of 65536 advances one byte per output. Output i starts at byte
`floor(i * stride_q16 / 65536)` relative to source. With zero taps it takes
that byte. For 1–16 taps, the firmware multiplies consecutive unsigned bytes
by signed Q8 coefficients, adds the Q8 bias (−65536 to 65536), divides by
256, rounds to nearest with ties up and clips to 0–255. Keep all reads inside
the page and outside the result area. Use only the valid input count, which
can be shorter on the last block.

On STM32 and GD32H737 the firmware uses Cortex-M7 DSP instructions for
filtering and 4:2:2 conversion. Four equal weights use a single sum of
four neighbouring bytes. Other filters process groups of four samples
with paired multiply-accumulates and handle any remaining taps individually.
The SDK simulator uses the same rounding and saturation rules. No change
to a plugin or its manifest is required.

The filter runs after the step returns and before planar rows are read.
Use `osc_filtered_row()` in the same step as `osc_resample()`. A step with
zero count clears the result before drawing. Finish with a separate
`OSC_DONE` call that can still read the preceding result.
This example draws one filtered line using the result of the same call.
It needs at least 303 input samples. A later step can read the statistics
and finish the job.

```c
osc_resample(osc_input()->samples, OSC_STREAM_WIDTH, 65536);
OscStream *s = osc_stream();
s->taps = 4;
for (unsigned i = 0; i < 4; ++i) s->weights[i] = 64;
s->threshold = 128;
osc_filtered_row(row, OSC_STREAM_CONSTANT + 128, OSC_STREAM_CONSTANT + 128);
return OSC_AGAIN;
```

In the next step `osc_filtered()` contains the bytes, minimum, maximum, sum
and the first upward threshold crossing index (zero if absent). Unused bytes
are zero. The first call of a job and calls after a step without a request
see a zero result. Leave `count` zero on `OSC_DONE`.

The [ABI header](../include/openosc/plugin/abi.h) defines the layout.
The request starts at byte 2048 and the 528-byte result at byte 3104.
A stream never receives addresses of native buffers.
