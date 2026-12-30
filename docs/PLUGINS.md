# Plugins

A plugin is one `.OPL` file with a small program that OpenOSC runs in a sandbox. It can

- convert a DMM reading, highlight continuity or draw a custom set of digits,
- analyse one or two channels, draw a picture, report measurements and request a capture on failure,
- calculate a waveform for the generator,
- add a measurement, MATH curve, decoder, key handler or test sequence with [extensions](PLUGIN_EXTENSIONS.md).

> [!WARNING]
> OpenOSC is in active development. Checks included computer tests and synthetic inputs on a ZT703S
> (STM32) and a ZT706S (GD32H737). Both ran the `raster` example from SPI Flash with live Scope
> captures. The ZT706S also ran the `tubes` example in DMM mode.
> Autostart has been tested on a computer only. Verify readings and custom digits with a known input.

Starting with [v0.24.7](https://github.com/bve/OpenOSC/releases/tag/v0.24.7), the ZT703S and ZT706S
use the same `.OPL` files on STM32 and GD32H737. Build GD32H737 firmware from source.
API 0.2 also runs packages made for 0.1. The [v0.24.6 release](https://github.com/bve/OpenOSC/releases/tag/v0.24.6)
supports plugins only on STM32 and only with API 0.1.

Starting with [v0.24.8](https://github.com/bve/OpenOSC/releases/tag/v0.24.8), experimental ABI 0.3
adds [extensions](PLUGIN_EXTENSIONS.md). Use the SDK from the same tag as the firmware.
Existing 0.1 and 0.2 plugins still run.

Development builds also support [foreground Scope streams](PLUGIN_STREAMS.md) with ABI 0.4.
This profile adds a 300 × 160 picture, native filtering and a temporary capture preset.
Use the matching firmware and SDK. Firmware through v0.24.8 cannot load 0.4 packages.
Development builds also support [instrument extensions](PLUGIN_INSTRUMENTS.md) with ABI 0.5.
These add DMM rules, typed settings, Recorder input and configurable edge detection.
You can use [UART presets](PLUGIN_INSTRUMENTS.md#uart-presets) without loading a module.
The repository provides examples as source code. Firmware images contain no plugin packages.

* [Use a plugin](#use-a-plugin)
* [Start a plugin at power-on](#start-a-plugin-at-power-on)
* [Build an extension](PLUGIN_EXTENSIONS.md)
* [Write a Scope stream](PLUGIN_STREAMS.md)
* [Write a plugin](#write-a-plugin)
* [Reference](#reference)

## Use a plugin

1. Open **Settings → Plugins** once to create the folder `/openosc/PLUGINS`.
2. Copy the `.OPL` file into it with the Recovery USB disk. Eject the disk and start the application.
3. Open **Settings → Plugins → File** and choose the plugin. The instrument reads and checks the file. Nothing runs yet.
4. Select **Enable** and confirm. The question names the plugin, its revision and its id.

Use a physical key on the instrument for **Enable**, **Autostart**, **Allow actions**,
**Allow sound**, **DMM shortcut**, applying a UART preset, **Save** and **Send to generator**.

On GD32H737 the plugin browser and running plugins use the second display buffer. This preserves the
Scope record length. You may see tearing during redraws, and screen updates pause while a screenshot
is saved or transferred. To restore double buffering and use the image viewer, disable the plugin
and close the browser.

| Row | What it does |
| --- | --- |
| File | The files in the folder, up to 32. Names can have up to 63 characters. |
| Enable, Disable | Starts or stops the plugin. One plugin runs at a time. |
| View | The latest result. Press **MENU** to open the DMM or the picture. |
| Send to generator | For a waveform, in the place of **View**. Shows the number of points. |
| Allow actions | Review the requested actions. Confirm to allow them until you leave the picture. |
| Allow sound | Permit meter notes on a supported module until this plugin stops. |
| DMM shortcut | Assign a long F1–F4 press on the DMM screen for this run. |
| UART profile name | In Scope, press **MENU** to apply a [UART preset](PLUGIN_INSTRUMENTS.md#uart-presets) to the built-in decoder. |
| Capture | Video plugins offer the current settings or a temporary capture preset. |
| The plugin's settings | Up to 12 on a block plugin. Press **MENU** to edit. Left and Right change a value by one step, Up and Down by a larger one. **F4** restores the old value. |
| Name, Input | The plugin's name, revision and source. Choose CH1 or CH2 for Scope input in ABI 0.2 through 0.5. |
| Large digits | For a running DMM extension, choose Reading or Plugin. The original reading stays visible. |
| Save | Store numeric settings, channel and any private extension data for this version of the package. |
| Autostart | Remember one enabled plugin for future starts. Off by default. |

### Start a plugin at power-on

Autostart is available in development builds of the Full firmware. Enable the plugin and try it
first. At the bottom of its card, select
**Autostart**, move from **Cancel** to **Enable** and press **MENU** on the instrument.
To change the choice, enable another plugin and confirm the replacement under **Autostart**.
Only one plugin can start at power-on.

OpenOSC keeps the normal startup mode. For example, a DMM face appears when you enter the DMM.
Use **View** to open a picture or start a foreground stream. Capture presets and action permissions
start off. Sending a waveform to the generator still requires a separate local action.

**Disable** stops the current session. To stop future starts, select **Autostart** again on the saved
plugin and confirm **Disable**. This leaves the current session running. Restoring the instrument's
default settings clears the startup choice.

Hold **F4** while turning on the instrument until the measurement screen appears to skip the plugin
for one boot. You can then clear **Autostart** in **Settings → Plugins**, even if the file is missing.
OpenOSC also skips the plugin on read-only storage or after a recorded fault. It tries at most once per
boot. Only files visible in **File** are eligible. After renaming or updating a package, enable it
and confirm **Autostart** again.

The choice is stored in `/openosc/SETTINGS/PLUGBOOT.CFG`. The instrument checks the device-specific
record, filename, module length and package CRC-32. These checks detect accidental changes. Anyone
with write access to the Recovery disk can modify files there. Only use trusted storage and plugins.

### Saved settings

Use **Save** separately to remember plugin settings. A matching settings file for ABI 0.2 through 0.5 in `/openosc/SETTINGS`
restores the saved values. The package checksum identifies the file. A missing or damaged profile starts
with the author's defaults.

### On the DMM

For a scalar plugin, the name and result appear below the reading on all four DMM displays. The reading itself stays as it is. The
plugin uses the displayed value with HOLD and the temperature offset applied. While a [QC check](DMM_QC_CHECK.md) is on,
it takes the place of the plugin's result.

Two other profiles affect the display. The **continuity** example follows live resistance even under HOLD.
It highlights contact below 50 Ω by default. The board reports resistance separately from the beeper,
so the visual cue can lag the sound. The **tubes** example draws the ten digits once, then the instrument
uses them for the main reading. The instrument still formats the value, signs, decimal point and units.

### On the Scope

**View** opens the picture. It shows one record at a time.

| Key | Action |
| --- | --- |
| HOLD | Freezes the record. A long record in RUN may be replaced before the plugin has read all of it. |
| F1 | Selects the next setting. The arrows change it. |
| F2 | **Full** fills the screen with the picture, **Fit** brings the numbers back. |
| F3 | Sends one event to a plugin that declares `key`. The mask test learns a new reference. |
| F4 | One step back. |
| MENU | Returns to the plugin's rows. |

### On the generator

The table is calculated when the plugin is enabled and again after a changed setting. Turn the output off, then press
**Send to generator**. It loads the table as the **Arbitrary** waveform at the suggested or current sample rate and leaves the output
off. Check the level and the frequency, then turn the output on yourself.

The ZT703S with GD32H737 has PWM output only. Waveform plugins can calculate the table and show
its point count on this model. Sending the table to the generator is unavailable.

### Examples

Build them with the [SDK](#set-up). Each is a starting point for your own.

| Plugin | Input | What it does |
| --- | --- | --- |
| [`pressure`](../sdk/plugins/examples/pressure) | DC V | Scales a sensor's voltage: 0.5 to 4.5 V becomes 0 to 10 bar. A voltage outside the input range gives no result. |
| [`ntc`](../sdk/plugins/examples/ntc) | Resistance | Temperature of an NTC thermistor from its resistance at 25 °C and its beta value. |
| [`continuity`](../sdk/plugins/examples/continuity) | Live Ω | Select the threshold and cue. Modes 0–3 select off, yellow, white and a top band. |
| [`tubes`](../sdk/plugins/examples/tubes) | DMM digits | Adjust the glow of lit wires and the brightness of unlit cathodes. |
| [`map`](../sdk/plugins/examples/map) | Scope | Show successive slices or set **Records** to 1 for one row per capture, newest at the bottom. **Align trigger** aligns slices on their boundary and records at the centre. |
| [`mask`](../sdk/plugins/examples/mask) | Scope | Compare a capture with a reference, count passes and failures and optionally log or save failures. |
| [`raster`](../sdk/plugins/examples/raster) | Scope | Draw 160 filtered windows from one record in grey or planar 4:2:2 colour. Requires ABI 0.4. |
| [`colour`](../sdk/plugins/examples/colour) | Scope | Inspect composite video, sync and signal levels. Try greyscale, fast or high quality. |
| [`bars`](../sdk/plugins/examples/bars) | Generator | Make a repeating video test line for the generator. |
| [`cvbs`](../sdk/plugins/examples/cvbs) | CH1 | A grey picture from composite video with PAL or NTSC timing, with the line and field rates. |
| [`harmonics`](../sdk/plugins/examples/harmonics) | Generator | One period of a sine with a harmonic of your choice added. |
| [`junction`](../sdk/plugins/examples/junction) | DMM diode | Flash a band or the reading area on contact. Requires ABI 0.5. |
| [`corrected`](../sdk/plugins/examples/corrected) | DC V or DC mV | Apply a gain and offset to a separate reading and record it in Recorder. Requires ABI 0.5. |
| [`servo`](../sdk/plugins/examples/servo) | Scope | Decode pulse widths and measure the period and spread within the cursor interval. Requires ABI 0.5. |
| [`sequence`](../sdk/plugins/examples/sequence) | Generator | Request two frequencies and restore the original setting. Requires ABI 0.5. |

`cvbs` needs 6 to 30 MS/s and a record of at least 22 ms. The field rate appears when the record holds two field syncs.
A record of 41 ms always does.

### Inspect video

1. Select **colour** and the input channel. Use **Capture** to try a temporary record of 512K on
   STM32 or 256K on GD32H737. Choose 2 ms/div for a field or 500 µs/div for detailed timing.
   The second preset uses one channel at 1×.
   In HOLD, resume acquisition to apply the preset. Leaving the plugin restores your capture settings.
2. Check the actual sample rate. The decoder accepts 6 to 36 MS/s. When the samples cannot resolve
   the colour carrier, the picture is monochrome. Try **HOLD** with a stable record.
3. Press **F3** to cycle through greyscale, fast colour and high quality. The system selector offers
   automatic detection, PAL, NTSC and SECAM. Use the readout selector to inspect the line and field
   rates, sync and burst levels or carrier frequency and missing syncs.
4. To watch for loss of sync, choose the HOLD action and confirm **Allow actions**. The plugin asks
   for HOLD and a log entry if the picture or field sync is missing or over 10% of line syncs are lost.

For a timing check, **bars** generates a single repeating monochrome PAL or NTSC line. Choose a staircase,
ramp, bursts or white. This line has no field sync or colour carrier. Check the actual signal level
and timing on the Scope. The number of points and suggested rate depend on the generator model.

### Test a signal against a mask

1. Choose **mask**, adjust the vertical tolerance in ADC codes and the timing tolerance in columns of the picture.
2. Choose **View**. The first completed capture becomes the reference. To use a stored trace, select **Use REF**.
   The instrument first looks for the on-screen REF in the time view. Keep the full record visible.
   If there is no trace, it looks for a file with the plugin's name and the extension `.REF`.
3. Each of 160 columns includes the minimum and maximum of **all** its samples. White is inside the band,
   red is outside. Check the margin and counts. **F3** starts a new series. A change of scale or record length
   also starts a new series. Reprocessing a held record does not count it twice.
4. To stop or record a failure, set the requested actions and use **Allow actions**. The log mode selects
   off, failures or all checks. The save mode selects off, RAW.GZ, CSV.GZ or PNG. Check the file and log counters.

To use a saved capture, convert it on a computer and put the result beside `MASK.OPL`. This command also
accepts RAW, CSV and RAW.GZ. A reference contains 160 low and 160 high codes. Use the same range, sample
rate, record length and trigger position as the original capture.

```bash
node sdk/plugins/osc-plugin.mjs reference CAP00001.CSV.GZ --channel 1 -o MASK.REF
```

In RUN the instrument can replace a record during analysis. Only finished records count. A no-signal
timeout detects a gap in new records seen by the plugin, including during an interval between checks.
It can also indicate that analysis was too slow. Start on HOLD
when checking a long record or trying a new video decoder.

### If there is no result

| Message | What to do |
| --- | --- |
| Select DC V on the DMM | Choose the function the plugin works on. The message names it. |
| Turn REL off on the DMM | Turn off the relative reading. A plugin needs the measured value. |
| The reading is over range | Choose a higher range. |
| No result for this reading | The plugin has no answer for this input. Check its settings. |
| CH1 is off in this record | Turn the channel on and capture again. |
| Press HOLD: the records change too fast | Press **HOLD**. |
| Turn the generator output off first | Turn the output off and send again. |
| Press the key on the instrument itself | Confirm at the instrument. |
| Made for another plugin API version | Build the plugin again with the SDK of your OpenOSC version. |
| The file is damaged | Copy the file again. |
| The file has changed: select it again | Another file took its place. Choose it in **File** and enable it again. |
| Startup plugin not found | Check that the saved filename appears in **File**, or clear **Autostart**. |
| Startup plugin changed: enable it again | Check the new package, enable it and confirm **Autostart** again. |
| *Name* stopped: instruction limit exceeded | The plugin took too long and was stopped. Tell its author the settings and send the record. |

A plugin that fails is stopped and unloaded. Measurements, the capture and the generator go on without it.

## Write a plugin

Plugins are written in C and compiled to WebAssembly on a computer. The SDK is the folder
[`sdk/plugins`](../sdk/plugins) together with the header
[`include/openosc/plugin/abi.h`](../include/openosc/plugin/abi.h). Keep both paths if you copy them out of the
repository.

### Set up

You need

- [Node.js](https://nodejs.org/) 22.2 or later,
- LLVM's `clang` with the `wasm32` target and `wasm-ld`. Versions 21 and 22 have been checked.

On Debian and Ubuntu both come with `sudo apt install clang lld`. Versioned names such as `clang-21` and `wasm-ld-21`
are found too. For programs in another place set `CLANG` and `WASM_LD` to their full paths. If `clang-21` is installed
and only the linker is missing, you can unpack it into the current folder without root rights:

```bash
apt-get download lld-21 && dpkg-deb -x lld-21_*.deb llvm
export WASM_LD="$PWD/llvm/usr/bin/wasm-ld-21"
```

Build an example and try it:

```bash
node sdk/plugins/osc-plugin.mjs build sdk/plugins/examples/pressure
node sdk/plugins/osc-plugin.mjs eval PRESSURE.OPL 0.5 2.5 4.5
```

`node sdk/plugins/osc-plugin.mjs --help` lists all commands and options.

### A DMM plugin

A plugin is a folder with `plugin.json` and C files. This one shows the current through a shunt from its voltage.

`shunt/plugin.json`:

```json
{
    "id": "example.shunt",
    "name": "Shunt current",
    "source": "dc_voltage",
    "unit": "A",
    "decimals": 3,
    "revision": 1,
    "params": [{"label": "Shunt mohm", "default": 100, "min": 1, "max": 1000}],
    "files": ["shunt.c"]
}
```

`shunt/shunt.c`:

```c
#include "osc_plugin.h"

OSC_EVAL double shunt(double volts, double milliohms, double p1, double p2, double p3) {
    (void)p1, (void)p2, (void)p3;
    return volts / (milliohms / 1000);
}
```

```bash
node sdk/plugins/osc-plugin.mjs build shunt
node sdk/plugins/osc-plugin.mjs eval SHUNT.OPL 0.05 0.2 --set "Shunt mohm=50"
```

The function gets the reading and the four settings. Return `OSC_NAN` when there is no answer. It has no memory between
calls, so the packager refuses static variables
and tables.

### A Scope plugin

A record can hold 524,288 samples. The instrument hands it over in blocks of 512 samples, from the first to the last,
and calls the plugin once for each. This one tells how much of the time the signal is above a level.

`share/plugin.json`:

```json
{
    "id": "example.share",
    "name": "Time above",
    "source": "scope_ch1",
    "revision": 1,
    "params": [{"label": "Level V", "default": 0, "min": -10, "max": 10}],
    "files": ["share.c"]
}
```

`share/share.c`:

```c
#include "osc_plugin.h"

static uint32_t above, seen;

OSC_STEP uint32_t share_step(uint32_t input_bytes) {
    (void)input_bytes;
    const OscInput *in = osc_input();
    if (!(in->volts_per_code > 0)) return osc_status("Calibrate this channel first"), OSC_DONE;
    if (in->flags & OSC_INPUT_FIRST) above = seen = 0;

    /* The level as a code. One sample in four keeps the step within its instructions. */
    const double level = (in->params[0] - in->volts_offset) / in->volts_per_code;
    uint32_t higher = 0;
    for (uint32_t i = 0; i < in->count; i += 4) higher += in->samples[i] > level;
    above += higher;
    seen += (in->count + 3) / 4;
    if (!(in->flags & OSC_INPUT_LAST)) return OSC_MORE;

    const double share = (double)above / seen;
    uint8_t *row = osc_rows(58, 4);
    __builtin_memset(row, OSC_RGB332(64, 64, 64), 4 * OSC_CANVAS_WIDTH);
    for (unsigned y = 0; y < 4; ++y, row += OSC_CANVAS_WIDTH)
        __builtin_memset(row, OSC_RGB332(0, 192, 255), (uint32_t)(share * OSC_CANVAS_WIDTH));
    osc_readout("Above", share * 100, 1, "%");
    osc_status("Share of the record above the level");
    return OSC_DONE;
}
```

```bash
node sdk/plugins/osc-plugin.mjs scope share sine --set "Level V=0.5" --png share.png
```

### A generator plugin

With the source `awg` the same function calculates a table. Its steps have no samples. Return `OSC_MORE` until all codes
are written, then set `awg_count` and return `OSC_DONE`. [`harmonics`](../sdk/plugins/examples/harmonics/harmonics.c)
writes twelve codes a step.

```bash
node sdk/plugins/osc-plugin.mjs awg sdk/plugins/examples/harmonics --model zt706s --csv harmonics.csv
```

### plugin.json

| Key | Meaning |
| --- | --- |
| `id` | The plugin's identity, such as `yourname.pressure`: 1 to 31 of `a-z 0-9 . _ -`. |
| `name` | The name on the screen, up to 23 characters. |
| `source` | What it works on, see below. |
| `abi` | Set `"0.2"` for the extended block API, `"0.3"` for an extension or `"0.4"` for a [foreground stream](PLUGIN_STREAMS.md). Use `"0.5"` for [instrument extensions](PLUGIN_INSTRUMENTS.md). Without this key the tool picks the earliest version that supports the manifest. |
| `requires`, `optional` | [Extension ports](PLUGIN_EXTENSIONS.md#ports) for ABI 0.3 and 0.5. Use these in place of `features`. |
| `features` | Optional list of the facilities the plugin uses. See [Block features](#block-features). |
| `unit` | Scalar plugins only. Up to 7 characters. `-` shows none. `Ohm` and `degC` appear as Ω and °C. |
| `decimals` | Scalar plugins only. 0 to 6, 3 if left out. |
| `revision` | Your own version number from 1. Raise it with every file you give away. |
| `params` | Up to 12 settings for a 0.2 block, a 0.3 or 0.5 extension or a 0.4 stream, four otherwise. Each has `label` (up to 15 characters), `default`, `min` and `max`. |
| `files` | The C files, relative to the folder. |

Texts are printable ASCII and appear in English in every language of the instrument.

| `source` | Input of the plugin |
| --- | --- |
| `dc_voltage`, `ac_voltage` | V |
| `dc_current`, `ac_current` | A |
| `resistance`, `capacitance` | Ω, F |
| `frequency` | Hz, the second reading of AC V and AC A |
| `temperature` | °C |
| `continuity` | Live Ω. With `indicator` in the features, return a cue code from 0 to 3. Invalid and stale inputs clear the cue. |
| `face` | A block plugin that prepares the DMM digit atlas |
| `scope_ch1`, `scope_ch2` | The preferred channel, with the other channel available through `dual` |
| `awg` | None: the plugin makes a table |

**The range of a setting decides its step.** On the instrument a value moves in the power of ten that splits the range
from `min` to `max` into 200 to 2000 steps, counted from `min`. A range of 0.1 to 100 moves by 0.1, one of 0 to
10,000,000 by 10,000. Choose a unit and a range that reach the values people need, or split a setting into a coarse and a
fine one, as `map` does. `osc-plugin.mjs info` prints the steps. A setting whose default and limits are whole numbers less than 20 apart, such as
a choice of 0, 1 or 2, moves in ones with Up and Down. Round it in the plugin.

### Stay within the limits

The instrument counts WebAssembly instructions and stops a call that takes too many: 2048 for a DMM plugin, 4096 for a
step of a Scope or generator plugin. That keeps the keys and the trace alive. The tool counts them in the same way and
prints the longest call.

- 512 samples share 4096 instructions. For a longer calculation, save your position and return `OSC_AGAIN`.
  A job can process a whole block over several calls, including the final block.
- Add up in a local variable and store the sum once after the loop. The compiler cannot keep a static variable in a
  register while it reads samples.
- Calculate tables and scale factors once, on `OSC_INPUT_FIRST`. If that takes long, spread it over several steps.
- Move data with `__builtin_memcpy` and `__builtin_memset`. Filling a row of 160 bytes takes about 170 instructions, all
  16 rows at once about 1500. Copying a row takes about 210, so 16 separate copies use most of a step.
- Draw rows as soon as they are known. The last block may hold a single sample or all 512, and the end of the job has to
  fit beside them.
- Leave some hundred instructions free. Another compiler version makes a slightly different program.
- `cvbs` shows a harder case: each step does what cannot wait, takes the cost off a budget and spends the rest on
  drawing.

One limit is known to the instrument alone: the interpreter looks for the end of a block the first time it is entered,
and a call may search through 32 KiB of code in total. Modules of the examples' size stay far below it. If the
instrument stops a large module with "block search limit exceeded", split its long functions.

`osc_math.h` has `osc_log`, `osc_exp`, `osc_pow`, `osc_sin` and `osc_cos` at about 110 instructions each, `osc_pow` at
210. `__builtin_sqrt`, `__builtin_fabs`, `__builtin_floor`, `__builtin_ceil` and `__builtin_rint` take one. There is no
C library.

### Try it on real signals

Save a record with **Analyze → Save waveform** on the instrument and give the file to `scope`. RAW and CSV files work,
also gzipped:

```bash
node sdk/plugins/osc-plugin.mjs scope sdk/plugins/examples/cvbs CAP00001.RAW --png video.png
```

The CSV must be the instrument's own, with its columns of codes. Data from elsewhere can be plain bytes, one a sample:

```bash
node sdk/plugins/osc-plugin.mjs scope PLUGIN.OPL samples.bin --rate 10e6 --volts-per-code 0.02 --volts-offset -2.56
```

`sine`, `pal`, `ntsc`, `pal-bars` and `ntsc-bars` in the place of a file are signals made by the tool.
The last two produce 75% colour bars. For example, try

```bash
node sdk/plugins/osc-plugin.mjs scope sdk/plugins/examples/colour pal-bars --png pal.png
```

`--samples`, `--rate`, `--noise` and
`--start` change them. Try a record of a few samples, one of 524,288, a flat line and the highest and lowest value of
every setting.

### Start from an example

1. Copy a folder from `sdk/plugins/examples` and give it a new `id` and `name`.
2. For CH2 change `source` to `scope_ch2`. The code stays the same.
3. Change the C file, then run `eval`, `scope` or `awg` on the folder. It is compiled each time.
4. Build the `.OPL` file and copy it to the instrument.

Try the extended profiles on a computer first.

```bash
node sdk/plugins/osc-plugin.mjs eval sdk/plugins/examples/continuity 49 50
node sdk/plugins/osc-plugin.mjs face sdk/plugins/examples/tubes --png tubes.png
node sdk/plugins/osc-plugin.mjs scope sdk/plugins/examples/map sine sine --set Records=1 --png records.png
node sdk/plugins/osc-plugin.mjs scope sdk/plugins/examples/mask sine sine --armed --set "Log 1bad 2all=2" --png mask.png
```

## Reference

[`abi.h`](../include/openosc/plugin/abi.h) is the full contract, with all constants and layouts. The firmware, the
plugins and the tool read this one file. [`osc_plugin.h`](../sdk/plugins/include/osc_plugin.h) adds the macros used
above.

### DMM: `osc_eval_v1`

`double osc_eval_v1(double x, double p0, double p1, double p2, double p3)`

It is called when the reading or a setting changes. Unused settings are 0. A result that is NaN or infinite shows as
`--`. The module has no memory, table or variables of its own that change.

### Block features

List only what a Scope plugin needs in `features`. For example, use `"features": ["dual", "key"]` to
receive both channels and the F3 event. ABI 0.2 blocks support all the features below.
ABI 0.4 streams support all of them except `ticks`.

| Feature | Behaviour |
| --- | --- |
| `dual` | When `OSC_CONTEXT_OTHER` is set, `osc_context()->other` contains the other channel at the same offsets. Convert it with `other_per_code` and `other_offset`. |
| `key` | `OSC_CONTEXT_KEY` on the first call after F3. |
| `reference` | Check `OSC_CONTEXT_REFERENCE` before using `ref_low` and `ref_high`. Each array has one code per column. |
| `video` | Offers a temporary capture at 2 ms/div or 500 µs/div with 512K on STM32 and 256K on GD32H737. ABI 0.4 also offers a [temporary clock profile](PLUGIN_STREAMS.md#capture-and-resource-ownership). Leaving restores the fields still set to the preset. |
| `ticks` | While waiting for a record, a single call at most every 250 ms with `OSC_INPUT_TICK` and no samples. Return `OSC_DONE`. |
| `hold` | Request `OSC_ACTION_HOLD` for the current record. |
| `log` | Request `OSC_ACTION_LOG` for the status and readouts. This is the only action a tick can request. |
| `save` | Request one of `OSC_ACTION_RAW`, `OSC_ACTION_CSV` or `OSC_ACTION_PNG`. |

Use `osc_param(i)` for settings 0 to 11. `osc_context()` supplies wrapping millisecond counters
`now_ms` and `record_ms`, the number of abandoned jobs in `dropped` and flags including `OSC_CONTEXT_HELD`.
Keep state across calls in static variables. Commit history only when the job finishes.

On the step returning `OSC_DONE`, call `osc_act(OSC_ACTION_LOG | OSC_ACTION_HOLD)` to request both actions.
The instrument honours requests only while the user has armed this view (`OSC_CONTEXT_ARMED`).
A request can be skipped while storage is busy or the record has changed. The view allows up to 20
captures at least five seconds apart and 2,000 log entries at least one second apart. While this view
is armed, the idle timer cannot switch the instrument off. Low battery protection remains active.
The firmware writes a CSV in `/openosc/LOGS`, up to 256 KiB per boot. No filenames come from the module.

### Scope, digit atlas and generator steps

`uint32_t osc_step_v1(uint32_t input_bytes)`

A job is one record, one table, one atlas or one idle event. Read `osc_input()`, write `osc_output()` and return

- `OSC_MORE`: the block is used up, call again with the next one,
- `OSC_AGAIN` for a Scope record in ABI 0.2 through 0.5 to continue on the same block,
- `osc_seek(index)` for a Scope record in ABI 0.2 through 0.5 to continue at that sample, anywhere before `total`,
- `OSC_DONE`: the job is finished, show the result. A plugin may finish before the last block,
- any other number: an error. The plugin is stopped and the number is shown.

| Field of `OscInput` | Meaning |
| --- | --- |
| `flags` | `OSC_INPUT_FIRST` starts a job. `OSC_INPUT_LAST` marks the last block. `OSC_MORE` is invalid there. `OSC_INPUT_AMPERES` means the scale is in amperes. |
| `sequence`, `step` | The number of the record, and of the call within the job from 0. |
| `samples`, `count` | The block: codes 0 to 255 and how many. 0 and 255 are the limits of the converter. |
| `offset`, `total` | The place of `samples[0]` in the record, and the record's length. |
| `channel`, `trigger` | 1 or 2, and the place of the trigger or `OSC_NO_TRIGGER`. |
| `sample_rate`, `seconds_per_div` | Samples per second and the time scale. |
| `volts_per_code`, `volts_offset` | `volts = volts_offset + code × volts_per_code`, probe included. Both are 0 on a channel without calibration. |
| `params` | The settings in the order of `plugin.json`. |
| `awg_min_points`, `awg_max_points` | The table lengths of this instrument: 2 to 1024 on the ZT703S, 20 to 255 on the ZT706S. |

| Output | Rules |
| --- | --- |
| `osc_stream_rows(first, count, format)` | ABI 0.4 only. Draw up to four 300-pixel rows. See [stream formats](PLUGIN_STREAMS.md#rows). |
| `osc_rows(first, count)` | ABI 0.1 and 0.2. Up to 16 rows of the picture a step, in any order. The picture has 160 × 120 pixels in RGB332: `OSC_RGB332(r, g, b)`. It starts black and appears when the job is done. |
| `osc_readout(label, value, decimals, unit)` | Up to two numbers. Labels up to 11 characters, units up to 7. NaN shows as `--`. |
| `osc_status(text)` | One line of up to 47 characters. Say here what is missing when there is no picture. |
| `codes`, `awg_count` | The generator's table: codes 0 to 4095. A table takes up to 256 steps. |

Numbers and the status keep the last value a step gave them. `rows` and `codes` keep their content from step to step. A
job can be dropped at any step, so start from nothing on `OSC_INPUT_FIRST`. Static variables live until the plugin is
disabled.

A Scope job must finish within 32,768 calls. An AWG or face job has up to 256 calls. For a generator table,
set `osc_request()->awg_rate` in the final step to suggest a rate in samples per second. Zero keeps the current rate.
The generator checks the rate when the user transfers the table.

For a digit atlas, `OSC_INPUT_FACE` is set. Write 160 × 120 intensity bytes with `osc_rows`. Draw 0 through
4 across the top and 5 through 9 below, in 32 × 60 cells. Each pixel is an opacity from 0 to 255. The instrument
applies the reading colour. Keep each digit distinct at every size and across all display palettes.

### The module

| Property | Rule |
| --- | --- |
| Format | WebAssembly 1.0 (MVP), up to 16 KiB, without imports, start function and custom sections |
| Exports | The function above, and `memory` for block plugins |
| Memory | One page of 64 KiB that cannot grow. Input at 16, context at 1024, events at 2048, requests at 3072, private data at 3088, output at 4096, replies at 6784, guest data and stack from 8192 |
| Stack | 8 KiB. Large arrays belong in static variables: a stack that overflows runs into them unnoticed |
| Counts | Up to 256 functions, 64 signatures, 64 globals, 256 functions called through pointers. A function has up to 16 parameters and 128 locals |

`osc-plugin.mjs` sets the compiler and linker options for all of this and checks the result with the instrument's rules.
With LLVM 22 it also asks the linker for the older memory order, because the new default puts the stack below the data.
Another language can be used if its compiler keeps to this table. The packager works on C files.

### The .OPL file

A header of 96 bytes, up to 12 settings of 40 bytes, then the module. `OscPackageHeader` and `OscPackageParam` in
`abi.h` give the fields. The CRC-32 covers everything except itself. It finds damaged files and tells nothing about who
made them.

### What a plugin can do to the instrument

The instrument supplies copies of the inputs and validates the results. Only the firmware opens files,
controls acquisition and transfers generator tables. The user switches on the generator. Use trusted
plugins and verify measurements with known inputs.

### SCPI

`PLUG:ID?` returns the enabled plugin's id in quotes or an empty string. `PLUG:COUN?` returns the number
of settings. Their indices start at 1. Read with `PLUG:PAR? 1` and write with `PLUG:PAR 1,2.5`.
`PLUG:CHAN?` and `PLUG:CHAN 2` read and select the Scope channel. A video plugin keeps the selected
channel while its picture is open. `PLUG:RES? 1` reads a scalar result or the first numeric readout.
Use index 2 for the other readout. Writes are refused while actions are armed. These commands cannot
select a file, start a plugin, configure autostart or grant permissions.

`PLUG:STAT?` returns the status string with embedded quotes doubled. `PLUG:EXEC "RESET"`
queues one message for an extension that declares `command`. See [desktop commands](SCPI_DESKTOP.md#plugins).
