# DMM 4-20 mA current loop

On ZT703S and ZT706S the DMM can show both the DC current at the **COM** and **mA** jacks
and its position in a transmitter's span. The default 4–20 mA scale uses
`percent = (mA − 4) × 100 / 16`. For example, 4 mA is 0%, 12 mA is 50% and 20 mA is 100%.
You can also map that percentage to engineering units or select a 0–20 mA input.

## Selecting the mode

With the meter on its current input, press **F4** to cycle through **mA DC → mA AC → 4-20mA → mA DC**.
The function sign changes to **0-20mA** when you select that input span. The DMM remembers
the function across restarts. Earlier firmware reads the saved function as mA DC.

## The screen

At 12.000 mA, the default view shows **12.000 mA** in the large digits and **50.0%** below.
With the 32–212 °F preset, the same current gives **122.0 °F** and **50.0%**. Choose
**Large digits → Scaled** to put 122.0 °F in the large digits and the current underneath.
REL shows the current difference and hides the absolute mapping until you leave REL.

The tags describe measured current ranges. They cannot establish the cause of an unexpected reading.

| Tag | Default 4–20 mA span | With NAMUR NE43 enabled |
| --- | --- | --- |
| `OPEN` | Magnitude below 1 mA | Same |
| `LOW` | 1 mA up to, but excluding, 4 mA | Above 3.6 mA and below 4 mA |
| `HIGH` | Above 20 mA | Above 20 mA and below 21 mA |
| `FAULT LO` | Disabled | 1 mA through 3.6 mA |
| `FAULT HI` | Disabled | 21 mA and above |
| `OL` | Hardware overload | Same |

On the linear scale, 3.5 mA gives −3.1% and 21 mA gives 106.3%. Reverse current of −1 mA
or less shows `LOW`. At `OPEN` the current stays visible and the DMM suppresses the percentage
and scaled value. The 0–20 mA input treats 0 mA as 0% and ignores the OPEN and NE43 thresholds.
The optional fault bands follow the [NE43 input thresholds](https://bdih-download.endress.com/files/DLA/005056A500261EDC8FAE89D0E9178170/BA01338REN_0721.pdf#page=172).

MIN, MAX and AVG track current. The bar graph and analog dial cover 0–100% of the span
and follow the selected transfer function.

## Settings

Open **MENU → Measurement → 4-20 mA loop** (or **0-20 mA loop**). The instrument saves your changes automatically.

| Row | Choices | What it does |
| --- | --- | --- |
| **Preset** | Custom, 0..100%, 0..60 Hz, 0..2000 ppm, 0..100%RH, 32..212 °F, -40..100 °C, 0..5 "WC, 0..100 psi, 0..16 bar, 0..1000 A, 0..500 kW | Sets **4 mA value**, **20 mA value**, **Unit** and **Resolution** in one step. The row shows **Custom** when no preset matches your settings. |
| **4 mA value** or **0 mA value** | -100000 to 100000 | The value at the bottom of the span (4 mA, or 0 mA with a 0-20 mA input). Left/Right change the last digit. Up/Down change it by 1, or by 100 in whole units. |
| **20 mA value** | -100000 to 100000 | The value at 20 mA. A **4 mA value** above the **20 mA value** maps an inverse (20-4 mA) loop. |
| **Unit** | Auto, %, °F, °C, psi, bar, Pa, kPa, "WC, CFM, GPM, ppm, %RH, Hz, A, kW | The unit after the value. **Auto** shows `%` for 0..100 and no unit otherwise. |
| **Resolution** | 0.1, 1 | One decimal, or whole units for wide spans such as 0..20000 CFM. Choosing 1 rounds both values to whole units. |
| **Input span** | 4-20 mA, 0-20 mA | The current at the bottom of the span. |
| **Transfer** | Linear, Square root | Use **Square root** for a linear differential-pressure signal. Both the percentage and the mapped value follow the square root of the span fraction, limited to 0–100%. At 8 mA on a 4–20 mA input this gives 50% flow. |
| **NAMUR NE43** | Off, On | Shows `FAULT LO` and `FAULT HI`. Applies to a 4-20 mA span only. |
| **Large digits** | mA, Scaled | Which value the large digits show. |
| **Reset to 0-100%** | | Restores the default linear 4–20 mA scale with 0..100%, NAMUR off and mA in the large digits. |

The DMM menu row shows the span, for example `-40..100 °C`.

## CSV logging

**Measurement → Logging → CSV logging** (`DMMnnnnn.CSV`) adds four columns to the per-packet file.

| Column | Content |
| --- | --- |
| `loop_percent` | Percentage after the transfer function, with one decimal place. |
| `loop_value` | The mapped value at the **Resolution** setting (0.1 or whole units), as on the screen. |
| `loop_unit` | The unit, quoted, or empty. |
| `loop_state` | `in_span`, `low`, `high`, `open`, `fault_low`, `fault_high` or `overload`. |

The columns are filled while the 4-20 mA mode shows, and empty in every other function. With the loop
`open`, only `loop_state` is filled. `value_si` keeps
the current in amperes as before.

## Remote control

The same settings are available as `SYST:DMM:CONT` rows. See [SCPI_DESKTOP.md](SCPI_DESKTOP.md#multimeter-4-20-ma-current-loop).

## Credits

Based on [jsquaredz’s contribution](https://github.com/bve/OpenOSC/pull/613) and
[prototype testing by the community](https://github.com/bve/OpenOSC/issues/276).
