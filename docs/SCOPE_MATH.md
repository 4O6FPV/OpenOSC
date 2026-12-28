# Scope MATH

Open **Analyze → Display → MATH** to add a calculated trace. Select one operation at a time.
The advanced operations were contributed by Nikonist.

An active [extension](PLUGIN_EXTENSIONS.md) with a trace also appears by name at the end of the operation
list. Its curve appears automatically if MATH is off until you make a choice. Select the name to give the
extension the MATH position, or select a built-in operation or Off to hide the curve. Disabling the extension
restores the built-in operation. The extension supplies its own units and the instrument scales the trace.

## Operations

| MATH | Result | Unit |
|---|---|---|
| CH1 + CH2, CH1 − CH2 | Sum or difference of the two inputs | V |
| CH1 × CH2 | Point-by-point product of the two voltages | V² |
| CH1 ÷ CH2 | Point-by-point ratio. A nonzero numerator divided by less than half a CH2 code in magnitude goes off scale. | Dimensionless |
| Integral | Signed area under the input from the left edge of the screen | V·s |
| Derivative | Slope estimated over roughly one screen column | V/s |
| Low-pass | Second-order Butterworth filter that attenuates frequencies above **Cutoff** | V |
| High-pass | Second-order Butterworth filter that attenuates DC and frequencies below **Cutoff** | V |
| Notch 50 Hz, Notch 60 Hz | Estimated mains hum and its second and third harmonics subtracted from the input | V |
| Average | Moving average over **Points** samples | V |

