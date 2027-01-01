# Generator sweep and burst

On the **ZT703S with STM32**, choose a built-in waveform under **Wave (F1)**. Open **Params (F3) → Sweep / Burst**. Select **Linear** or **Log** under **Sweep**, or turn **Burst** on. Enabling either turns the other off and keeps its settings. The two controls stay visible as you scroll through the active program.

Press **MENU** to accept a field or **F4** to cancel the edit. Press **F4** again to go back to **Params**. Use **Output (F4)** on the main screen to start or stop playback. With both programs off, the generator repeats the waveform at the set frequency.

The ZT706S has a separate generator module. Its built-in waveforms have amplitude, duty (square only), preset and layout controls. The ZT703S with GD32H737 supports a PWM square wave only. Sweep and burst require the ZT703S DAC. Selecting [Arbitrary](AWG.md) or a frequency preset returns to continuous operation.

## ZT706S generator power

By default, the ZT706S cuts power to the module when the output is off. Two switches under **Settings → Device → Power → Generator** change this behavior. Both default to **Off** on the ZT706S.

- **1 kHz reference** supplies the probe compensation square wave in Scope while the manual output is off. Starting a waveform takes priority. Stopping it returns to the reference while Scope remains active.
- **Keep module powered** powers the module even when idle. With both outputs off, the firmware sends a zero waveform. The module stays powered through Scope and DMM changes, so starting another waveform skips the cold start.

**Cold start.** Whenever the module receives power, it can briefly output its own 1 kHz square wave of about 5 V before it receives the first waveform. This can also happen when enabling **Keep module powered**. The firmware allows 200 ms for startup, then sends the first frame in about 0.53 s. The module can take longer to respond. Leave the jack disconnected from sensitive circuits until the requested output has settled.

## DAC voltage and calibration

**Params** shows the peak-to-peak amplitude and the midpoint of the DAC range as **Offset**. Moving either by one step (about 50 mV) selects **Custom** and reveals **DAC min** and **DAC max** below **Offset**. Moving the offset preserves the span. Increasing amplitude expands the range around the midpoint until one end reaches a limit. A PWM square has a fixed logic level. Select a DAC level to edit its voltage.

**Full scale** is the voltage at code 4095, assuming 0 V at code 0. The default of 2.54 V comes from one instrument in [#666](https://github.com/bve/OpenOSC/pull/666). The displayed voltages are estimates. To adjust them, set **Custom** to the full range, measure the high level of a low-frequency DAC square wave under the intended load and enter it in **Full scale** (1.00 to 2.60 V in 10 mV steps). This changes the displayed voltages and the size of subsequent edits. It leaves the existing codes and any running program unchanged. SCPI and CSV files still use codes from 0 to 4095.

The faint horizontal line marks the midpoint of the preview scale. When the generator and calibration reference are both off, the STM32 holds the generator jack low to suppress pickup from the 20 kHz offset control. The jack remains an output even when **Output** reads **Off**. It is released before the shared serial output takes over. After a failed start or a stream fault, the instrument waits for an explicit **Off** before it can hold the jack low or resume the reference.

## Sweep

- **Sweep start** and **Sweep stop** set the lower and upper limits. The 1–2–5 steps include extra stops at the DAC limits. Select **Up**, **Down** or **Up-down** to choose the direction.
- At a 200 or 250 MHz timer clock, sine and positive sine reach 223.214 kHz. At 280 or 360 MHz, sine reaches 344 kHz and positive sine reaches 294 kHz. Half sine reaches 129 kHz and the other built-in shapes reach 100 kHz at every clock. If you switch to a slower profile that cannot play the saved sweep, the output stops. Reduce **Sweep stop** or return to a compatible profile before starting again.
- **Sweep time** is the duration of one pass, from 0.1 to 600 seconds. Up-down takes twice that time for a round trip. Stopping and starting begins a new pass.
- The main display shows the timer-derived frequency during playback. The preview illustrates the direction and shape of the sweep, with a compressed frequency range. Use CH1 to measure the actual output.
- This is a stepped sweep. The foreground loop advances the timer about every 10 ms and the frequency readout updates about every 100 ms. Rendering and file operations can delay a step. The next step follows elapsed time, so some frequencies may be skipped. A prescaler change can extend a sample. The timer's resolution also limits the number of distinct frequencies at the upper end.

The DAC reuses the same waveform table throughout a sweep. Its sample count and dedicated sine level follow the upper frequency. Editing the fixed frequency exits sweep mode. Bode measurements use their own excitation settings.

## Burst

**Burst cycles** sets 1 to 36 active periods. **Burst idle** adds a pause of 0 to 35 periods. With zero pause the groups play back to back. Increasing the active count shortens the pause if needed to keep the group within 36 periods. Turn **Burst** off to leave this mode.

At 1 kHz, 3 active cycles and 4 idle periods give 3 ms of signal and 4 ms of pause, repeating every 7 ms. Idle is the midpoint for sine and the minimum code for other shapes. The preview shows a full group.

The complete group fits in one 1024-sample DMA buffer. Longer groups leave fewer samples per period. A duty cycle that would lose a narrow pulse is refused. Both programs use the DAC, including dedicated square waves, so the DAC frequency and simultaneous acquisition limits apply.

The instrument saves the program parameters with its settings. The existing startup output preference controls whether playback resumes. To inspect a running program remotely, see [SCPI generator controls](SCPI_DESKTOP.md#scope-dmm-and-generator-together).

Based on the generator improvements proposed by [Nikonist in #666](https://github.com/bve/OpenOSC/pull/666).
