# Plugins

A plugin is one `.OPL` file with a small program that OpenOSC runs in a sandbox. It can

- turn a DMM reading into another quantity, such as volts from a sensor into bar,
- analyse a Scope record and draw a picture with two numbers beside it,
- calculate a waveform for the generator.

> [!WARNING]
> OpenOSC is in active development. The plugin interface has version 0.1, and a later OpenOSC may need plugins to be
> built again. The five examples below have run on the processor of a ZT703S in a separate test program. The menus, the
> picture and the generator table have been checked with the code of both models on a computer. Enabling a plugin with
> the keys of the instrument, and anything on a ZT706S, has yet to be tried on hardware.

Plugins need the STM32 version of the ZT703S or ZT706S. The GD32H737 application is built without them.

* [Use a plugin](#use-a-plugin)
* [Write a plugin](#write-a-plugin)
* [Reference](#reference)

## Use a plugin

1. Open **Settings → Plugins** once to create the folder `/openosc/PLUGINS`.
2. Copy the `.OPL` file into it with the Recovery USB disk. Eject the disk and start the application.
3. Open **Settings → Plugins → File** and choose the plugin. The instrument reads and checks the file. Nothing runs yet.
4. Select **Enable** and confirm. The question names the plugin, its revision and its id.

**Enable** and **Send to generator** need a key pressed on the instrument itself. A key sent over USB or Wi-Fi is refused.

| Row | What it does |
| --- | --- |
| File | The files in the folder, up to 32. Names can have up to 63 characters. |
| Enable, Disable | Starts or stops the plugin. One plugin runs at a time. |
| View | The latest result. Press **MENU** to open the DMM or the picture. |
| Send to generator | For a waveform, in the place of **View**. Shows the number of points. |
| The plugin's settings | Up to four. Press **MENU** to edit. Left and Right change a value by one step, Up and Down by a larger one. The result follows while you edit. **F4** restores the old value. |
| Name, Input | The plugin's name and revision, and what it works on. |

After a restart, choose and enable the plugin again. Its settings return to the author's values.

### On the DMM

The plugin's name and result appear below the reading on all four DMM displays. The reading itself stays as it is. The
plugin uses the displayed value with HOLD and the temperature offset applied. While a [QC check](DMM_QC_CHECK.md) is on,
it takes the place of the plugin's result.

### On the Scope

**View** opens the picture. It shows one record at a time.

| Key | Action |
| --- | --- |
| HOLD | Freezes the record. A long record in RUN may be replaced before the plugin has read all of it. |
| F1 | Selects the next setting. The arrows change it. |
| F2 | **Full** fills the screen with the picture, **Fit** brings the numbers back. |
| F4 | One step back. |
| MENU | Returns to the plugin's rows. |

### On the generator

The table is calculated when the plugin is enabled and again after a changed setting. Turn the output off, then press
**Send to generator**. It loads the table as the **Arbitrary** waveform at the present sample rate and leaves the output
off. Check the level and the frequency, then turn the output on yourself.

### Examples

Build them with the [SDK](#set-up). Each is a starting point for your own.

| Plugin | Input | What it does |
| --- | --- | --- |
| [`pressure`](../sdk/plugins/examples/pressure) | DC V | Scales a sensor's voltage: 0.5 to 4.5 V becomes 0 to 10 bar. A voltage outside the input range gives no result. |
| [`ntc`](../sdk/plugins/examples/ntc) | Resistance | Temperature of an NTC thermistor from its resistance at 25 °C and its beta value. |
| [`map`](../sdk/plugins/examples/map) | CH1 | Colours the record by its level, one slice of time a row. Set **Row ms** and **Row plus us** to the period of the signal to see drift and glitches. |
| [`cvbs`](../sdk/plugins/examples/cvbs) | CH1 | A grey picture from composite video with PAL or NTSC timing, with the line and field rates. |
| [`harmonics`](../sdk/plugins/examples/harmonics) | Generator | One period of a sine with a harmonic of your choice added. |

`cvbs` needs 6 to 30 MS/s and a record of at least 22 ms. The field rate appears when the record holds two field syncs.
A record of 41 ms always does.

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
| `unit` | DMM plugins only: the unit of the result, up to 7 characters. `-` shows none. `Ohm` and `degC` appear as Ω and °C. |
| `decimals` | DMM plugins only: 0 to 6, 3 if left out. |
| `revision` | Your own version number from 1. Raise it with every file you give away. |
| `params` | Up to four settings, each with `label` (up to 15 characters), `default`, `min` and `max`. |
| `files` | The C files, relative to the folder. |

Texts are printable ASCII and appear in English in every language of the instrument.

| `source` | Input of the plugin |
| --- | --- |
| `dc_voltage`, `ac_voltage` | V |
| `dc_current`, `ac_current` | A |
| `resistance`, `capacitance` | Ω, F |
| `frequency` | Hz, the second reading of AC V and AC A |
| `temperature` | °C |
| `scope_ch1`, `scope_ch2` | The record of one channel |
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

- 512 samples share 4096 instructions, so 8 for each. A simple loop takes 10 to 20 a sample. Look at every second or
  fourth one, or handle eight at a time as a 64-bit number.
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

`sine`, `pal` and `ntsc` in the place of a file are signals made by the tool. `--samples`, `--rate`, `--noise` and
`--start` change them. Try a record of a few samples, one of 524,288, a flat line and the highest and lowest value of
every setting.

### Start from an example

1. Copy a folder from `sdk/plugins/examples` and give it a new `id` and `name`.
2. For CH2 change `source` to `scope_ch2`. The code stays the same.
3. Change the C file, then run `eval`, `scope` or `awg` on the folder. It is compiled each time.
4. Build the `.OPL` file and copy it to the instrument.

A plugin for two inputs at once, or one that sets up the instrument, is outside version 0.1.

## Reference

[`abi.h`](../include/openosc/plugin/abi.h) is the full contract, with all constants and layouts. The firmware, the
plugins and the tool read this one file. [`osc_plugin.h`](../sdk/plugins/include/osc_plugin.h) adds the macros used
above.

### DMM: `osc_eval_v1`

`double osc_eval_v1(double x, double p0, double p1, double p2, double p3)`

It is called when the reading or a setting changes. Unused settings are 0. A result that is NaN or infinite shows as
`--`. The module has no memory, table or variables of its own that change.

### Scope and generator: `osc_step_v1`

`uint32_t osc_step_v1(uint32_t input_bytes)`

A job is one record or one table. The plugin reads `osc_input()`, writes `osc_output()` and returns

- `OSC_MORE`: the block is used up, call again with the next one,
- `OSC_DONE`: the job is finished, show the result. A plugin may finish before the last block,
- any other number: an error. The plugin is stopped and the number is shown.

| Field of `OscInput` | Meaning |
| --- | --- |
| `flags` | `OSC_INPUT_FIRST`: a new job starts, forget the one before. `OSC_INPUT_LAST`: the last call, return `OSC_DONE`. `OSC_INPUT_AMPERES`: a current probe is set, so the scale below is in amperes. |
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
| `osc_rows(first, count)` | Up to 16 rows of the picture a step, in any order. The picture has 160 × 120 pixels in RGB332: `OSC_RGB332(r, g, b)`. It starts black and appears when the job is done. |
| `osc_readout(label, value, decimals, unit)` | Up to two numbers. Labels up to 11 characters, units up to 7. NaN shows as `--`. |
| `osc_status(text)` | One line of up to 47 characters. Say here what is missing when there is no picture. |
| `codes`, `awg_count` | The generator's table: codes 0 to 4095. A table takes up to 256 steps. |

Numbers and the status keep the last value a step gave them. `rows` and `codes` keep their content from step to step. A
job can be dropped at any step, so start from nothing on `OSC_INPUT_FIRST`. Static variables live until the plugin is
disabled.

### The module

| Property | Rule |
| --- | --- |
| Format | WebAssembly 1.0 (MVP), up to 16 KiB, without imports, start function and custom sections |
| Exports | The function above, and `memory` for Scope and generator plugins |
| Memory | One page of 64 KiB that cannot grow. Input at 16, output at 4096, the plugin's data and stack from 8192 |
| Stack | 8 KiB. Large arrays belong in static variables: a stack that overflows runs into them unnoticed |
| Counts | Up to 256 functions, 64 signatures, 64 globals, 256 functions called through pointers. A function has up to 16 parameters and 128 locals |

`osc-plugin.mjs` sets the compiler and linker options for all of this and checks the result with the instrument's rules.
With LLVM 22 it also asks the linker for the older memory order, because the new default puts the stack below the data.
Another language can be used if its compiler keeps to this table. The packager works on C files.

### The .OPL file

A header of 96 bytes, up to four settings of 40 bytes, then the module. `OscPackageHeader` and `OscPackageParam` in
`abi.h` give the fields. The CRC-32 covers everything except itself. It finds damaged files and tells nothing about who
made them.

### What a plugin can do to the instrument

A plugin has no way to reach files, settings, the network or the hardware. It sees its input and its own 64 KiB, and the
instrument checks what comes back. It cannot turn the generator on. A wrong plugin can still show a wrong number: check
it with a known input before you rely on it, and keep to the safety rules of the measurement itself.