With a [current probe](SCPI_DESKTOP.md#current-probes) (**Channel → Type → Current**) the input is in
amperes, and so is its result: A, A·s or A/s. A product of two currents is in A².

| Inputs | CH1 + CH2, CH1 − CH2 | CH1 × CH2 | CH1 ÷ CH2 |
|---|---|---|---|
| Voltage and current | Not available | Power, W | Resistance, Ω |
| Current and voltage | Not available | Power, W | Conductance, S |

For the first four operations, enable both channels and disable interleaving. For the others,
choose **Input** and enable that channel. Interleaved acquisition supports CH1 alone.

Only the relevant controls appear. **Cutoff** runs from 10 Hz to 1 MHz and must be below half the
sample rate. **Points** runs from 2 to 1024 in powers of two. Use **MATH coupling** to keep the
DC component or subtract the mean of the visible result.

## Reading the trace

Select MATH and use the scale keys to change its vertical scale. The card shows volts or amperes per division
for traces in the input's unit. Product, ratio, integral and derivative use 1–2–5 steps in their own units.

* Panning changes the integral's starting point. Zooming in can make noise more apparent in the derivative.
* Low-pass and high-pass filters introduce phase delay. They use up to eight time constants of preceding
  data, limited to 262,144 samples. Near the start of a record the filter may still be settling.
* The moving average uses an even window centred half a sample before the displayed point.
  At a record boundary it repeats the nearest available sample.
* The notch filter estimates hum over the visible interval. Harmonics at or above 45% of the sample
  rate are excluded. A mains frequency that drifts from 50 or 60 Hz may leave residual hum.

## If the trace is missing

| Plot message | What to do |
|---|---|
| MATH N/A | Enable the required input or inputs and check that their calibration is compatible. A sum or difference needs the same **Type** on both channels. |
| MATH: cutoff too high | Lower the cutoff or increase the sample rate by shortening the time per division. |
| MATH: lengthen the time/div | Show at least one mains period, 20 ms at 50 Hz or 16.7 ms at 60 Hz. |

## Channel filters

The same low-pass, high-pass and notch filters can be applied to CH1 or CH2 directly, without MATH.
Open the **Channel** menu, select the channel in the **Channel** row, then choose **Filter**:
**Off**, **Low-pass**, **High-pass**, **Notch 50 Hz** or **Notch 60 Hz**. Each channel keeps its own
filter.

For a low-pass or high-pass filter, a **Cutoff** row appears under **Filter**. Press MENU on it to open
the keypad:

| | | | |
|---|---|---|---|
| 7 | 8 | 9 | Hz |
| 4 | 5 | 6 | kHz |
| 1 | 2 | 3 | MHz |
| 0 | . | ← | Enter |

Move with the arrow keys and press MENU to press the framed key. The keypad opens on the cutoff in
force; the first digit replaces it. **←** or F2 deletes the last character, a unit key or F1 (each
press cycles Hz, kHz and MHz) chooses the unit, and **Enter** or F3 takes the frequency and closes the
keypad. F4 goes back without changing the cutoff. The cutoff runs
from 10 Hz to 50 MHz, kept to four significant digits, and must still be below half the sample rate.

### Filter status on the plot

Each filtered channel has a tag at the bottom left of the plot in the channel's colour, CH1 above CH2.
It is shown in the Y-T and Y-T + FFT views for every channel whose trace is on.

| Tag | Meaning |
|---|---|
| **CH1 Low-pass 5kHz** | The filter is applied. |
| **CH1 LPF** | The filter is applied, with **Analyze → Display → Show filter details** off. The marks are **LPF**, **HPF**, **N50** and **N60** (notch). |
| **CH1 unfiltered: sample rate too low**, on a coloured background | The trace is unfiltered. Half the sample rate must be above the cutoff or the notch frequency. Shorten the time per division to raise the sample rate, or lower the cutoff. |
| **CH1 unfiltered: notch needs one mains period**, on a coloured background | The trace is unfiltered. Lengthen the time per division to show at least 20 ms at 50 Hz or 16.7 ms at 60 Hz. |

The reason for an unfiltered trace is always shown, also with Show filter details off. A narrow plot
uses a shorter text, down to **CH1 LPF** or **CH1 RAW**. The filters themselves do not depend on
Show filter details.

### What the filter reaches

The Channel menu shows a reminder above its rows while **Filter** or **Cutoff** is selected.

| Uses the filtered trace | Uses the unfiltered input |
|---|---|
| Drawn trace, interpolation, AVG, persistence and peak hold | Trigger and the frequency counter |
| Measurements with the **Screen** source | Measurements with the **Full record** source |
| A reference captured from the trace | MATH, FFT, waterfall, X-Y and the eye diagram |
| | Decoders, SCPI `WAV:MEAS?`, saved records and the waveform clone |

The **CLIP** mark follows the input in the visible window, so a filter does not hide an input beyond the
ADC range. Screen measurements of a filtered trace are rounded to the nearest ADC code. Low-pass and
high-pass filters shift the phase, so a filtered edge can appear beside the trigger marker.

A filtered channel draws its trace instead of a Phosphor density. The filters are saved with the
theme's plot settings as `filters`, for example
`"filters": {"ch1": {"type": "lowpass", "cutoff_hz": 5000}}`, with `"details": false` when
Show filter details is off. They are not available through `CHAN1:CONT` or `CHAN2:CONT`.

## Remote control and settings

Use zero-based menu indices with `DISP:CONT`. To apply the 1 kHz low-pass filter to CH1, enable CH1
and send the following commands.

```text
DISP:CONT MATH,7
DISP:CONT MATHINPUT,0
DISP:CONT MATHCUTOFF,6
DISP:CONT? MATH
```

`MATHPOINTS,3` selects 16 samples for Average. The settings file stores the operation name in
`math` and any non-default filter settings in `math_filter` with `input`, `cutoff_hz` and `points`.
Older settings use CH1, 1 kHz and 16 samples by default.

The [options](../include/openosc/ui/scope/options.hpp) keep the original storage size, and the channel
filters use seven bytes of the theme's existing padding (three per channel and Show filter details) ([channel_filter.hpp](../include/openosc/ui/scope/channel_filter.hpp)).
MATH and the channel filters share one filter implementation in [Source](../src/ui/scope/source.cpp).
[Source](../src/ui/scope/source.cpp) prepares each projection and caches eight outputs for interpolation.
The notch fit uses every visible sample and computes the basis inner products once per projection.
See [signal tests](../test/test_math_advanced/test_math_advanced.cpp),
[channel filter tests](../test/test_channel_filter/test_channel_filter.cpp) and
[screen tests](../test/ui_screens/main.cpp).
