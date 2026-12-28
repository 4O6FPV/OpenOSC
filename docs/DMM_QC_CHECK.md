# DMM QC check

Use the multimeter to sort components or check a source against a reference. The screen shows the result immediately. OpenOSC counts and logs each check once the reading settles. The original QC feature was contributed by Nikonist.

## Set up a check

1. Select the measurement function in the DMM. Use F1 for voltage, F2 for resistance or capacitance, F3 for current, or F4 for mV, mA or temperature. QC is unavailable for continuity, diode and the 4–20 mA loop. With a [current clamp](DMM_CURRENT_CLAMP.md) scale selected, F1 and F4 check amperes.
2. Hold the key for the selected function for one second. QC turns on and opens the settings for that function. You can also edit these settings from **Measurement → QC check** while QC is off.
3. Choose a method. For **Nominal ± tolerance**, measure a reference and select a tolerance from 0.1% to 50%. For **Min and Max**, measure the two limits in either order. Both endpoints are included.
4. To measure a value, highlight **Nominal**, **Min** or **Max** and press MENU. Watch the live value in the field. Keep the probes on the reference and press MENU again to save it. Another key cancels capture.
5. Choose **PASS / FAIL** or the low, OK and high indications under **Display**. On a ZT703S with a Wireless Module, **Beep** gives a short tone for a pass and two lower tones for a fail, at **Settings → Wireless Module → Beeper → Tone pitch**. While **Beep** is on and the module's buzzer is unavailable, the row reads **Beep: No module**. The switch still works and keeps your choice. The ZT706S menu leaves this row out.
6. Press F4 to go back. The digital view shows the result, limits and counts. The QC indicator next to LIVE or HOLD shows the method and changes colour in the digital, analog and trend views.

Each function has its own settings in `/openosc/SETTINGS/qc.json`. **Reset settings** resets just the selected function. QC starts off after a restart.

## Check a series

Keep the probes on each part until it registers. A pass requires three consecutive steady readings and a fail requires five. OpenOSC checks the spread across the whole sequence. A change in the live colour alone does not add an entry. The counters and sound follow the saved readings.

Lift the probes between parts. An overload (OL), missing reading or a value below one fifth of the nearer limit's magnitude rearms the counter. When the limits include zero, only an invalid or missing reading rearms it. A stable pass sufficiently far from a previous fail can also register on a floating input.

**An open component can look like disconnected probes.** OL and readings near zero outside a nonzero range can go uncounted. Check for these cases separately. At a nominal value of zero the window uses the function's smallest unit. For example, 5% in V DC gives ±0.5 mV.

QC uses the absolute measurement even when REL shows a difference. The menu and manual HOLD pause counting. With an automatic HOLD snapshot the digits and their colour follow the snapshot while QC continues to check fresh measurements. Temperature limits and readings follow the DMM's display unit. Percentage limits are calculated in degrees Celsius.

To finish the series, hold the same key again or tap any of F1–F4. The first tap ends QC and keeps the current function. Leaving the DMM, including via SCPI, also ends the series.

## Statistics

While a check is on, **Measurement → QC check → Statistics** summarises the parts counted since the limits were set: the number of parts, PASS and FAIL with the pass rate, the mean, the standard deviation (σ), the minimum and maximum, and the process capability on the F2 and F3 cards:

- **Cp** = (upper − lower limit) ÷ 6σ: how narrow the spread is against the tolerance.
- **Cpk** = the distance from the mean to the nearer limit ÷ 3σ: Cp with an off-centre batch counted.

Each card is dark green from 1.33, dark amber from 1.0 and red below, with white text; "--" means there are too few parts or no spread yet. Under the figures, one line says what the two mean together, for example "Narrow and centred: very good" or "Spread OK, too near the upper limit: parts will fail". A line too long for the screen scrolls. Resistance and capacitance checks count parts ("Parts 50", "parts will fail"); voltage, current and temperature checks count readings ("Readings 50", "readings out of limits").

A histogram shows the parts between the limits, with a quarter of the tolerance on each side; parts beyond the limits are red, and a `<` or `>` marks values past the histogram's ends. With the tolerance method, a dotted line marks the nominal value. Below 30 parts, Cp and Cpk are marked as approximate. Checking goes on while the page is open: each new part is counted, logged and added to the figures.

**F1 Parts** chooses the parts used: all of them, or the last 25, 50, 100 or 200 (the newest 200 are always kept, so changing it needs no new parts). It is kept with each function's QC settings in `qc.json`.

**Cpk on DMM**, a row of the QC check menu (there also while the check is off), shows Cpk beside the PASS and FAIL counts on the DMM screen's QC band, over the same parts.

The statistics start again when QC is turned on and when the limits change; the PASS and FAIL counts are not affected by that.

In **Log files**, F1 shows the same page for the selected saved log, over the parts after its last change of limits. F1 chooses all of them or the last 25 to 200 again; Up/Left and Down/Right show the previous and next log in the list, and F4 goes back to the list on the log shown last. The CSV format is unchanged.

## Review and export results

Open **Measurement → QC check → Log files** to see the newest 200 saved logs. Press MENU to open a file, or F1 to see its statistics. In the viewer, use Up and Down to move one row, F1 and F2 to change pages, F3 to jump to the first or last row and F4 to go back. In the file list, F3 deletes the selected log and F2 deletes all QC logs, including older ones outside the list. Both actions require confirmation.

OpenOSC appends each settled reading to `/openosc/LOGS/QCWORK.TMP`. It renames the file to `QCnnnnn.CSV` when the series ends or the file reaches the viewer's row limit. After an interruption, it tries to finalize the working file when writable storage returns. If storage is unavailable, the screen can still show a verdict, but counting and logging pause. Wait for storage to return before testing the next part.

CSV values use volts, amperes, ohms, farads and degrees Celsius, including when the display shows mV, mA or °F. Row zero records the settings at the start of a file and after a change of limits. The nominal field is empty for min/max checks. Each numbered row contains the measured value and the limits used for that check.

```csv
# OpenOSC QC check results
number,function,result,value,low,high,unit,method
0,voltage_dc,SETUP,5,4.75,5.25,V,tolerance 5.0%
1,voltage_dc,PASS,5.012,4.75,5.25,V,
2,voltage_dc,FAIL,5.31,4.75,5.25,V,
```
