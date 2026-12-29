# OpenOSC LITE

LITE builds three instruments from the same sources as FULL. Choose a target for your device and the MCU fitted to it. The standard `pio run` targets still build FULL.

| Device | MCU | Command from the project root |
| --- | --- | --- |
| ZT703S | STM32H7B0 | `pio run -e firmware_lite` |
| ZT706S | STM32H7B0 | `pio run -e zt706s_firmware_lite` |
| ZT703S | GD32H737 | `pio run -e zt703s_gd32h737_firmware_lite` |
| ZT706S | GD32H737 | `pio run -e zt706s_gd32h737_firmware_lite` |

The package is in `.pio/build/<environment>/OpenOSC-Firmware-LITE-<model>.OSC`. For a GD32H737 target the model name ends in `-GD32H737`. Use the same [installation procedure](https://github.com/bve/OpenOSC/wiki/Installation) and Recovery as for FULL on that hardware. **Settings → Device → About** identifies a LITE build.

The default build uses English. All [translations](TRANSLATING.md) are available with the same language selection as FULL. For example, to include Russian alongside English on a stock ZT703S, run

```sh
OPENOSC_RELEASE_LANGUAGE=ru pio run -e firmware_lite
```

## Instruments

| Instrument | Included in LITE | FULL features omitted from LITE |
| --- | --- | --- |
| Oscilloscope | Two channels, normal acquisition depth and sample rates, interleave where supported, AUTO setup, roll, HOLD, zoom, pan, cursors, measurements and frequency counter | Protocol decoding, recorder, CSV and RAW capture files, waveform cloning |
| Display and analysis | Y–T and X–Y, points, vectors, envelope, interpolation, averaging, peak hold, persistence, grid controls and MATH (+, −, ×, ÷) | FFT, waterfall, harmonics and THD, Bode, eye diagram, channel filters, single-input MATH, density, phosphor, glow and reference traces |
| Trigger | Edge, pulse width, runt, transition, holdoff, Auto, Normal and Single | PAL and NTSC video triggers |
| Multimeter | Native voltage, current, resistance, continuity, diode, capacitance and frequency functions, automatic and manual ranges, MIN/MAX/AVG, REL, manual HOLD, bar graph, analog dial and voltage warning | Probe temperature and compensation, current loop, dBm, QC and Cpk, logging, session browser, trend, charge counter, serial output and automated HOLD modes |
| Generator | Standard waveforms and controls supported by the hardware, preview and reference output | Arbitrary waveforms, waveform import, sweep and burst |

The GD32H737 version of the ZT703S retains its PWM-only generator. Current clamp conversion is omitted from both Scope and DMM.

## Settings and connectivity

LITE retains screenshots and the image viewer, built-in color schemes, USB, the Wireless Module, power management, performance profiles, calibration and firmware updates. Choose Current, High contrast, Daylight or Amber under **Settings → Display → Scope colors**. Long presses on F1–F4 use the default shortcuts. LITE omits plugins and their WebAssembly engine, the custom theme, layout and element color editors, and the Nixie and Panaplex digit styles.

LITE stores instrument preferences in `/openosc/SETTINGS/settings-lite.json` and plot options in `/openosc/SETTINGS/display-lite.json`. Switching editions preserves the other edition's settings. Both use the same calibration files, so calibrating in either edition affects both.

For remote control, query `SYST:CAP?` before using optional commands. Live waveform reads, measurements and controls remain available. Use `SYST:SET "scope.appearance.scheme","amber"` to select the Amber scheme. Commands and menu entries for omitted features are unavailable. The SCPI file browser in LITE serves screenshots.

Query menu choices before setting a numeric index. For example, use `SYST:DMM:CONT:OPT? DISPLAY` to find the zero-based index of `Analog`. It depends on the firmware edition and whether the main DMM screen already shows statistics.

For firmware updates over SCPI, keep the generated package name. The upload command accepts filenames of up to 47 bytes including `.OSC`. Adding a version or language suffix can exceed that limit on GD32H737 builds.
