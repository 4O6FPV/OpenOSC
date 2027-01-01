# SCPI extensions for desktop clients

These commands work over USBTMC and the virtual COM port. The existing
`WAV:PRE?` and `WAV:DATA?` commands retain their per-channel interface.

## Channel numbering

SCPI channel numbers identify physical inputs. `CHAN1` is the input 1
connector and `CHAN2` is the input 2 connector. This applies to `CHANn`
commands and menus, trigger, waveform, measurement and decoder sources, and
the `CHANn` fields in replies. CH1 and CH2 in the command descriptions below
also mean inputs 1 and 2.

**Settings → Keys & tips → Scope shortcuts → Swap CH1/CH2** changes the
labels, colors and order of the channels in the Scope view. With the option
on, the screen labels input 1 as CH2 and input 2 as CH1, while SCPI numbering
stays the same. Clients that label channels the same way as the screen can
read `SYST:SET? "display.swap_channels"`. A reply of `true` means that
on-screen CH1 is `CHAN2` and on-screen CH2 is `CHAN1`.

[Menu controls](#menu-controls) take input numbers in row names such as
`VISIBLE1` and `CH1M1`. The choice names they return are the ones shown on
screen, so with the swap on, `"CH2"` stands for input 1. The index of a choice
depends on the `DISP:CONT` row:

| Row | Index with the swap on |
| --- | --- |
| `CURSORCHANNEL`, `MATHINPUT` | 0 is input 1, 1 is input 2, as with the swap off. |
| `COUNTERSOURCE` | 1 is input 1, 2 is input 2, as with the swap off. |
| `EYECHANNEL` | 0 is input 2, 1 is input 1. |
| `FFTSOURCE`, both channels on | 1 is input 2, 2 is input 1. |

With one channel on, index 1 of `FFTSOURCE` is that channel. The CH1 and CH2
elements of `ANAL:COL` set the colors of on-screen CH1 and CH2.

## Plugins

Use `PLUG:ID?` to identify the active package. An empty quoted string means none is running.
`PLUG:STAT?` returns status text in double quotes. A double quote inside the text appears twice.
Read numbers with `PLUG:RES? 1` or `PLUG:RES? 2`. An unavailable number gives error -230.
See the [plugin guide](PLUGINS.md#scpi) for channel and parameter controls.

An [extension](PLUGIN_EXTENSIONS.md) with the `command` port can receive a message such as
`PLUG:EXEC "RESET"`. Supply 1 to 63 printable ASCII characters inside single or double quotes.
Double the chosen delimiter to include it in the message. This queues a message for the plugin's next
available event. Its meaning and the status reply depend on the extension. A full queue, missing port or
armed session gives -221. Enabling a plugin, confirming [autostart](PLUGINS.md#start-a-plugin-at-power-on)
and granting actions require a key press on the instrument. Each startup begins with actions disabled.

In the Scope shortcut settings, `plugin` assigns the long press of F1–F4 to the active extension.
MATH has an extra choice while the active plugin offers a curve. Read `DISP:CONT? MATH` for its current
index and label. Decoder results can report `PLUGIN` and include extension packets in the CSV.
Decoder configuration queries still refer to the saved protocol. Selecting a built-in protocol ends the override.

## Capabilities

`SYST:CAP?` returns a CSV line of `KEY=value` fields. The fields identify the board
(`MODEL`), firmware version (`FW`), number of scope inputs (`CHAN`), maximum record
depth (`REC`), generator driver (`GEN`), DMM count class (`DMM`), and interleave
mode (`INTL`, `SEL` for selectable CH1 interleave or `AUTO` for timebase-driven
interleave). `PAR=1` indicates parallel measurements. `UPL=1` and `INST=1`
indicate firmware upload and installation over USB. Those commands require a USB
session even when the capability query is sent over Wi-Fi.

`DATA` and `CAL` are semicolon-separated lists. Data kinds include `WAVE`,
`ENV`, `VIEW`, `MEAS`, `TONE`, `SPEC`, `BODE`, and `DEC`. `CONT`, `MENU`, `LOOKS`,
and `BODECTL` advertise the menu, action, appearance, and Bode control commands.
`PROF` advertises `SYST:PROF?`.
Both models list `INT` for interleave offset calibration alongside `ZERO` and `GAIN`.
Clients should ignore keys and kinds they do not recognize.

## Identity and profile

By default, `*IDN?` keeps the original reply on USBTMC, USB CDC, Wi-Fi and
Bluetooth LE. The second field is the command profile, `DS1052` for the scope
or `XDM1041` for the DMM. Existing settings files keep this behaviour.

To read the board model (`ZT703S` or `ZT706S`) without changing the identity,
use the `MODEL` field of `SYST:CAP?`. To put the board model in `*IDN?` on
all connections, send `SYST:SET "usb.legacy_identity",OFF`. This setting is
saved. Send `SYST:SET "usb.legacy_identity",ON` to restore the default for
clients that infer the profile from `*IDN?`, including older OpenOSC Panel versions.

For new clients, check for `PROF` in the `DATA` list of `SYST:CAP?`. When
present, use `SYST:PROF?` to read the profile for unprefixed commands after
connecting and after each mode change. It returns `DS1052` or `XDM1041`
regardless of the identity setting. Earlier firmware reports the profile in
the second field of `*IDN?`. Use `SYST:MODE?` for the visible screen.

## Menu controls

Send `SYST:KEY HOLD+MODE` to press both keys together and open
[Recorder](RECORDER.md) on the main Scope or DMM screen. The command returns
error `-221` when the shortcut is unavailable, including in Remote mode, in
GEN and while a menu is open. While Recorder is open, `SYST:MODE?` reports
the active measurement source (`SCOP` or `DMM`). Exit Recorder before
changing instruments with `SYST:MODE`.

| Command | Result |
| --- | --- |
| `<menu>:CONT? <row>` | A choice replies with `index,"name"`. A number replies with its current integer value. |
| `<menu>:CONT:OPT? <row>[,<start>]` | One page of choice names as `total,count,"name",...`. The index starts at zero. For another page, add `count` to the previous `start`. |
| `<menu>:CONT <row>,<value>` | Commits an index or a number using the menu's limits and apply path. |
| `ANAL:ACT <action>` | Runs `CENTERCHANNELS`, `RESETPAN`, `TRIGGERMIDPOINT`, `ARMSINGLE`, `SAVECSV`, or `SAVERAW`. |
| `BODE:ACT <action>` | Runs `OPEN`, `RUN`, `STOP`, `SETUP`, `PLOT`, `RESULTS`, `SAVECSV`, or `EXIT`. |

Use `DISP` for the Display menu, `CHAN1` and `CHAN2` for the Channel menu,
`ACQ` for Acquisition, `MEAS` for Measurements, and `SYST:DMM` for the DMM.
Bode Setup uses `BODE:CONT`. Layouts and colors use `ANAL:LAY`, `SOUR:LAY`,
`SYST:DMM:LAY` and `ANAL:COL` in place of `<menu>:CONT` in the commands above.

Unavailable rows in the active SCPI profile and writes blocked by an active
instrument operation queue `-221`. A menu from an inactive profile queues
`-113`. For example, `SYST:DMM:CONT? RANGE` requires DMM mode or parallel
measurements.
A device that started without a working display refuses menu writes,
`ANAL:ACT` and `BODE:ACT` with `-221`. Menu queries remain available.
A capture-changing write gives back the issuing session's waveform lease before
applying the change. Other sessions retain their own leases.

Before a Bode sweep captures its first point, USBTMC and the current CDC or
Wireless Module session give back their waveform record leases. An interrupted
waveform block keeps its announced length and queues `-230`.

### Channel trace density

Use **Channel → Trace → Density** independently for each input. The default is
**Off**. For example, `CHAN1:CONT DENSITY,3` enables Phosphor on CH1.
`CHAN1:CONT? DENSITY` reports the selection. `CHAN1:CONT:OPT? DENSITY` lists
the options supported by the installed firmware.

| Index | Selection | What determines brightness |
| --- | --- | --- |
| 0 | Off | Ordinary trace |
| 1 | Colors | Repeated crossings over recent acquisitions, in heat colors |
| 2 | Mono | Repeated crossings over recent acquisitions, in one color |
| 3 | Phosphor | Samples per row within each column of the displayed record |
| 4 | Phosphor auto | Phosphor for dense signals, ordinary trace for resolved waveforms |
| 5 | Phosphor soft | A bell-shaped brightness profile around the local mean |

Phosphor works in Y-T and Y-T + FFT, including HOLD. Its brightest row in
each column uses the selected trace brightness. Use **Density color** for
the channel color or a custom swatch. In Phosphor and Phosphor auto, dense
vectors spread intensity to the adjacent pixel above and below within
the trace. Select Points to see only rows where samples landed. Soft
emphasizes the center of a band.

Zooming in to individual samples, selecting HD mean explicitly or enabling
frame averaging displays the corresponding ordinary trace. Phosphor uses
the current record independently of Persistence. The setting leaves raw
waveform transfers and measurements unchanged. Select Off before saving
a theme for firmware that predates these choices.

### Settings paths

| Command | Result |
| --- | --- |
| `SYST:SET? "path"` | The current setting as a JSON number, Boolean, or string. |
| `SYST:SET "path",value` | Applies one setting using the menu and `settings.json` validation. |
| `SYST:SET:KEYS? "path"[,start]` | `total,count` followed by the paths under a group or the choices for a setting. Start at zero and advance by `count`. Pass `""` to list all supported paths. |

For example, `SYST:SET "display.brightness",65` adjusts the backlight and
`SYST:SET:KEYS? "display.language"` lists languages supported by this build.

Use `SYST:SET:KEYS? "display.battery_color"` to list the available colors.
`SYST:SET "display.battery_color","cyan"` changes the voltage and percentage
text. Use `"default"` to restore the current screen's color. The battery icon
and low-battery warning retain their usual colors.

Under **Settings → Device → Power → Generator**, **1 kHz reference** drives the probe
compensation signal while Scope is active and the manual output is off. It defaults to
**On** on the ZT703S and **Off** on the ZT706S. These defaults also apply when a saved
file omits the setting. Use `SYST:SET "generator.reference_output",ON` to enable it.
`OUTP ON` takes priority. With the reference enabled, `OUTP OFF` returns to the
reference in Scope.

On the ZT706S, **Keep module powered** defaults to **Off**. With both outputs off,
the instrument removes power from the external generator module.
`SYST:SET "generator.keep_powered",ON` keeps it powered across output and mode
changes. Each cold start can briefly produce the module's own 1 kHz square wave
of about 5 V. See [ZT706S generator power](GENERATOR_SWEEP_BURST.md#zt706s-generator-power).
Both settings are saved on a normal shutdown or restart.

Changing `display.language` is available from the measurement screen or
Settings. It returns `-221` while an instrument panel such as Channel is open.
Changes to capture settings also return `-221` while a field is being edited
in Channel or Acquisition. In browse mode, the panel uses the new capture
settings for subsequent edits. Settings queries remain available when a device
started without a working display, and writes return `-221`.

## FFT and Bode data

| Command | Result |
| --- | --- |
| `WAV:SPEC?` | The spectrum shown by the scope's FFT, FFT overlay or [waterfall](SCOPE_WATERFALL.md) view. The payload begins with `revision,CHANn,bins,binHz,peakHz,voltsPerCode,window,averaged` and LF, followed by `bins` float32 magnitudes in ADC codes, starting at DC. |
| `WAV:SPEC:DIST?` | `revision,thd,harmonic,thdn,sinad,noise_dbfs,noise_vrms,band_hz,band_low_hz` for the same spectrum. See the distortion readout below. |
| `BODE:STAT?` | `state,points,measured,sweep`. States are `IDLE`, `RUN`, `DONE`, `STOPPED`, and `FAILED`. The sweep ID starts at zero and changes when a sweep starts, including sweeps started at the instrument. |
| `BODE:DATA?` | The same status fields and LF, followed by `measured` rows. Each row contains frequency in Hz, gain in dB, and phase in degrees as float32, then the point flags as uint32. |

Both data queries return IEEE 488.2 definite-length blocks. All numbers after the
ASCII header are little-endian. The trailing LF is outside the declared block.
The data queries share the waveform preview and measurement workspace. A busy
workspace returns `NAN` and queues `-200`. The snapshots remain stable while the
next acquisition or Bode point is processed and require no waveform record lease.

`WAV:SPEC?` returns `NAN` and queues `-221` until a usable FFT is displayed.
`CHANn` identifies the physical input. `binHz` is the frequency spacing,
`peakHz` is `NAN` when no peak was found, and `voltsPerCode` is zero when the
input has no calibration. The window is `RECT`, `HANN`, `HAMMING`, or
`BLACKMAN`. `averaged` counts the frames contributing to the displayed power mean,
up to the selected averaging count. Choose Off, 4, 16 or 64 in **Analyze → Display →
FFT → FFT averages**, or use `DISP:CONT FFTAVERAGE`. The selected count is stored
as `plot.fft.averages` in the theme when averaging is on. Changes to the FFT input
or view restart the mean. Repainting a held frame leaves the count unchanged.

Select **Analyze → Display → FFT → THD** or use `DISP:CONT FFTTHD` to change
the readout in **FFT** and **Y-T+FFT**.

| Value | Readout | Meaning |
| --- | --- | --- |
| 0 | Off | Hide the readout (default). |
| 1 | THD | RMS of the measured harmonics relative to the fundamental, in percent. The label shows which harmonics were measured, from H2 up to H5. |
| 2 | THD+N | RMS of harmonics, spurs and noise in the available audio band relative to the fundamental, in percent. |
| 3 | SINAD | The same measurement in dB, calculated as `−20 log10(THD+N / 100)` with THD+N in percent. |

THD+N and SINAD use FFT bins with centers between 20 Hz and 20 kHz, excluding
DC and the last FFT bin. The readout shows the first and last included centers,
rounded for display, for example `THD+N 0.97% 49.2Hz-20kHz`. The timebase and
decimation determine the spacing. With 2048 samples, a single FFT cannot resolve
20 Hz and cover the entire audio band at the same time. The window spreads energy
between bins, so a 50 or 60 Hz hum near the lower edge can read differently
with different windows and phases. Compare readings at the same settings.
The 8-bit input and the analog front end also contribute noise and distortion.

For a single steady sine, use Hann or Blackman and keep the signal clear of both
ADC rails. Rectangular requires a tone centered on a bin. Hamming supports THD
only for a resolved tone. THD+N and SINAD also require the fundamental inside
the measured band. A clipped capture or an unsuitable tone gives `--`. With no
resolved tone, these modes show the band's RMS level as `N` in dBV or dBu on those
scales and in dBFS otherwise. This includes any unresolved signals.

While THD, THD+N or SINAD has a value, small triangles over the FFT trace mark the
harmonics it includes, from H2 up to H5. THD+N and SINAD mark only those inside the
measured band. The markers are hidden while the harmonics are too close together on
the screen: zoom in on the FFT to see them. One without a free place among the labels
is left out.

The theme saves `plot.fft.thd` when enabled and adds `plot.fft.distortion` for
THD+N or SINAD. Older firmware reads these modes as THD.

`WAV:SPEC:DIST?` returns a CSV line even if the readout is off. Match `revision`
to `WAV:SPEC?` to compare the same FFT. Unavailable values are `NAN`, except
that `harmonic` is 0 when THD is unavailable. `thd` and `thdn` are percentages,
`harmonic` is the highest measured harmonic and `sinad` is in dB. `noise_dbfs`
and `noise_vrms` apply only when no tone is resolved. The latter requires a
calibrated input and gives RMS volts at the probe tip, or RMS amperes with a
[current probe](#current-probes). The last two fields are
the upper center frequency (`band_hz`) followed by the lower one (`band_low_hz`).

**Analyze → Display → FFT → FFT scale**, or `DISP:CONT FFTSCALE`, selects `0`
Linear, `1` dBFS, `2` dBV or `3` dBu. The three logarithmic scales share the same
trace and 80 dB span. Absolute levels use the calibration and probe ratio at
the probe tip. 0 dBV is 1 V RMS and 0 dBu is 0.7746 V RMS. An uncalibrated
input or a current probe reads in dBFS on these two scales. Linear shows a
current probe's peak in amperes (`Apk`). `WAV:SPEC?` returns ADC codes on every scale.

The footer estimates the level of an isolated peak tone from the power in
nearby bins, with a correction for the window's noise bandwidth. This reduces
the error between bins. Closely spaced tones can contribute to the same
reading. The rectangular window can still understate a tone between bins.

The theme stores `plot.fft.scale` as `linear` or `dbfs`. For dBV and dBu,
`scale` is `dbfs` and `scale_exact` is `dbv` or `dbu`. Older firmware keeps
the theme and opens in dBFS.

Send `DISP:CONT VIEW,5` to open the [eye diagram](EYE_DIAGRAM.md). Its controls use zero-based
indices. For example, `DISP:CONT EYECLOCK,0` selects clock recovery and `DISP:CONT EYEWINDOW,1`
shows two unit intervals. Read a selection with `DISP:CONT? EYECLOCK`. The diagram uses the
captured samples and does not change the waveform returned by `WAV:DATA?`.

The Bode flags use the same bits as the CSV.
The gain is valid when `flags & 0x3F7` is zero. Phase additionally requires
`flags & 0x08` to be zero. Bit `0x400` marks an average with fewer valid records
than requested.

## Scope calibration

### Read the current calibration

These queries read the profiles loaded at startup or updated since then. They work even when
`SYST:CAL:STAT?` returns `NONE,IDLE,NONE,0,0`. They leave acquisition, input settings and calibration
files unchanged. During `REVIEW`, `SYST:CAL:STAT?` shows the proposed gain and `SYST:CAL:GAIN?`
continues to report the stored value until you save the new one.

| Query | Result |
| --- | --- |
| `SYST:CAL:GAIN? <ch>,<V/div>` | `gain,enabled` for channel 1 or 2. The stored factor is 1 for an unmeasured range. When `enabled` is 1, the profile applies to both channels and all ranges. **Use factory gain** sets it to 0 and keeps the stored factors. |
| `SYST:CAL:ZERO?` | `HARD` for hardware zero, `SOFT` for software zero or `FACT` for factory zero. Hardware zero takes precedence when both user profiles are enabled. |

Use the range at the instrument input, excluding the probe multiplier. The supported ranges are
20, 40, 50, 100, 200 and 500 mV/div and 1, 2, 2.5, 5 and 10 V/div. An invalid channel or range
returns `NAN` and queues `-222` for `SYST:ERR?`.

For example, `SYST:CAL:GAIN? 2,500mV` and `SYST:CAL:GAIN? 2,0.5` read the same CH2 range, even if
CH2 is off. A reply of `0.98750001,0` means the instrument retains that factor and uses factory gain.

### Run a calibration

The following commands run the procedures from Settings > Device > Scope calibration. The client asks the
user to prepare the inputs before starting. The instrument shows the regular calibration progress and
outcome. Use `SYST:CAL:ABOR` to cancel from the client. The gain progress panel also has a Cancel row.
See [Calibration](https://github.com/bve/OpenOSC/wiki/Calibration).

Start from the oscilloscope measurement screen. A start returns `-221` if a menu or panel is open, a
`SYST:KEY` press is in progress, or the instrument is calibrating, running Auto Setup or a Bode sweep,
in USB Remote, shutting down, or entering Recovery. Scope settings are refused during zero or gain
calibration. `*OPC?` waits for zero and interleave calibration. When gain calibration reaches `WAIT`,
`REVIEW`, or `RETRY`, `*OPC?` can complete while the instrument waits for the client.

| Command | Result |
| --- | --- |
| `SYST:CAL:ZERO HARD\|SOFT` | Hardware zero (both inputs grounded) or software zero (both disconnected). About 15 to 60 s. |
| `SYST:CAL:GAIN <ch>,<V/div>,<V>` | Gain of one range: channel 1 or 2, the V/div at the input (20 mV to 10 V, the probe not included) and the reference at the probe tip (up to 400 V; units such as `mV` accepted). `-221` without a factory calibration. The span must be 40 to 110 codes (`-222`). It measures the grounded tip first, then waits (`WAIT`). |
| `SYST:CAL:GAIN:PROC` | `WAIT`: the reference is on the tip, measure it (then `REVIEW` with the proposed gain). `RETRY`: the ground reading was refused, measure the ground again. `-221` in any other step. |
| `SYST:CAL:GAIN:SAVE` | Keep the reviewed gain (`REVIEW` only, else `-221`). `SYST:CAL:ABOR` drops it. |
| `SYST:CAL:INT` | Measure interleave offset with CH1 grounded and interleaving in RUN, CH2 off, and Auto trigger. ZT706S measures at 280 MHz and saves a single service offset. ZT703S saves an offset for the current timing. |
| `SYST:CAL:ABOR` | Cancels a running calibration; nothing running, or only its restore of the settings left: no effect. |
| `SYST:CAL:STAT?` | `kind,state,result,percent,run[,a,b,c]` for the last calibration started, also from the menu (`NONE` since power-on). `run` counts the calibrations begun since power-on (also a zero the meter refused itself, which then shows its reason): a client compares it with the value before its start to tell its run from the last one. `kind`: `NONE`, `HZERO`, `SZERO`, `GAIN`, `INT`. `state`: `IDLE`, `RUN`, or for a gain `WAIT`, `REVIEW` and `RETRY`. `result` while running: `RUN`; for zero and gain then `COMPLETE`, `BUSY` (refused: another operation), `CANCELLED`, `INPUT` (the input was not as asked), `UNCALIBRATED`, `TIMEOUT`, `IO`, `HARDWARE`, `RESTORE`, `SHADOWED` (hardware zero in force: software zero refused); for `INT` `MEASURED`, `NOTQUIET`, `RANGE`, `TIMEOUT`, `INTERRUPTED`, `CANCELLED`, `SAVE`, `CLIPPED`. Gain in `REVIEW` or `COMPLETE` adds the proposed gain, the gain in force before and the span in codes; `INT` `MEASURED` or `NOTQUIET` adds the offset and spread in codes and the core clock in MHz. |

## Waveform transfer

| Command | Result |
| --- | --- |
| `WAV:FRAM?` | Fetch the enabled, calibrated channels from one acquisition. Uses the session's `WAV:STAR`, `WAV:STOP`, `WAV:POIN` and `WAV:POIN:MODE` settings. |
| `WAV:VIEW? [buckets]` | Fetch a min/max preview of the window selected by `WAV:STAR` and `WAV:STOP`. The default is 320 buckets. The range is 100 to 1024. |
| `WAV:POIN:MODE STR` | Send every stride-th sample when `WAV:POIN` is nonzero. This is the default. |
| `WAV:POIN:MODE PEAK` | Send the minimum and maximum of each bucket when `WAV:POIN` is nonzero. The bucket size is the stride used by `STR`. A narrow pulse within a bucket contributes to its extrema. |
| `WAV:POIN:MODE MEAN` | Send the minimum, maximum and HD mean of every bucket for `WAV:DATA?` and `WAV:FRAM?`. Uses the same buckets as `PEAK`. |
| `WAV:POIN:MODE?` | Read the session's selection (`STR`, `PEAK` or `MEAN`). With `WAV:POIN 0`, data and frame queries send raw samples in all three modes. |
| `WAV:ENV? [buckets]` | Fetch min/max pairs for the entire acquisition. The default is 1500 buckets. The valid range is 100 to 524288. Leaves the session's waveform settings unchanged. |

`WAV:FRAM?`, `WAV:VIEW?` and `WAV:ENV?` return an IEEE 488.2 definite-length block
with a nine-digit size field. The payload begins with an ASCII line
`sequence,channel_count`. The next line for each included channel is
`CHANn,<preamble>`, where the preamble describes that channel's payload.
All these lines end in LF. The channel data follows in the same order as
the preambles. A final LF terminates the block and is outside its payload.

The preamble's point count gives the number of samples for type 0 or buckets
for types 1 and 2. The last bucket may contain fewer samples.

| Preamble type | Bytes per point | Layout in transmission order |
| --- | --- | --- |
| 0 | 1 | Unsigned sample byte |
| 1 | 2 | Unsigned minimum and maximum bytes |
| 2 | 4 | Unsigned minimum and maximum bytes, then a signed 16-bit little-endian mean in ADC codes × 256 |

Subtract 128 from each unsigned byte to get a signed ADC code. The mean already
uses signed codes. Divide it by 256 before applying the same vertical scaling.
The instrument sums every corrected sample in the bucket, multiplies the sum by
256 and divides by the actual sample count, truncating toward zero as in HD mean
on the display. The selected sample window and point count determine the buckets.
The time origin marks the first sample of the first bucket.
`WAV:VIEW?` and `WAV:ENV?` always use type 1.

For example, set `WAV:POIN 300` and `WAV:POIN:MODE MEAN`, then read `WAV:FRAM?`.
In Python, decode each channel's binary payload with
`struct.iter_unpack("<BBh", payload)`. Each tuple gives the minimum byte, maximum
byte and signed mean.

In RUN, each frame, preview or envelope query waits for a fresh acquisition.
The instrument allows one second plus the configured record duration and the
larger of one second or a quarter of that duration. Set the host read timeout
above this limit, which can reach 251 seconds at the slowest timebase.
If no new record arrives in time, the reply is `NAN` and the error queue reports `-230`.
In HOLD or after a completed Single, each query returns the held record.

When a panel action needs the memory of a record held by a client, the
instrument releases that record. A query that tries to continue the old
snapshot (for example, `WAV:DATA?` after `WAV:PRE?`) returns `NAN` and queues
`-230` once. An interrupted `WAV:MEAS?` or `WAV:TONE?` also returns `NAN` and queues `-230`.
A fully buffered block stays valid. If a block still needs samples from the
released record, the instrument pads the remaining data with zeros to the
announced length and queues `-230`. The next query can read a new record
without a second error for the interrupted block.

Check `SYST:ERR?` after each block and drain the queue until it returns zero.
On `-230`, discard the affected data and request a fresh `WAV:FRAM?` or start
again with `WAV:SNAP`. For live display, use a bounded point count such as
`WAV:POIN 300`. This limits the time the client spends reading the remainder
of an interrupted block, especially over Wi-Fi.

Auto Setup keeps its trial records private, so frame queries may wait or
time out until it finishes.

`WAV:VIEW?` prepares the min/max pairs in a small buffer and releases the source record
before the client finishes reading the block. This lets the scope continue acquiring over
a slow connection. The preview has its own bucket count and leaves the session's other
waveform settings in place. The record is released after staging, so use `WAV:FRAM?` to
read measurements or raw samples tied to the frame just received. A preview uses the
workspace shared with `WAV:MEAS?` and `WAV:TONE?`, and a busy workspace yields `NAN` with `-200`.

## Wireless Module commands

`SYST:WIRE:STAT?` reports the GPIO link to the Wireless Module. The comma-separated fields
are baud (0 when the link is off), transactions, accepted replies,
missing replies, interrupted transactions, DMA faults, stream requests, stream output
bytes, legacy exchange output bytes, SCPI input bytes, speed fallbacks, full request
retries, aborted SCPI sessions, requests missing from the module's reply cache,
streams saved for retry after a rate change, and confirmations requested at 500 kbaud before replay.
Counters accumulate since the instrument started.

`SYST:WIRE:BUZZ <frequency_hz>,<duration_ms>[,<frequency_hz>,<duration_ms>...]` queues a melody on GPIO1 of a supported Wireless Module. An active link is required. Each melody contains up to 16 notes or rests. Frequencies are integers from 100 to 8000 Hz, with `0` for a rest. Durations are integers from 10 to 5000 ms. A new melody replaces the current one, and `SYST:WIRE:BUZZ:STOP` stops it. The module uses **Settings → Wireless Module → Beeper → Duty** (25% by default) and plays the frequencies as given. **Tone pitch** applies only to the instrument’s own tones on the ZT703S.

`SYST:WIRE:BUZZ?` returns `available,playing` as two `0` or `1` values from the latest link status. A rest and a held diode-test tone both count as playback. Automatic playback can resume after `SYST:WIRE:BUZZ:STOP` while the probes stay shorted. The instrument returns `0,0` when the link is off or the module firmware lacks buzzer support.

```text
SYST:WIRE:BUZZ 440,180,0,60,659,220,880,380
```

`SYST:WIRE:RSSI?` returns the latest Wi-Fi and BLE receive levels in dBm, then the number of
clients associated with the module in Access Point mode. In Station mode the Wi-Fi level is
from the joined access point. In Access Point mode it is the weakest measured client.
An unavailable level reads `NAN`. With the Wireless Module link off or unavailable,
the reply is `NAN,NAN,0`. The client count is `0` outside Access Point mode.

## Grouped scope queries

`ACQ:STAT?` and `ACQ:SETT?` return the following individual query replies in one line,
separated by `|`. Commas within a field retain their original meaning. A field that is
currently unavailable reads `NAN` without adding an error to the queue.

| Query | Fields in reply order |
|---|---|
| `ACQ:STAT?` | `TRIG:STAT?`, `TRIG:SWE?`, `ACQ:SRAT?`, `ACQ:INT:STAT?`, `ACQ:PROG?`, `CHAN1:FCNT?`, `CHAN2:FCNT?`, `MEAS:FCNT:QUAL?`, `SYST:REM?` |
| `ACQ:SETT?` | `TIM:SCAL?`, `TIM:OFFS?`, `TRIG:EDGE:SOUR?`, `TRIG:EDGE:SLOP?`, `TRIG:EDGE:LEV?`, `TRIG:EDGE:NREJ?`, `TRIG:POS?`, `ACQ:MDEP?`, `ACQ:ROLL?`, `ACQ:INT?`, then `DISP?`, `COUP?`, `PROB?`, `SCAL?`, `OFFS?` for CHAN1 and again for CHAN2, then `TRIG:MODE?`, `TRIG:WHEN?`, `TRIG:TIME:LOW?`, `TRIG:TIME:UPP?`, `TRIG:LEV:LOW?`, `TRIG:LEV:HIGH?`, then `UNIT?` for CHAN1 and CHAN2 |

Read video settings separately with `TRIG:VID:STAN?`, `TRIG:VID:SYNC?` and `TRIG:VID:LINE?`, and the
trigger holdoff with `TRIG:HOLD?`.

## Current probes

`CHAN<n>:UNIT VOLT|AMP` sets the probe type of a channel, as **Type** in the channel menu does.
`CHAN<n>:UNIT?` reads `VOLT` or `AMP`. For `AMP`, `CHAN<n>:PROB` takes the current probe ratios
in amperes per volt: `10` (100 mV/A), `100` (10 mV/A) and `1000` (1 mV/A).

Each channel saves its voltage probe ratio and current clamp sensitivity separately.
Switching back restores the last value for that type. For example, switching a 1:1 probe
to `AMP`, choosing 10 mV/A and returning to `VOLT` restores 1:1. The next switch to
`AMP` restores 10 mV/A. When the channel has no saved value for the new type, it keeps
the active ratio if it matches a preset or uses the first preset (1:1 or 100 mV/A).

On a channel set to `AMP`, the channel's values are in amperes: `CHAN<n>:SCAL`, `RANG` and
`OFFS`, the trigger levels of that source, the `DEC:` thresholds and hysteresis of its lines and
the waveform data. These commands then accept `A`, `MA` and `UA`, and refuse `V`, `MV` and `UV`.
A number without a unit is in amperes. Replies keep their field names: on such a channel the
`WAV:MEAS?` fields named `_V` are in amperes, `voltsPerCode` in `WAV:SPEC?` and the gain in
`WAV:PRE?` are amperes per code.

A new `CHAN<n>:PROB` on such a channel also converts the record on show in HOLD, after a completed
Single and while Normal or Single waits for a trigger. The next `WAV:` queries of a held record and
the files saved from it use the new ratio. The samples stay as they were captured.

> [!NOTE]
> OpenOSC Panel v0.57.0 does not request `CHAN<n>:UNIT`. It labels a channel set to `AMP` with `V` and `mV`
> while the numbers are in amperes: `2 V` in the Panel is 2 A. Check **Type** on the instrument.

The Bode analyzer, gain calibration and channel match measure
volts and refuse a current probe.

## Scope, DMM and generator together

`SYST:PAR ON` serves the scope, the DMM and the generator in one session. The mode is off
by default and turns off again with `SYST:PAR OFF`. `SYST:PAR?` reads `1` or `0`. A device
that cannot take the change answers `-221` and keeps its state. Turning it off while it is
already off is always accepted.

| Commands | Off | On |
| --- | --- | --- |
| Scope commands (`TIM:`, `TRIG:`, `CHAN<n>:`, `ACQ:`, `WAV:`, `RUN`, `STOP`, `SING`, ...) | Scope profile only | Either profile |
| `SYST:DMM:...` | DMM profile only | Either profile |
| `DMM:<command>`, for example `DMM:CONF:VOLT:DC`, `DMM:MEAS?`, `DMM:READ?`, `DMM:FUNC?`, `DMM:AUTO`, `DMM:RANG 2` | DMM profile only | Either profile |
| Unprefixed DMM profile commands (`CONF:...`, `MEAS?`, `READ?`, `FUNC?`, `AUTO`, `RANG`, ...) | DMM profile only | DMM profile only |
| Generator, files, decoder and other `SYST:` commands | Either profile | Either profile |

`DMM:` takes every DMM profile command except `SYST:DMM:...`, which needs no prefix.
An unknown `DMM:` command answers `-113`. Use `DMM:AUTO` for the DMM's automatic range and
`AUToscale` for the scope's Auto Setup. In the scope profile `AUTO` is the short form of
`AUToscale`. In the DMM profile it selects the DMM's automatic range, as it always has.

Under **Analyze → Display → Grid → Trigger lines**, select **F3 only**
(`DISP:CONT TRIGGERLINES,1`) to show the dashed level and time lines only
while the Trigger card is selected. Both edge markers stay visible.
**Always on** (`DISP:CONT TRIGGERLINES,0`) is the default.

`DISP:CONT DELAYLABEL,1` selects **Auto** (default) under **Analyze → Display →
Zoom & pan → Delay label (D)**. It shows **D** only when the trace is panned.
Use `DISP:CONT DELAYLABEL,0` to hide the label or `DISP:CONT DELAYLABEL,2` to
keep it visible at zero offset. Changing the label leaves the pan and trigger
positions unchanged.

Enable **Analyze → Display → Cursor settings → F4 pairs A/B** or send
`DISP:CONT PAIREDCURSORS,1` to switch between A and B with F4 when both axes
are enabled. Left/Right move the selected time cursor (frequency in FFT).
Up/Down move its level cursor. With only one axis enabled, F4 still switches
between its two lines. The default (`DISP:CONT PAIREDCURSORS,0`) cycles through
each visible line separately.

Switching the cursors on opens a footer page with the value at each line: time
(frequency in FFT) at A and B, level at a and b. The plot keeps the differences.
Zero time is the trigger, or the newest point in Roll. REL turns the footer's pages.

In **Settings → Keys & tips → Scope shortcuts**, choose what holding F1, F2, F3 or F4 does on the
waveform screen. The defaults are Probe / MATH, Home view, Pretrigger + Level 50%, and Cursor settings.
For example, `SYST:SET "scope.keys.f1_hold","coupling"` lets you hold F1 to toggle AC/DC on the selected
channel. In HOLD the change applies on the next RUN. With MATH selected, the shortcut opens MATH settings.
Use `SYST:SET:KEYS? "scope.keys.f1_hold"` to list available actions. All four keys accept the same names.
`"recorder"` opens the [Recorder](RECORDER.md), as **HOLD + MODE** does. `"decoder"` opens the
**Analyze → Protocol decoder** menu, and F4 returns to the waveform.
Firmware up to v0.24.5 reads `"decoder"` as the default action of that key and keeps the other settings.

To change channel settings with a single press, enable **Settings → Keys & tips →
Scope shortcuts → MENU cycles channel settings** (`SYST:SET "scope.keys.channel_menu_cycle",ON`).
In the Channel menu, tap MENU to switch channels, toggle AC/DC coupling or cycle
the probe ratio through 1:1, 10:1 and 100:1. **Enabled** toggles in either mode.
Press **F2** for the full probe list. The arrow keys keep their usual functions.
Use `OFF` to restore the default MENU behaviour of opening the choice list.

By default, scope Auto Setup can move each channel's vertical 0 V reference to centre its waveform.
`SYST:SET "scope.keys.keep_offset",ON` keeps the vertical 0 V position set for each channel while Auto Setup
chooses V/div and time/div. This is **Keep 0 V** under **Settings → Keys & tips → Scope shortcuts →
AUTO vertical offset**. Use `OFF` to restore the default **Auto** behaviour.
With 0 V at or beyond a grid edge, part of a waveform may stay outside the visible plot.

The V/div arrow keys step through 20 mV, 50 mV, 100 mV, 200 mV, 500 mV, 1 V, 2 V, 5 V and 10 V
per division before the probe ratio. From 40 mV or 2.5 V they move to the neighbouring range in that
sequence. To also stop at 40 mV and 2.5 V, set **Settings → Keys & tips → Scope shortcuts →
V/div steps** to **All** (`SYST:SET "scope.keys.all_scale_steps",ON`). `CHAN:SCAL`, Auto Setup and the
Channel menu accept every range in either setting.

The profile is the one in force when parallel mode turns on. `SYST:PROF?` keeps reporting
it (`DS1052` or `XDM1041`), and the unprefixed commands keep following it. A new session on
the same device gets the same profile. While parallel mode is on, `SYST:MODE` changes only
the screen and keeps the session. After `SYST:PAR OFF` the profile follows the selected
measurement again. If that measurement differs from the profile, USB reconnects as it does
after `SYST:MODE`. Wi-Fi and Bluetooth LE SCPI keep their sessions through both commands.
On the ZT703S, activating parallel mode from the DMM profile can also
cause USB to re-enumerate as the scope powers up. After reconnecting, check `SYST:PAR?`
before sending the command again.

Set the generator with `SOUR:FUNC` and `SOUR:FREQ`. Use `OUTP ON` and `OUTP OFF` to
control its output independently of the measurement modes.

On the ZT703S, `SOUR:FUNC:MODE?` reports the selected [generator program](GENERATOR_SWEEP_BURST.md).
The replies are `CONT` (continuous), `LIN` (linear sweep), `LOG` (logarithmic sweep) and
`BURS` (repeating burst). Select the program on the instrument. The ZT706S returns
`-241` for this query. During a sweep, `SOUR:FREQ?` returns the most recently displayed
timer frequency while running, or the first endpoint while stopped. Setting
`SOUR:FREQ` exits a sweep and sets the carrier frequency in a burst. Selecting
`SOUR:FUNC ARB` cancels either program.

A DMM command that starts an operation (a function, `AUTO` or a range) holds the next
command of its session until the operation ends, up to 8 seconds. `*OPC?`, `*OPC` and
`*WAI` wait for any operation in progress, a generator command and a running `SING`. Each
of these waits holds only the session that issued it. Acquisition and the other session
continue. To read frames while the DMM changes function, use USBTMC for the scope and the
virtual COM port for the DMM and the generator. You can also poll instead of waiting:
`TRIG:STAT?` or `ACQ:FRAM?` for the scope, and the sequence field of `SYST:DMM:RES?` for
the DMM.

## Single-frequency measurements

Use `WAV:TONE? <frequency>` to measure one point of a client-controlled sweep.
For example, `WAV:TONE? 1000` and `WAV:TONE? 1kHz` fit a 1 kHz tone. Look for
`TONE` in the `DATA` field of `SYST:CAP?` before using the query.

Enable both channels and turn off roll and CH1 interleaving. After the signal
settles, send `WAV:SNAP` to release the previous record. In RUN the next query
requests a fresh record. In HOLD it reads the held record. `WAV:TONE?` uses the
same record as `WAV:SEQ?` and runs the Bode Hann-windowed fit over all sample pairs.
Source selection, START, STOP and point reduction do not affect the fit. The
query leaves the generator, ranges and acquisition settings unchanged.

The reply is one CSV line in this order.

```text
sequence,gain_dB,phase_deg,ch1_Vpp,flags,ch1_peak_codes,ch2_peak_codes
```

Gain and phase describe CH2 relative to CH1. The voltage includes the probe
factor. Each peak is the largest absolute excursion from the channel's weighted
mean in ADC codes, useful for choosing the next range even after clipping.

The decimal flags follow the [Bode flags](#fft-and-bode-data). A clipped input
(1 or 2), weak reference (4) or absent tone (512) gives `NAN` for gain and
phase. Weak CH2 (8) suppresses phase. A frequency above 45% of the sample rate
(16), fewer than three cycles (32), an unusable paired record (64) or missing
calibration (128) gives `NAN` for all measurements while preserving sequence
and flags. A nonpositive frequency returns a single `NAN` and queues `-222`.
The query shares the time limits and analysis workspace of `WAV:MEAS?`.

## Measurements

`WAV:MEAS? SCR` computes measurements for the sample window selected by
`WAV:STAR` and `WAV:STOP`, using the scope's screen-resolution algorithm.
This is also the default for `WAV:MEAS?`. Set both indices to match the
desired view. `SCR` reduces that window to as many columns as the active
Scope plot has: 300 on the stock layout, 291 with the square grid, fewer on
compact layouts, and 300 until a waveform has been drawn. The width is taken
when the query starts, so a layout or grid change during the query does not
affect its result. `WAV:MEAS? REC` computes across the entire record. The
selected channel is `WAV:SOUR`. Both modes use the session's leased frame.
Use `WAV:SNAP` before a standalone measurement query to request a new
acquisition in RUN.

The reply contains these comma-separated fields in order.

```text
frequency_Hz,peak_to_peak_V,rms_V,period_s,mean_V,min_V,max_V,ac_rms_V,duty_pct,
rising_edges,reserved,counter_Hz,amplitude_V,top_V,bottom_V,clipped,frequency_source
```

Unavailable numeric values, including the reserved field, are `NAN`.
`clipped` is 0 or 1. `frequency_source` is `NONE`, `EDGE`, `SPEC`, `CNT` or `CNT?`.
`counter_Hz` is the latest settled hardware counter value.

`CNT` and `CNT?` appear only with **Analyze → Measurements → Short window f/T** set to
**From the counter**. With it, a measurement window that holds fewer than four periods of the
settled count takes `frequency_Hz` and `period_s` from that count, when the record has no
frequency of its own. The count must be of the record's moment: it must not begin more than 0.5 s
after the record, so a held record of an earlier moment stays `NAN`, and it must be the current one
or have ended up to 3 s before the record. A count stays current for its own length plus 0.5 s after
it ends, by when the next one is due. `CNT?` (`~` on the screen) marks a window with less than one
period of the signal, a count that is not Clean (Filtered or Unverified) and one that is no longer
current. `duty_pct` never comes from the count. With the setting Off, the reply never contains `CNT`.

## Multimeter voltage warning

| Command | Units and choices |
| --- | --- |
| `SYST:DMM:CONT[?] WARNING` | `0` Off, `1` On |
| `SYST:DMM:CONT[?] WARNDC` | DC threshold in V, 10 to 250 |
| `SYST:DMM:CONT[?] WARNAC` | AC threshold in V, 10 to 250 |
| `SYST:DMM:CONT[?] WARNCOLOR` | `0` Default, then the 16 named colors (`SYST:DMM:CONT:OPT? WARNCOLOR`) |

These set the same values as **Measurement → Alerts → Voltage warning**. The warning is enabled by
default at 60 V DC and 30 V AC. In V DC or V AC, the yellow triangle appears when the magnitude
reaches the threshold and clears below 95% of that threshold. OpenOSC HOLD and REL still use
the live, absolute reading for the warning. An overload or the meter's own HOLD also shows the
triangle in V and mV, as does the meter's own REL in V. A blank reading in the same function or
a stale link retains the previous warning. The triangle keeps its colors in every theme. **Reading
color** also changes the digits and their unit while the warning is active. **Default** uses the
colors from the current appearance.

The warning depends on the selected measurement function and data reported by the meter. Use a
suitable measurement procedure to verify the absence of voltage.

## Multimeter 4-20 mA current loop

| Command | Units and choices |
| --- | --- |
| `SYST:DMM:CONT[?] LOOPPRESET` | `0` Custom, then the 11 presets (`SYST:DMM:CONT:OPT? LOOPPRESET`) |
| `SYST:DMM:CONT[?] LOOPLOW` | Value at 4 mA (0 mA with a 0-20 mA input), in tenths, -1000000 to 1000000 |
| `SYST:DMM:CONT[?] LOOPHIGH` | Value at 20 mA, in tenths, -1000000 to 1000000 |
| `SYST:DMM:CONT[?] LOOPUNIT` | `0` Auto, then `%`, `°F`, `°C`, `psi`, `bar`, `Pa`, `kPa`, `"WC`, `CFM`, `GPM`, `ppm`, `%RH`, `Hz`, `A`, `kW` |
| `SYST:DMM:CONT[?] LOOPRES` | `0` 0.1, `1` whole units |
| `SYST:DMM:CONT[?] LOOPINPUT` | `0` 4-20 mA, `1` 0-20 mA |
| `SYST:DMM:CONT[?] LOOPXFER` | `0` Linear, `1` Square root |
| `SYST:DMM:CONT[?] LOOPNAMUR` | `0` Off, `1` On (NAMUR NE43 FAULT LO and FAULT HI) |
| `SYST:DMM:CONT[?] LOOPDIGITS` | `0` mA, `1` the scaled value in the large digits |
| `SYST:DMM:CONT LOOPRESET` | Every row back to its default |

Use `CONF:LOOP` to select the loop view. `FUNC?` returns `"LOOP"`. The first field of
`SYST:DMM:RES?` is `14` in loop mode. Codes 0–12 keep their previous meanings and `13`
still means an unknown function. The measured current is in amperes.
The settings match [Measurement → 4-20 mA loop](DMM_CURRENT_LOOP.md).

## Multimeter current clamp

| Command | Units and choices |
| --- | --- |
| `SYST:DMM:CONT[?] CLAMP` | `0` Off, `1` 100 mV/A, `2` 10 mV/A, `3` 1 mV/A |

This is **Measurement → [Current clamp](DMM_CURRENT_CLAMP.md)**. While a scale is selected, the
V and mV functions report amperes:

- `MEAS?`, `READ?`, `SYST:DMM:RES?` and `SYST:DMM:STAT?` give the current.
- `FUNC?` returns `"CURR"` or `"CURR AC"`, and the first field of `SYST:DMM:RES?` is `6` or `7`.
- `SYST:DMM:RANG:LIST?` lists the full scales of the voltage ranges in amperes. `RANG` takes the
  same indexes as without a clamp.

Select the input with `CONF:VOLT:DC`, `CONF:VOLT:AC`, `CONF:MVOL:DC` or `CONF:MVOL:AC`. The `CONF:CURR`
and `CONF:MCUR` commands still select the meter's own current inputs. Send `SYST:DMM:CONT CLAMP,0` to read volts again.

## Multimeter dBm reference

| Command | Units and choices |
| --- | --- |
| `SYST:DMM:CONT[?] DBMREF` | `0` 4 Ω, `1` 8 Ω, `2` 16 Ω, `3` 32 Ω, `4` 50 Ω (default), `5` 75 Ω, `6` 110 Ω, `7` 150 Ω, `8` 300 Ω, `9` 600 Ω, `10` Custom |
| `SYST:DMM:CONT[?] DBMCUSTOM` | The custom resistance in Ω, 1 to 9999 (default 100). Changing it also selects Custom |

These are **Measurement → dBm reference** and **Custom dBm ref.** They set the resistance used to
calculate the dBm shown beside an AC voltage. They do not change the meter's input or its readings in volts.
If the custom value equals one of the listed resistances, `DBMREF?` returns that entry.
Writing the value `DBMCUSTOM` already holds changes nothing. Send `SYST:DMM:CONT DBMREF,10` to select Custom.

## Multimeter temperature

| Command | Units and choices |
| --- | --- |
| `SYST:DMM:TEMP:SENS[?]` | Sensor: `TC` (thermocouple), `PT100`, `PT200`, `PT500`, `PT1000` or `PT2000` |
| `SYST:DMM:TEMP:LEAD[?]` | RTD lead resistance in ohms, 0 to 2.55 in steps of 0.01 |
| `SYST:DMM:TEMP:TYPE[?]` | Thermocouple type: `B`, `E`, `J`, `K`, `N`, `R`, `S` or `T` |
| `SYST:DMM:TEMP:CJUN[?]` | Manual cold junction in °C, -50 to 100 in steps of 0.1, or `NONE` |
| `SYST:DMM:TEMP:OFFS[?]` | Reading offset in °C, -10 to 10 in steps of 0.1 (default 0) |
| `SYST:DMM:TEMP:UNIT[?]` | `C` or `F` on the screen; readings over SCPI are always in °C |

Under **Measurement → Temperature**, these commands set **Thermocouple type**,
**Manual junction**, **Temp offset** and **Temp units**. A `CJUN` value or
`NONE` also sets **Junction source** to Manual. The type selects the curve
the temperature reading uses, so a client reading temperature should query
it. `CJUN` accepts the whole -50 to 100 range for every type. A junction
outside the window of the selected type (type K -270 to 1372 °C, so any
`CJUN` value; type B 0 to 100 °C; the others -40 to 100 °C) gives no
temperature until it is back inside: `MEAS?`, `READ?` and `FETC?` reply `NAN`
and the error queue reports `-230`. Without a manual junction, `CJUN?` replies `NAN`
and the error queue reports `-230`.

The offset is added to every temperature: from a thermocouple, from a platinum RTD and from the
meter itself, on the screen, in statistics and logs and over SCPI. It corrects a probe or a cold
junction that reads consistently high or low. It is always set in °C, also while the screen shows °F.
The input is judged before the offset, so an overload, a missing reading and the ends of a sensor's
range are the same with any offset. A reading taken with the meter's own REL is a difference and
stays as it is. A new offset shows on the last reading at once and restarts HOLD, REL, statistics
and the trend.

The measuring junction has its own range. Type B covers approximately 250 to 1820 °C,
and the type N and T curves start at approximately -250 °C. Inputs beyond the fitted
voltage range report overload. Firmware releases with only type K use the K curve
when loading a settings file from a newer release. Releases without the offset load such a file
without it.

### Platinum RTDs

With `SENS` set to a platinum sensor, the temperature function reads the probe as resistance
instead of millivolts. The DMM switches to Ω when temperature is selected, or when the sensor
changes between a thermocouple and an RTD while temperature is shown. The reading follows the
IEC 60751 curve (α = 0.00385) from -200 to 850 °C. Pt100, Pt200, Pt500, Pt1000 and Pt2000 differ
only in R0, their resistance at 0 °C. An RTD needs no cold junction, so `CJUN` and `TYPE` keep
their values but have no effect while one is selected.

After `SENS`, send `CONF:TEMP` and `*OPC?` to wait until the DMM reads the new sensor. If the DMM is in
a manual Ω range when an RTD is selected, the firmware asks for AUTO once.

The DMM measures two wires, so the test leads' resistance adds to the probe's. `LEAD` is taken off
each reading before the conversion. With a Pt100, every 0.39 Ω of leads reads about 1 °C high;
a Pt1000 is ten times less sensitive to them. To find the value, short the leads and read the
resistance in the lowest range. One fixed value covers the leads: it does not follow their temperature,
and a longer cable above 2.55 Ω cannot be compensated in full.

An open or shorted probe, or any other resistance outside the curve, reports overload. A reading that
the DMM rounded past an end of the curve, by half of its last digit at most, reports -200 or 850 °C.
The meter's own REL gives no temperature, as it does for a thermocouple. The lowest Ω range shows
0.01 Ω and the next one 0.1 Ω, which is about 0.3 °C with a Pt100. The meter's own resistance error and
the warming of the probe by the test current stay in the reading.

The same settings are the `TEMPSENSOR` and `LEADRESISTANCE` rows of `SYST:DMM:CONT`; the latter is in
hundredths of an ohm, 0 to 255. The offset is `TEMPOFFSET`, in tenths of a degree Celsius, -100 to 100,
with either kind of sensor.

## Files

`MMEM:CAT? "FOLDER"[,start]` returns `total,count` followed by `count`
pairs of `"filename",size_in_bytes`. Start at offset 0. Add the page's
count to the offset for the next page. If a name is too large for a reply,
the page returns zero entries and queues `-223`. Advance the offset by
one to skip that entry.

`MMEM:DATA? "FOLDER/FILENAME"` returns a definite-length binary block
ending in LF. The block length is the file length in bytes.
`MMEM:DEL "FOLDER/FILENAME"` deletes a file. Read `SYST:ERR?` after a
delete to check whether it succeeded.

Supported folders are `SCREENSHOTS`, `LOGS`, `CAPTURES`, `DECODE` and
`FRA` under `/openosc`. Files still being written are hidden until the
writer commits them. File transfers hold a reader until the transfer ends
or is canceled. Deletion while a file is in use returns `-221`.

Compressed waveform exports use `CAPnnnnn.CSV.GZ` and `CAPnnnnn.RAW.GZ`. Take the filename
from `MMEM:CAT? "CAPTURES"` and download the gzip bytes with `MMEM:DATA?`. Decompress them on
the host to recover the original CSV or RAW file. Save waveforms from the instrument's
**Analyze → Save waveform** menu in either gzip format. Plain `CAPnnnnn.CSV` and `CAPnnnnn.RAW` files from
earlier firmware stay listed and downloadable.

While **Settings → Files & USB → Waveforms** is open on the instrument, including its delete
confirmation and **Clear waveforms**, `MMEM:DEL` of a `CAPTURES` file returns `-221`. While
**Clear waveforms** runs, `MMEM:DATA?` of a waveform file also returns `-221`.

The instrument saves screenshots as PNG. Use the filename from
`MMEM:CAT? "SCREENSHOTS"` to download a stored PNG or an earlier BMP.
`DISP:DATA?` and `HCOP:DATA?` return the live screen as a 320×240 BMP.

### Firmware updates over USB

The firmware upload and install commands are available over USBTMC and USB CDC. Wi-Fi and Bluetooth
SCPI sessions receive `-203` for these operations.

`MMEM:UPL:DATA "FILENAME",offset,#<block>` writes a block of 1–512
bytes to `/openosc/UPDATE/FILENAME.TMP`. The updater reserves `FILENAME.TMP` and `FILENAME.OLD`
beside each image. Use a plain `.OSC` or `.BIN` name of up to 47 characters. An invalid name
returns `-257`. A longer block returns `-223`, and a
malformed or interrupted one `-161`, as for `SOUR:ARB:DATA` (see
[Limits and errors](AWG.md#limits-and-errors)). Offset 0 starts the upload and
replaces an old `.TMP`. Every other offset must equal the bytes written so
far, or the upload is canceled with `-222`. While another session's upload
is open, offset 0 returns `-221`. A block that finds both file transfer
buffers busy returns `-200`. `MMEM:UPL:END?` closes the file and checks it
as Recovery does before flashing (extension `.OSC` or `.BIN`, header, board,
size, vectors, firmware CRC and CRCs of any bundled resources). A valid image replaces
`FILENAME`, and the reply is `bytes,crc32` for the data received, with the
CRC-32 in decimal. Anything else returns `-230`, removes the `.TMP` and
keeps the old `FILENAME`. If the replacement itself fails (`-200`), the old
`FILENAME` is restored, or kept as `FILENAME.OLD` if restoration fails. While a file
reader is active, `MMEM:UPL:END?` returns `-221` and leaves the upload open.
Retry once the reader finishes. An upload is canceled when its
session ends or the device shuts down.

Probe `SYST:REC:INST?` before sending the first block. It returns two comma-separated
flags. The first indicates a USB session, and the second indicates that the installed Recovery supports
automatic installation. Both must be `1` for an automatic update. Firmware without these commands
answers `NAN`.
`SYST:REC:INST "FILENAME"` verifies the staged file and restarts into Recovery, which installs
`/openosc/UPDATE/FILENAME` and starts the new firmware without a key press. The command
returns `-221` if the installed Recovery lacks support or the instrument is busy, `-256` if the
file is missing and `-230` if it is not a valid image for this model. If the installation fails,
Recovery shows the reason and keeps the previously installed firmware unless the failure happened
after erasing it. `SYST:REC` still opens the Recovery menu.

## Serial decoder results

Select **UART (TTL)**, **RS-232**, **RS-485** or **DMX512** on the instrument under
**Analyze → Protocol decoder** or with `DEC:PROT`. [Protocol decoder setup](#protocol-decoder-setup)

`DEC:PROT?` and `DEC:RES?` report `UART`, `RS232`, `RS485` or `DMX512` for these protocols.
The CSV returned by `DEC:DATA?` uses the protocol names `uart`, `rs232`,
`rs485` and `dmx512`. The first three use the UART event kinds `uart_data`,
`uart_break` and `uart_fragment`. DMX512 uses `dmx_packet`, `dmx_break` and
`dmx_fragment` in a v3 file with four more columns; see
[DECODER_RS485_DMX512.md](DECODER_RS485_DMX512.md).

1-Wire reports `ONEWIRE`, the CSV
protocol name `onewire` and the event kinds `onewire_transaction` and
`onewire_fragment`: the ROM command is in `id_hex`, a ROM code's CRC in the
`crc_*` columns and the presence pulse in `ack`. After Search ROM (`F0`) or
Alarm Search (`EC`), the data bytes pack the raw search triplets, LSB first.

Modbus RTU reports `MODBUS`, the
CSV protocol name `modbus` and the event kinds `modbus_frame` and
`modbus_fragment`: the address is in `id_hex`, the function code and its data
in `data_hex` and the CRC-16 in the `crc_*` columns.

WS2812 reports `WS2812`, the CSV
protocol name `ws2812` and the event kinds `ws2812_led` and `ws2812_fragment`:
the LED number is in `id_hex` (hexadecimal) and green, red and blue in `data_hex`.
The decoder uses the original WS2812B timings and starts a new cycle at a
50 µs low pulse. On WS2812B-V5 strips, a low pulse between 50 and 280 µs
can restart the decoder's LED count while the strip is still shifting data.
Use at least 20 MS/s to distinguish valid high pulses at any sampling phase.

The IR remote decoder reports `IR`,
the CSV protocol name `ir` and the event kinds `ir_nec_frame`, `ir_nec_repeat`,
`ir_rc5_frame`, `ir_rc6_frame` and `ir_fragment`. The full NEC address is in `id_hex`, its width is in `id_bits`,
and the four bytes as sent are in `data_hex`. An RC-5 frame has its address in
`id_hex` and its address and command in `data_hex`, and so has an RC-6 frame of mode 0.
An RC-6 frame of another mode stores its data as bytes in `data_hex` and its
bit count in the seven low bits of `aux_hex`. The RC-6 Detail view shows the
toggle from the frame header. Microsoft MCE remotes put their toggle in the
data instead.
Capture the idle-high output of an IR receiver module at 10 kS/s or more; RC-6 has the
shortest bursts (444 us) and is read more reliably at 20 kS/s or more.

MDIO reports `MDIO`, the CSV
protocol name `mdio` and the event kinds `mdio_frame` and `mdio_fragment`: the PHY
address is in `id_hex`, read or write in `rw`, the data word in `data_hex`, and for a
read `ack` or `no_response` in `ack`. `DEC:UART:SOUR` chooses MDC's channel.
MDIO uses the other channel. Frames carry `?` until the decoder sees a full
32-bit preamble. Clause 45 fields are displayed by position.

Select `DEC:PROT SWD` for passive Arm Serial Wire Debug decoding. The decoder
only reads the captured signals. It never drives the bus. Select SWCLK with
`DEC:UART:SOUR CHAN1` or `CHAN2` and connect SWDIO to the other channel. In the
decoder menu, open the protocol settings to select SWCLK, turnaround cycles
and the extra data phase. Match the [probe settings](https://arm-software.github.io/CMSIS-DAP/latest/group__DAP__SWD__Configure.html)
if overrun detection is active. The default is one turnaround clock and no
extra data on WAIT or FAULT.

The table shows the debug port (DP) or access port (AP), register offset,
direction, ACK and a 32-bit word for complete transfers with an OK response.
Detail shows the raw request, channel assignments, turnaround length and parity.
Read data is the actual word on the wire, including posted AP read responses.
For reliable alignment, include the line reset in the capture. When a record
starts inside a transfer, the decoder searches for a valid request and ACK.
It reports malformed or partial request headers only at known transfer boundaries.

CSV uses `swd_frame` for a complete request and `swd_fragment` for a request
cut short. The five-bit `id_hex` packs the port in bit 4 (0 for DP, 1 for AP)
and the byte offset in bits 3–0. For example, `1C` means AP offset 0x0C.
`rw` is R or W. A complete ACK fills `ack` with `ack`, `wait`, `fault`, `protocol`
or `invalid`. A partial ACK leaves the field empty. `data_hex` lists the low
16-bit word first. In `aux_hex`, bits 23–16 hold the request byte, 15–8 count
captured bits excluding turnaround, 4–3 encode turnaround cycles minus one,
and 2–0 hold the raw ACK bits.

Select `DEC:PROT CJTAG` for passive Compact JTAG (IEEE 1149.7) decoding. Select
TCKC with `DEC:UART:SOUR CHAN1` or `CHAN2` and connect TMSC to the other
channel. The decoder reads TMSC at each rising edge of TCKC and counts TMSC edges
while TCKC is high as an escape: 2 or 3 edges are custom, 4 or 5 deselection,
6 or 7 selection and 8 or more reset. A reset escape starts JScan0, where TCKC
and TMSC are TCK and TMS: the table follows the TAP states, and TDI and TDO are
not on the wire. After a selection escape the activation packet (OAC, EC, CP) is
shown; OAC 1100 with EC 1000 starts OScan1, three clocks per TCK (nTDI, TMS,
TDO), and every IR and DR scan then shows its bit count, TDI and TDO. OScan1
starts in Test-Logic-Reset when a reset escape and only TMS 0 clocks came
before the selection; otherwise the TAP state is known after five TMS 1. Zero-bit DR
scans raise the TAP.7 control level; at level 2 each DR scan is a command part,
STFMT 9 switches JScan0 to OScan1 after its check packet, and STFMT 0 switches
OScan1 back to JScan0. Other scan formats
are reported as not decoded until the next escape. Capture the probe's connect
sequence: without an escape in the record the decoder does not know the format.

CSV uses `cjtag_scan` for a TAP pass and `cjtag_link` for an escape, an
activation packet, a format change or a region that is not decoded. `id_hex`
holds the event's 32-bit field as `include/openosc/decode/protocols/cjtag.hpp`
describes it. For a scan in OScan1, `data_hex` lists one 16-bit word for each
8 shifted bits: TDO in the high byte, TDI in the low byte, the first shifted bit
in bit 0.

The single-ended serial and motor-signal decoders report these CSV events.

| Protocol | Event kinds | Frame fields |
| --- | --- | --- |
| MAVLink v1/v2 | `mavlink_frame`, `mavlink_fragment` | Message ID in `id_hex`, payload bytes in `data_hex`. The CRC is checked for messages with a known CRC seed. |
| SBUS | `sbus_frame`, `sbus_fragment` | The 16 or 24 channel values in `data_hex`, each written as four hexadecimal digits. A frame cut by the end of the record has the channels received whole. |
| CRSF | `crsf_frame`, `crsf_fragment` | Frame type in `id_hex`, payload bytes in `data_hex`, CRC-8 result in `crc_state`. |
| DShot | `dshot_frame`, `dshot_fragment`, `dshot_telemetry` | The 11-bit command value or 12-bit telemetry value in `id_hex`. |
| DCF77 | `dcf77_frame`, `dcf77_fragment` | Decoded `HHMM` in BCD in `id_hex` (e.g. `1447`), raw bits 0..58 packed LSB-first in `data_hex` (8 bytes for a complete minute). |
| MIDI | `midi_message`, `midi_realtime`, `midi_sysex`, `midi_fragment` | The status byte in `id_hex` (the one a running-status message took over), the bytes as received in `data_hex`. See [DECODER_MIDI.md](DECODER_MIDI.md). |
| SDI-12 | `sdi12_command`, `sdi12_response`, `sdi12_break`, `sdi12_fragment` | The address character in `id_hex`, the message's characters in `data_hex` (a response without its CR LF). A response that ends in a CRC has `crc16_sdi12` in `crc_model` and the result in `crc_state`. |

MAVLink uses the shared UART baud rate and polarity with fixed 8N1 framing.
CRSF uses its own baud rate (`DEC:CRSF:BAUD`, 420 kbaud by default), fixed 8N1
framing and the shared UART polarity.
SBUS uses 100 kbaud and 8E2. Use `DEC:SBUS:POL` to choose the signal's idle level.
An idle gap of at least 24 bit times separates frames. The decoder recognizes
25-byte frames with 16 channels and 36-byte frames with 24 channels automatically.
If a recording ends exactly after byte 25 and no earlier frame established the
length, `LEN?` means the first 16 channels are available and the flags are unknown.
The decoder reports failsafe and frame loss only when it can identify the flags byte.
DShot detects the bit rate from the capture. Select bidirectional mode to
decode the ESC's telemetry replies.
DCF77 decodes 100 ms (`0`) / 200 ms (`1`) time-code pulses at 1 pulse/s with a
2 s minute-sync gap at second 59. Use `DEC:DCF77:POL` to choose idle-high
(active-low pulses, default) or idle-low (active-high pulses), and
`DEC:DCF77:MODE` to choose `BASEband` pulses or direct `AM` carrier envelope
decoding of the 77.5 kHz RF signal on unaveraged (direct-decimation) captures
(Roll timebases `200 ms/div` to `5 s/div`, or oversampled rates `>= 155.16 kS/s`;
rates whose (aliased) 77.5 kHz carrier falls within 80 Hz of DC or Nyquist
return `RATE OUT`). In live Roll mode, DCF77 streams
incrementally across windows and retains up to 64 completed minutes in history;
retained rows that have scrolled past the current Roll window are marked with
the `NOTE` flag (`start_sample=0, end_sample=0`, shown as `hist` in the table).

MIDI uses 31250 baud and 8N1 and idles high. Use `DEC:UART:POL INV` for an idle-low line.

SDI-12 uses 1200 baud and 7E1. The data line idles low, so `DEC:SDI12:POL`
defaults to `INV`. A command ends at `!` and a response at CR LF. The CRC is
checked on the replies to `aRC` and `aIMC` and on the `aD` replies after `aMC`,
`aCC` or `aHA`. When that command is not in the record, a reply that ends in a
matching CRC shows `ok`, and one that ends in three CRC characters that do not
match shows `N/C`.

SMBus reports `SMBUS` and the CSV protocol name `smbus`. It reads the same lines
and writes the same `i2c_transaction` events as I2C, one for each START or Sr
segment. Detail names the SMBus message that a segment is part of, such as
Send Byte, Write Word, Read Word, Block Read or Process Call. A write that ends
in Sr is the command of the read after it. Words are shown low byte first.
`DEC:SMB:PEC` sets the PEC, the CRC-8 that covers the whole message from its
START, the address bytes included:

- `OFF`: every byte is data.
- `ON` checks the last byte of eligible transfers. A mismatch shows `PEC`.
  An incomplete message or a 10-bit address cannot be verified.
- `AUTO` (default): the last byte is taken as the PEC only when it matches. A
  message without a PEC is still read as one about 1 time in 256.

Quick Command and Host Notify carry no PEC, as defined in the
[SMBus specification](https://www.smbus.org/specs/SMBus_3_3_1_20241020.pdf).
A message with a PEC has `crc8_smbus` in `crc_model`, the result in `crc_state`
and the received PEC in `crc_received`.
SCL held low for longer than 25 ms (tTIMEOUT) inside a transaction shows `TIM`.

I3C reports `I3C` and the CSV protocol name `i3c`. It decodes MIPI I3C SDR
messages on the I2C lines: `DEC:I2C:SDA` selects SDA, with SCL on the other
channel. Each START or Sr begins one message, and the CSV `kind` column names
its type: `i3c_ccc` (7E write: a broadcast or direct CCC, or the 7E header alone),
`i3c_ccc_target` (a target's segment of a direct CCC), `i3c_daa` (one ENTDAA
round), `i3c_private`, `i3c_ibi`, `i3c_hot_join` and `i3c_legacy_i2c`. `id_hex`
holds the 7-bit address and `rw` the direction. `data_hex` starts with the CCC
code for a CCC. For a DAA round it holds the 48-bit provisioned ID, BCR, DCR and
the assigned address byte (address and parity bit). A write's T-bits are
checked as odd parity (`t_bit_odd_parity` in `crc_model`). A DAA round's address
parity is reported as `daa_address_parity`. A failed check shows `PE`.

Telling I2C from I3C is a heuristic. The address phase is the same in both, so
the decoder judges by the ninth bits. It learns addresses assigned by ENTDAA,
SETDASA and SETNEWDA, and RSTDAA clears them. SETAASA's static addresses are
not in the record, so they are not learned. A message to an address it has not
learned is reported as `i3c_legacy_i2c` when its ninth bits match I2C and not
I3C:

- A write qualifies when its T parity fails and every ninth bit before the last
  is 0 (ACK). A one-byte write always qualifies, so in a record without the
  address assignment a real T-bit error on it shows as I2C.
- A read qualifies when it has two or more bytes and an ACK before its last
  byte, or one byte that ends in NACK followed by Sr or STOP (not a controller
  abort, not cut by the record).
- An I2C write whose ACK bits happen to match the T parity reads as I3C.

A read header right after START shows as IBI. It can also be a private read
sent without the 7E header. The record's first START, with nothing before it,
may be an Sr of a frame the record began inside: its message is never called
IBI or Hot-Join, and `start_cond` is empty. Any 7E read after Sr is an ENTDAA
round, so a record that starts inside the address assignment still decodes.
HDR traffic after an ENTHDR CCC is one `i3c_hdr` event that lasts until the HDR
exit pattern. Its contents are not decoded and show `N/C`.

At 12.5 MHz push-pull on the fastest two-channel captures, the channels' read
skew window (64 ns) is wider than half a bit. SDA edges right after SCL falls
are still read as data. A START or STOP that close to an SCL edge is taken
from its position in SCL high and shows `?`.

A `DEC:RES?` status of `ac_coupled` means a required DC-coupled input for RS-485,
DMX512 or Modbus RTU is AC coupled. A status of `probe_types` means that two lines read
together (a difference, or the two lines of a bus such as I2C or SPI) are on channels with
different `CHAN<n>:UNIT`.

## Protocol decoder setup

The `DEC` commands set up the protocol decoder on the ZT703S and ZT706S. They
change the same settings as **Analyze → Protocol decoder**, and the instrument saves them
in the same way. An open decoder menu shows the new values at once. If a value
was being edited on the instrument at that moment, the edit is discarded.

**Switching the decoder on and off**

| Command | Result |
| --- | --- |
| `DEC:PROT <name>` | Select a protocol and switch the decoder on. The names are `UART`, `I2C`, `SPI`, `LIN`, `CAN`, `CANFD`, `RS232`, `RS485`, `DMX512`, `ONEWIRE`, `MODBUS`, `WS2812`, `IR`, `MDIO`, `MAVLINK`, `SBUS`, `CRSF`, `DSHOT`, `DCF77`, `SDI12`, `SMBUS`, `SWD`, `CJTAG`, `I3C`, `MIDI`. |
| `DEC:PROT OFF` | Switch the decoder off. The protocol and all of its settings are kept. |
| `DEC:STAT ON\|OFF` | Switch the decoder on with the protocol it last used, or off. `1` and `0` also work. |
| `DEC:STAT?` | `1` while the decoder is on, `0` while it is off. |
| `DEC:PROT?` | The protocol name while the decoder is on, `OFF` while it is off. |

- `CANFD` selects the CAN decoder, which reads Classical CAN and CAN FD frames.
  `DEC:PROT?` then answers `CAN`.
- When no protocol has ever been selected, `DEC:STAT ON` is refused with error
  -221. Select a protocol with `DEC:PROT` first.
- The decoder starts off, with no protocol selected.

**Decoder settings**

Every setting can be changed at any time, also while the decoder is off. Each
protocol keeps its own settings, and some settings are shared between protocols,
as on the instrument. A query answers with the value in the units shown. Names
and keywords are case-insensitive, in their short or long form.

| Command | Range | Default | Used by |
| --- | --- | --- | --- |
| `DEC:UART:BAUD <n>` | 50 to 20000000 baud | 115200 | UART, RS-232, RS-485, Modbus RTU, MAVLink |
| `DEC:UART:BITS <n>` | 5 to 9 data bits | 8 | UART, RS-232, RS-485 |
| `DEC:UART:PAR NONE\|EVEN\|ODD\|MARK\|SPAC` | | `NONE` | UART, RS-232, RS-485, Modbus RTU |
| `DEC:UART:STOP 1\|1.5\|2` | stop bits | `1` | UART, RS-232, RS-485, Modbus RTU |
| `DEC:UART:BITO LSBF\|MSBF` | bit order | `LSBF` | UART, RS-232, RS-485 |
| `DEC:UART:POL NORM\|INV` | idle high, idle low | `NORM` | UART, MAVLink, CRSF, MIDI |
| `DEC:UART:FORM HEX\|ASC` | on-screen byte display format | `HEX` | UART, RS-232, RS-485 |
| `DEC:UART:SOUR CHAN1\|CHAN2` | shared single-ended input channel | `CHAN1` | UART, RS-232, LIN, 1-Wire, WS2812, IR remote (NEC, RC-5, RC-6), RS-485, DMX512 and Modbus RTU receiver mode; MDIO (MDC channel), SWD (SWCLK channel), cJTAG (TCKC channel); MAVLink, SBUS, CRSF, DShot, DCF77, SDI-12, MIDI |
| `DEC:SWD:TURN 1..4` | SWCLK cycles per turnaround | `1` | SWD |
| `DEC:SWD:DATA OFF\|ON` | Extra data phase on WAIT or FAULT | `OFF` | SWD |
| `DEC:CRSF:BAUD <n>` | 50000 to 6000000 baud, rounded to 100 baud | 420000 | CRSF |
| `DEC:SBUS:POL NORM\|INV` | idle high, idle low | `INV` | SBUS |
| `DEC:DSHOT:MODE NORM\|BID` | unidirectional, bidirectional | `NORM` | DShot |
| `DEC:DCF77:POL NORM\|INV` | idle high (active-low), idle low (active-high) | `NORM` | DCF77 |
| `DEC:DCF77:MODE BASE\|AM` | baseband pulses, or 77.5 kHz AM/OOK carrier envelope | `BASE` | DCF77 |
| `DEC:SDI12:POL NORM\|INV` | idle high, idle low | `INV` | SDI-12 |
| `DEC:SMB:PEC OFF\|ON\|AUTO` | SMBus PEC: none, always, when it matches | `AUTO` | SMBus |
| `DEC:RS232:THR <V>` | −25 to 25 V | 0 V | RS-232 |
| `DEC:RS485:SOUR DIFF\|CHAN1\|CHAN2` | CH1 − CH2, or a receiver's RO output on one channel | `DIFF` | RS-485, DMX512, Modbus RTU |
| `DEC:RS485:POL NORM\|INV` | idle high, idle low | `NORM` | RS-485, DMX512, Modbus RTU |
| `DEC:RS485:THR <V>` | −400 to 400 V on CH1 − CH2 | 0 V | RS-485, DMX512, Modbus RTU |
| `DEC:I2C:SDA CHAN1\|CHAN2` | SDA channel, with SCL on the other channel | `CHAN1` | I2C, SMBus, I3C |
| `DEC:SPI:SCLK CHAN1\|CHAN2` | clock channel, with data on the other channel | `CHAN2` | SPI |
| `DEC:SPI:MODE <n>` | 0 to 3 | 0 | SPI |
| `DEC:SPI:BITS <n>` | 4 to 16 bits a word | 8 | SPI |
| `DEC:SPI:BITO LSBF\|MSBF` | bit order | `MSBF` | SPI |
| `DEC:SPI:WORD PAUS\|MAN` | a word starts after a pause, or at a set point | `PAUS` | SPI |
| `DEC:SPI:PAUS <s>` | 1 ns to 100 ms | 10 µs | SPI, `PAUS` mode |
| `DEC:SPI:POIN <n>` | 0 to 2147483647, the record point of the first word | 0 | SPI, `MAN` mode |
| `DEC:LIN:BAUD <n>` | 50 to 20000000 baud | 19200 | LIN |
| `DEC:LIN:CHEC CLAS\|ENH` | checksum | `ENH` | LIN |
| `DEC:LIN:SOUR CHAN1\|CHAN2` | input channel, the same setting as `DEC:UART:SOUR` | `CHAN1` | LIN |
| `DEC:LIN:LENG <id>,<bytes>` | ID 0 to 63, 0 to 8 data bytes, 0 for unknown | 8 for IDs 60 and 61, else 0 | LIN |
| `DEC:LIN:LENG? <id>` | the data bytes of that ID | | LIN |
| `DEC:CAN:SOUR CHAN1\|CHAN2\|DIFF` | a transceiver's RXD on one channel, or CANH CH1 − CANL CH2 | `CHAN1` | CAN |
| `DEC:CAN:BITR <n>` | 5000 to 1000000 bit/s, nominal rate | 500000 | CAN |
| `DEC:CAN:SAMP <%>` | 10 to 90 % in 0.1 % steps | 75.0 | CAN |
| `DEC:CAN:FD:BITR <n>` | the nominal rate to 10000000 bit/s, CAN FD data phase | 2000000 | CAN |
| `DEC:CAN:FD:SAMP <%>` | 10 to 90 % in 0.1 % steps | 75.0 | CAN |
| `DEC:CAN:THR <V>` | −400 to 400 V on CANH − CANL | 0.7 V | CAN, `DIFF` source |
| `DEC:THR:CHAN1 <V>`, `DEC:THR:CHAN2 <V>` | −400 to 400 V at the probe tip | 1.65 V | Single-ended lines of every protocol except RS-232 |
| `DEC:HYST:MODE AUTO\|MAN` | Auto uses the signal swing in each record | `AUTO` | All protocols |
| `DEC:HYST <V>` | 0 to 100 V, total width of the band around the threshold | 0.2 V | `MAN` mode |

- Whole numbers accept the `K`, `M` and `G` suffixes, for example `DEC:UART:BAUD 38.4K`.
  Voltages accept `V`, `MV` and `UV` (`A`, `MA` and `UA` on a channel set to
  `CHAN<n>:UNIT AMP`), times `S`, `MS`, `US` and `NS`, and percentages `%`.
- Voltages are set to 1 mV, times to 1 ns and sample points to 0.1 %. A value
  between two steps is refused.
- Queries answer with keywords in short form, for example `NORM` or `CHAN2`.
  Voltages are in volts with three decimals, times in seconds with nine
  decimals, sample points with one decimal and stop bits as `1`, `1.5` or `2`.
- DMX512 is fixed at 250 kbaud, 8 data bits, no parity and 2 stop bits. Its
  source, polarity and differential threshold use the `DEC:RS485` commands.
- RS-422 is decoded with `RS485`, one direction of the link at a time.
- RS-232 always decodes with inverted polarity, as the standard defines it.
- The menu's view, update mode and minimum pulse are not part of these commands.

**Errors**

A refused command changes nothing, and the error goes to the error queue.

| Error | Cause |
| --- | --- |
| -104 | The number is malformed or has an unsupported unit. |
| -108 | A query was sent with a value. Only `DEC:LIN:LENG?` takes one. |
| -109 | The value is missing. |
| -113 | The command is unknown. |
| -221 | Each value is in range but the combination is not, such as a CAN FD data rate below the nominal rate. Also `DEC:STAT ON` with no protocol selected. |
| -222 | The value is outside its range or between two steps. |
| -224 | The keyword is unknown. |

For CAN, the CAN FD data rate can never be below the nominal rate. To raise both
rates, set `DEC:CAN:FD:BITR` first. To lower both, set `DEC:CAN:BITR` first.

**Results after a change**

A change to the active settings hash drops the previous result. On a held
record, the same record is decoded with the new settings. Until the new result
is ready, `DEC:RES?` and `DEC:DATA?` answer `NAN` with error -230. `DEC:RES?`
reports the hash used to decode the record.

An export already in progress keeps its original result and settings during
framing changes. Turning the decoder off cancels active exports. An in-progress
`DEC:DATA?` completes the announced block length with zero bytes and queues -230.

RS-422 deck control at 38400 baud, 8 data bits, odd parity and 1 stop bit

```text
DEC:PROT RS485
DEC:RS485:SOUR DIFF;POL NORM;THR 0
DEC:UART:BAUD 38400;BITS 8;PAR ODD;STOP 1
DEC:RES?
```

## Arbitrary waveform

`SOUR:ARB:DATA` loads codes from 0 to 4095 as a binary block of little-endian int16 values: 2 to 1024 on the ZT703S, 20 to 255 on the ZT706S. `SOUR:ARB:DATA?` reads them back as loaded. On the ZT706S, commands that send a frame to the generator module complete when the module confirms it. [Arbitrary waveform generator](AWG.md) lists the commands, limits and errors.

## Idle settings

| Command | Units and choices |
| --- | --- |
| `SYST:POW:TIM[?]` | Minutes, 0 (off), 15, 30 or 60 |
| `SYST:DISP:TIM[?]` | Seconds, 0 (off), 30, 60, 120, 300, 600 or 1800 |
| `SYST:DISP:DIM[?]` | Percent of full brightness, 0, 5, 10, 15, 20 or 25 |

These set the same values as the local settings menu. A USB host keeps
idle dimming and automatic power-off suspended.

The first key pressed on a dark screen (`DIM` 0) only wakes it. On a dimmed screen this applies to
MENU, held or tapped, and the other keys wake it and act at once. If `DIM` is not below the working
brightness, MENU acts at once too. Keys sent with `SYST:KEY` follow the same rule.

The menu shows 300, 600 and 1800 seconds as 5, 10 and 30 minutes.
Both `SYST:DISP:TIM?` and `SYST:SET? "display.backlight_timeout_s"` return seconds.
For these longer timeouts, `settings.json` stores 120 seconds for older firmware
and the selected duration in `display.backlight_timeout_exact_s`.
