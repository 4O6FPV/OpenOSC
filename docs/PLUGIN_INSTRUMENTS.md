# Instrument extensions in ABI 0.5

Use a Full development build and the SDK from the same checkout. The same package runs on
ZT703S and ZT706S with STM32 and GD32H737. The device runs one Wasm module at a time.
[UART presets](#uart-presets) are data files and can be applied while a module runs.

> [!WARNING]
> OpenOSC is in active development. I tested the new examples on a computer using the firmware
> interpreter and simulated inputs for both models. I have not measured the timing of the LCD
> or buzzer on hardware. Keep the instrument's own warnings enabled.

## Try a diode indicator

From the repository root with the [SDK toolchain](PLUGINS.md) installed, run

```sh
node sdk/plugins/osc-plugin.mjs build sdk/plugins/examples/junction -o JUNCTION.OPL
node sdk/plugins/osc-plugin.mjs replay JUNCTION.OPL sdk/plugins/examples/junction/replay.json
```

Copy your build to `/openosc/PLUGINS` and enable **Junction cues** under **Settings → Plugins**.
Return to DMM and select diode test. The stock DC and millivolt functions do not activate these rules.

| Forward drop, rounded to mV | Default indication |
| --- | --- |
| 100 or below | None |
| 101–449 | Two yellow flashes, **Schottky?** |
| 450–900 | One green flash, **Si?** |
| 901 or above, OL, HOLD or REL | None |

The labels describe possible junctions. Forward drop alone cannot identify the material.
The example makes no assumption about test current. **Fast** uses the first qualifying
sample. **Stable** requires two consecutive samples. This choice affects the indicator only.
The instrument continues to display measurements at its normal rate. Select **Flash** for the
top band or body, **Colour** for an alternate palette or just the label, and **Split mV** for
the boundary. Each flash and intervening pause lasts 80 ms on the host clock. A steady contact
keeps its label. Leaving the interval or opening the probes rearms the rule.

The example starts silent. For audio on a ZT703S with a compatible Wireless Module, turn off
the built-in diode tones, select **Sound → On**, then press the physical MENU key on
**Allow sound**. This permission lasts until the plugin stops. Autostart never grants it.
ZT706S uses the visual indication. A busy or absent buzzer can miss a note.

## New inputs and options

Set `"abi": "0.5"` in an [extension manifest](PLUGIN_EXTENSIONS.md#ports). Keep using
`osc_step_v1`, `osc_event()`, `osc_context()` and the standard output helpers. The SDK reads
the layouts from [abi.h](../include/openosc/plugin/abi.h). Earlier packages retain their
original contracts, including ABI 0.4 for full-colour foreground streams.

| Port | What the plugin receives or can request |
| --- | --- |
| `meter` | METER events also fill `osc_instrument()` with function, status, range and paired raw input. Add `live` to follow changes under HOLD. |
| `instrument` | INSTRUMENT events on mode or generator changes. Read `mode`, `frequency_hz` and `generator_flags`. |
| `cues` | Requires `meter`. Install up to six measurement rules for the DMM screen. |
| `sound` | Requires `cues`. Make this port optional. Check `osc_has(OSC_PORT_SOUND)` before giving a rule a nonzero pitch. |
| `threshold` | Requires `record` and `edges`. Choose separate falling and rising ADC thresholds. |
| `recorder` | Requires `meter` and `live`. Offer a computed number to Recorder. Incompatible with Scope record jobs, control ports and `log`. |
| `key` with `meter` | Offer a user-assigned DMM long press in addition to the regular KEY events. |

### Meter readings

Use `osc_instrument()->function` to distinguish `OSC_DMM_DIODE`, `OSC_DMM_DC_V`,
`OSC_DMM_DC_MV` and the other `OSC_DMM_*` codes. Check the converted `meter_source` too.
A current clamp can change the quantity of a voltage range. `range` is a one-based index in
the model's range table. `full_scale` uses the converted quantity. Zero indicates an unknown
range. `raw_value` and `raw_source` describe the original packet when its timestamp and
sequence match the reading. An unavailable raw number is NaN. `secondary_source` identifies
a frequency where available.

`status` distinguishes `OSC_READING_OK`, `OVERLOAD`, `TRANSITION` (a blank reading),
`MISSING`, `STALE`, `OFF` and `INVALID`, all with the `OSC_READING_` prefix.
Use the event flags to detect HOLD, REL, AUTO and gaps. A range, function or status change
also breaks the interval in ABI 0.5. A plugin can miss intermediate events during a long job.
Rules run in the firmware as packets are accepted. They require fresh absolute live readings
and stop during HOLD, REL, function selection and QC. The voltage warning takes priority.

### Rules and controls on the plugin card

Call `osc_rule(&rule)` for each interval on START and SETTINGS. The host validates and
copies the list after OSC_DONE. `osc_clear_rules()` alone clears it. The first matching
interval wins. Set these fields of a zero-initialized `OscRule`.

| Fields | Meaning and limits |
| --- | --- |
| `function`, `source` | Required DMM function and converted quantity |
| `low`, `high`, `hysteresis` | Inclusive finite bounds in base units and a nonnegative margin to leave the active interval |
| `confirm` | 1–8 consecutive fresh readings |
| `pulses`, `on_ms`, `off_ms` | 1–4 pulses, 40–500 ms on and 40–500 ms between pulses |
| `rgb`, `flags` | 0xRRGGBB, zero disables flashing. Use `OSC_RULE_BODY` for the whole reading area. Dark colours are lightened for contrast. |
| `caption`, `caption_ms` | Up to 15 printable ASCII characters, 0 for the contact duration or 1–10000 ms |
| `pitch_hz` | 0 for silent or 100–8000 Hz. Firmware checks permission and device availability for each note. |

On START use `osc_menu(parameter, labels, count)` for up to four parameters. Each list
contains 2–6 choices of up to 11 printable ASCII characters. The parameter must span
0 through count minus one. Choose integer defaults. The stored value is the index.
See [Junction cues](../sdk/plugins/examples/junction/junction.c) for switches, palettes and profiles.

With a running meter plugin that requests `key`, press MENU on **DMM shortcut** to cycle
through Off and Hold F1–F4. The chosen long press gives the plugin a KEY event on the DMM
screen. Short presses keep selecting functions. An active QC check keeps its keys.
Disabling the plugin or restarting the instrument clears the assignment.
Scope shortcuts and the F3 key on the plugin picture keep their existing behaviour.

## Recording a computed value

Enable [Corrected voltage](../sdk/plugins/examples/corrected), select DC V or DC mV,
then open Recorder. Use F1 to select **PLG** after DMM. Hold F3 to record. Tap F3 to stop.
The example applies a gain and offset only to its own reading. Use its assigned key to
switch the secondary readout between the paired raw value and full scale.

Publish the first `osc_readout` on each METER event with a stable label and unit.
Recorder gives the selected plugin one bounded step per new DMM sample. It records
the sample timestamp, status and computed value. Missing, held or skipped data produces
a status row. A label or unit change during recording produces `other_function` until the
original field returns. Only one source is recorded. The device owns file creation and
commit. Plugins cannot open file paths.

## Decoders and cursor measurements

[Servo pulses](../sdk/plugins/examples/servo) uses `osc_threshold(116, 140)` on START and
SETTINGS. The signal rises at or above 140 and falls below 116. Both codes must be in
1–255, with the falling code no higher than the rising code. Both default to 128.
The level survives a block boundary and OSC_AGAIN. A seek away from the next block
seeds the level from the preceding code.

The example sends widths to the standard decoder table and marks the first complete pulse.
Two time cursors limit the calculation to pulses entirely inside the interval.
Width and period use the two readouts. The status shows the spread. The plugin picture has
a separate width indicator. Use HOLD on long captures.

[osc_decode.h](../sdk/plugins/include/osc_decode.h) provides `osc_pulse`,
`osc_uart_init`, `osc_uart_sample`, `osc_sum8` and `osc_fold8`. Carry state through
consecutive blocks and reset on a new record or seek. UART supports 8N1, 8E1 and 8O1,
optional inversion, a configurable threshold and separate framing and parity errors.
Check the instruction budget on dense inputs. Split work with OSC_AGAIN if necessary.

For a fixed-size message, keep an `OscByteFrame` alongside the UART state across calls.
For example, this collects three payload bytes and an additive checksum. Call it once
for each completed character. Set `frame.count` to zero on a new record or seek.

```c
static uint8_t bytes[4];
static OscByteFrame frame = {.bytes = bytes, .capacity = sizeof bytes};

static void received(const OscUart *uart) {
    if (!osc_frame_push(&frame, uart, (uint32_t)(3 * uart->bit_samples))) return;
    if (frame.count < frame.capacity) return;
    uint8_t sum = 0;
    for (unsigned i = 0; i < 3; ++i) sum = osc_sum8(sum, frame.bytes[i]);
    osc_packet(frame.first, frame.last, frame.bytes[0], sum != frame.bytes[3], "Data");
    frame.count = 0;
}
```

The helper discards a partial message on a bad character, a full buffer, a backward
index or an excessive inter-character gap. On failure, resume at the next protocol
boundary. The caller chooses the start condition and how to handle escaping and checksums.

## Generator events

[Frequency sequence](../sdk/plugins/examples/sequence) lets the operator assign Off,
Forward or Reverse to F3 on the plugin page. The operator first enables the generator
and confirms **Allow actions**. The plugin waits for the device's reply after each
frequency change and requests restoration at the end. The `instrument` port is read-only.
`frequency_hz` is the configured frequency. Check `OSC_GEN_ENABLED` and `OSC_GEN_CONFIRMED`
separately. Only the `generator` port permits a frequency request.

Timing is cooperative. This example cannot guarantee a single hardware transmission or
synchronization with a receiver. GD32H737 ZT703S remains PWM-only.

## UART presets

Pack [one to four profiles](../sdk/plugins/presets/uart.json) with Node.js. This command
does not invoke the Wasm compiler.

```sh
node sdk/plugins/osc-plugin.mjs preset sdk/plugins/presets/uart.json -o UART.OPR
```

Copy the file to `/openosc/PLUGINS/UART.OPR`. In Scope, enable the desired channel, choose
a sampling rate of at least twice the baud rate and reopen **Settings → Plugins**.
Press the physical MENU key on the named UART row. This selects and enables the built-in
decoder. The sample profile **187k5 8E1** sets 187500 baud, 8 bits, even parity, one stop
bit and HEX. This gives UART bytes without interpreting the higher-level protocol.

Each JSON object needs `name` (1–15 printable ASCII characters) and `baud` (50–20000000).
Optional fields are `bits` (5–9), `parity` (none, even, odd, mark, space), `stop`
(1, 1.5 or 2), `msbFirst`, `inverted` (booleans), `format` (hex or ascii) and `channel`
(1 or 2). Defaults are 8N1, LSB first, idle high, hex and CH1. The firmware checks the
length, checksum and fields of every entry before listing the file.

## Desktop replay

In a meter event use `function` such as `"diode"`, `status` such as `"overload"`,
`range`, `full_scale`, `raw_value`, `raw_source` and `meter_held` as needed. Use
`expect.cue` for the current caption and RGB at the event time. A null cue means no active
rule. The [example session](../sdk/plugins/examples/junction/replay.json) checks both
sides of each boundary, OL, HOLD, REL and confirmation. An `instrument` event takes
`mode` (scope, meter or generator), `frequency_hz`, `enabled` and `confirmed`.
