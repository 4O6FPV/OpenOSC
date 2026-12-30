# Build an OpenOSC extension

ABIs 0.3 and 0.5 are experimental. Use the SDK and firmware from the same source tree. One WebAssembly
package runs on ZT703S and ZT706S with STM32 or GD32H737.

> [!WARNING]
> OpenOSC is in active development. I tested the examples on a computer, ran Charge on a
> ZT703S (STM32) and a ZT706S (GD32H737), and checked the Power calculation against captured
> samples on the ZT706S. Verify measurements and control sequences on your own hardware.

An extension subscribes to inputs and publishes typed results. OpenOSC draws the results in
its own views and owns the instruments. One plugin runs at a time. The [plugin guide](PLUGINS.md)
covers installation, compiler setup and simpler APIs for sensor conversions, video, digit atlases
and arbitrary generator tables. Existing 0.1 and 0.2 files still run.

See [instrument extensions](PLUGIN_INSTRUMENTS.md) for ABI 0.5, including DMM flashes and
sounds, named settings, Recorder, servo pulse decoding, frequency sequences and UART presets.

## Try the examples

Compile from the repository root. The examples are source code for developing your own plugins.

```sh
node sdk/plugins/osc-plugin.mjs build sdk/plugins/examples/charge
node sdk/plugins/osc-plugin.mjs replay CHARGE.OPL sdk/plugins/examples/charge/session.json
node sdk/plugins/osc-plugin.mjs replay sdk/plugins/examples/autotest sdk/plugins/examples/autotest/session.json
```

Copy your package to `/openosc/PLUGINS` and enable it in **Settings → Plugins**.
To load it at power-on, confirm [Autostart](PLUGINS.md#start-a-plugin-at-power-on) on its card.
You still need to allow actions separately each time.
Each example demonstrates a different integration.

| Example | Try it on the instrument |
| --- | --- |
| [Charge](../sdk/plugins/examples/charge) | Select DC current and turn REL off. The counter integrates live readings in mAh, including repeated values, even under HOLD. Gaps are counted and excluded. F3 on the plugin page or `PLUG:EXEC "RESET"` resets it. **Save** keeps the charge across restarts. |
| [Power](../sdk/plugins/examples/power) | Choose the voltage channel in **Input** and configure a current probe on the other channel. The plugin calculates mean power and power factor from synchronized samples. Set both time cursors to limit the measurement. The curve covers the full record. A marker locates the highest product in the measured interval if it exceeds **Limit W**. |
| [MIDI monitor](../sdk/plugins/examples/midi) | Capture an idle-high logic signal at 125 kS/s or faster. Allow at least one idle character before the first start bit. Centre the signal so it crosses ADC code 128. Choose **Decoder → Protocol → MIDI monitor**. It reads 31,250 baud, 8N1, expands running status, counts SysEx bytes and reports framing errors. Up to three real-time bytes can interrupt a message. Further ones count as errors. Try HOLD for long records. |
| [Amplitude check](../sdk/plugins/examples/autotest) | With the output off, connect GEN to the selected Scope input and set a suitable waveform, amplitude and range. Enable GEN yourself, leave Scope running, then choose **Allow actions**. Press F3 on the plugin page. The test requests a frequency, waits at least 250 ms, requests a single capture, checks Vpp and requests restoration. |

Under **Measurements** the extension name switches its Scope numbers and markers on or off.
Press **REL** to cycle footer pages. Under **Display → MATH**, choosing the extension name
gives its curve the MATH position. A built-in operation or Off hides the curve. By default a
curve appears if MATH is off. The plot scales it automatically. Curves and markers require a
matching record in a time view. During RUN the footer can retain the last result for 500 ms.
Selecting the plugin as a decoder or MATH operation leaves the built-in choice available when the
extension stops.

For a DMM extension, **Large digits → Plugin** shows the first numeric result with the original
reading below. QC, analog and trend views, 4–20 mA, invalid readings and numbers that do not fit
use the native display. Display choices are temporary. In **Settings → Keys & tips → Scope shortcuts**
assign **Plugins** to a long press of F1–F4. If the active extension accepts keys, it receives the
key number. Otherwise the shortcut opens the plugin browser.

## Write a first extension

Make a directory with these two files. This example counts key presses and returns two numbers.
The timer also gives the host a result when the user has pressed no key.

`plugin.json`

```json
{
    "id": "example.counter",
    "name": "Key counter",
    "abi": "0.3",
    "requires": ["key", "timer"],
    "files": ["counter.c"]
}
```

`counter.c`

```c
#include "osc_plugin.h"

OSC_STEP uint32_t step(uint32_t bytes) {
    (void)bytes;
    static uint32_t presses;
    if (osc_event()->kind == OSC_EVENT_KEY) ++presses;
    osc_readout("Keys", presses, 0, "-");
    osc_readout("Uptime", osc_context()->now_ms / 1000.0, 1, "s");
    return OSC_DONE;
}
```

Use the same `build` command as for Charge, with your directory. The [ABI](../include/openosc/plugin/abi.h)
defines field types and limits. The [C header](../sdk/plugins/include/osc_plugin.h) provides the helpers.
The instrument calls the module from its main loop. It copies input before each call and validates
the reply. Keep your state in the module's own memory. Pointers into input and output describe the current
call only.

## Ports

List at least one port in `requires`. The loader refuses a missing required port. Use `optional` for
features you can do without and check them with `osc_has(OSC_PORT_MARKER)`, for example.
Declare the base input of every required port in `requires` too. `source` selects `scope_ch1`
(default) or `scope_ch2`. The user can switch the record channel. Up to 12 numeric settings use
the [usual format](PLUGINS.md#pluginjson). Read them with `osc_param(0)` through `osc_param(11)`.

| Port | What it enables |
| --- | --- |
| `meter`, `live` | Displayed DMM readings. Add `live` to `meter` for readings beneath HOLD. Both include current clamp and thermocouple conversions. Check source, flags, timestamp and sequence. |
| `record`, `dual` | Scope samples and metadata. Add `dual` for the other physical input at the same indices if available. |
| `stats`, `edges`, `cursors`, `reference` | Derived inputs for `record`, described below. |
| `fft` | New spectrum of the selected channel while the instrument computes and displays it. |
| `key`, `timer`, `command` | Assigned Scope key or F3 on the plugin page, timer, or a quoted [SCPI message](SCPI_DESKTOP.md#plugins). |
| `trace`, `marker`, `decoder` | A curve, sample labels or decoded packets for a `record`. |
| `panel`, `store` | Drawing commands on the plugin page or private bytes saved with the profile. |
| `log`, `hold`, `save` | Request a log line, HOLD or a file. HOLD and files require `record`. |
| `capture`, `range`, `single`, `generator` | Request temporary changes or a single acquisition. Review the permissions below. |

For ABI 0.5 see the [additional ports](PLUGIN_INSTRUMENTS.md#new-inputs-and-options).

## Events and records

Dispatch on `osc_event()->kind`. Start and setting changes arrive as `OSC_EVENT_START` and
`OSC_EVENT_SETTINGS`. A cursor change can also trigger SETTINGS. Events other than RECORD have
no samples. Return `OSC_DONE` in one call. A timer is due every 250 ms. Keys and inputs can be
coalesced, and events can wait for a running record or a busy instrument. Use unsigned subtraction
of millisecond times across wraparound. Avoid using timer counts to infer elapsed time.

- **METER** provides the last primary and secondary values in base units, the primary source,
  sequence and timestamp. Check `OSC_METER_VALID`, `OSC_METER_RELATIVE` and `OSC_METER_GAP`
  before integrating. A HOLD change can repeat the same sample with updated flags. Compare its
  sequence and timestamp before counting an interval. A new sample can have the same value.
  A missing sample, changed function,
  invalid reading, non-increasing timestamp or gap above two seconds breaks an interval.
- **FFT** provides 64 consecutive band maxima and the width of a band in Hz.
- **KEY** gives a key number from 1 to 4. **COMMAND** carries at most 63 printable ASCII characters.
- **RECORD** uses [Scope steps](PLUGINS.md#scope-digit-atlas-and-generator-steps).
  Start afresh on `OSC_INPUT_FIRST`. Process `count` codes starting at `offset`. Use `OSC_MORE`
  for the next block, `OSC_AGAIN` for the same block or `osc_seek(index)` to reposition.
  Return `OSC_DONE` to publish. A job can be abandoned between calls. In RUN, a faster acquisition
  can replace a record. Check the dropped count and use HOLD to finish a long calculation.
- **RESULT** carries the operation and the response to a control request.

Each call has 4,096 Wasm instructions. A record has at most 32,768 calls. Block size is at most 512
samples, 64 with `edges`. For `trace` it is also capped at 32 times the ceiling of `total / 640`.
Read the actual count every time. Codes run from 0 to 255. Apply the offsets and per-code scales
before using physical units. A zero scale means unavailable. Check `OSC_CONTEXT_OTHER`,
`OSC_INPUT_AMPERES` and `OSC_CONTEXT_OTHER_AMPERES` for a valid pair and its units.

`edges` gives the level just before the block and absolute indices of changes at code 128.
A transition on the first sample of a later block belongs to that block. `cursors` gives indices
A and B or `OSC_NO_TRIGGER`. Check `OSC_CONTEXT_REFERENCE` before using the reference envelope.

`stats` supplies minimum, maximum, mean and RMS in unsigned codes for this block. With `dual`,
the host also accumulates calibrated `sum_xx`, `sum_xy`, `sum_yy` and `pair_count` for each block
inside the two time cursors, inclusive, or the whole block without a valid pair of cursors.
`peak_xy` and `peak_index` locate the largest product when count is positive. Accumulate each
block once. Repeating or seeking can revisit samples. For mean power, divide the total cross
product by the total pair count. The thinned display curve is independent of these sums.

## Publish results

| Helper | Limit and meaning |
| --- | --- |
| `osc_readout`, `osc_status` | Two numbers with label, decimals and unit, plus a status line of 47 characters. Use `OSC_NAN` for an unavailable result. |
| `osc_point` | Up to 48 per step and 640 per record. Use strictly increasing indices and finite values. The first readout supplies the unit. |
| `osc_marker` | Up to four per step and 16 per record. Give a sample index and a label. |
| `osc_packet` | Up to six per step. The first 192 packets are retained and later packets counted as lost. Supply inclusive first and last indices, value, flags and text. Order by first index. |
| `osc_clear_panel`, `osc_widget` | On DONE, clear or append text, lines or filled boxes in 160 × 120 coordinates. Use RGB 0xRRGGBB. Up to 12 widgets per call and 24 on the page. |
| `osc_store`, `osc_store_update(n)` | On DONE, commit 1–256 private bytes to the session. Physical **Save** writes them to the profile for this package checksum. START receives the saved bytes and size. |

The native decoder uses its own table, detail, search, annotations and CSV. Exported
`plugin_packet` rows contain the value in `id_hex`, flags in `aux_hex` and the label in
`data_ascii` and `data_hex`. The event end in the decoder is the first sample after the packet.
Text shares a 4 KiB pool. Long labels may be shortened and marked when it fills.

## Request actions

Declaring a port lets the plugin ask for it. **Allow actions** needs confirmation on the instrument
and applies to the current plugin page. The user sees all requested rights together. Check
`OSC_CONTEXT_ARMED`. Leaving the page ends the grant. SCPI cannot enable the plugin or grant rights.
The three [file and HOLD actions](PLUGINS.md#block-features) use `osc_act` with the existing quotas.
Only log lines may be requested on events without a record. These actions are best effort.

For a control operation call `osc_control(op, channel, value)` once on DONE. Use channel 0 except
for RANGE. Wait for RESULT before the next request. Handle OK, BUSY, INVALID, UNSUPPORTED, STALE
and DENIED. A temporary setting can be rejected even with permission.

| Operation | Port | Value |
| --- | --- | --- |
| `OSC_CONTROL_TIMEBASE` | capture | ns/div, rounded to a supported timebase |
| `OSC_CONTROL_TRIGGER` | capture | Trigger level on the selected trigger source, code 0–255 |
| `OSC_CONTROL_RANGE` | range | Listed mV/div or mA/div at the probe tip, channel 1 or 2 |
| `OSC_CONTROL_AUTO` | capture and range | 0, run Auto Setup |
| `OSC_CONTROL_SINGLE` | single | 0, arm a single acquisition. Its data comes in RECORD. |
| `OSC_CONTROL_FREQUENCY` | generator | Hz, only while the generator output is already on |
| `OSC_CONTROL_RESTORE` | any of these control ports | 0, return settings still owned by the extension |

Manual changes take priority. A conflicting edit revokes control. The firmware attempts to restore
the remaining temporary settings on exit, failure or shutdown. Auto Setup can also recenter the
view. Zoom and pan stay where it leaves them. The generator output and disabled input channels
cannot be turned on by the extension. ZT703S with GD32H737 supports the PWM square output only.

## Replay a session on a computer

See [charge/session.json](../sdk/plugins/examples/charge/session.json) and
[autotest/session.json](../sdk/plugins/examples/autotest/session.json). Use `events` in time order.
START is automatic unless given first. Set `at` in ms or `after` for a delay in ms (default 100).
A record can name a synthetic signal such as `sine` or a saved file relative to the JSON.
Use `armed` and `held` to model the operator, `absent` to remove optional ports, `settings` by
label and `store` for initial bytes in hex. Provide the device's replies as `result` events.

Use `expect` to check fields of interest. Lists must have matching lengths. Use `null` for NaN.
A mismatch makes the command fail. The desktop host simulates requests without driving any hardware.
The `scope` command also accepts `--cursors A,B` and `--absent PORT,PORT`.
