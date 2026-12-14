# FFT waterfall

The **Waterfall** view shows the Scope's FFT over time. Each displayed record adds one row of
colors. Frequency runs from left to right, as in the **FFT** view. New rows are written from the
top down, and a white sweep line marks where the next row goes. When the plot is full, the sweep
returns to the top and replaces the oldest rows in place.

Select **Analyze → Display → View → Waterfall**, or send `DISP:CONT VIEW,4`. The theme stores the
view as `"mode": "waterfall"` in `plot`.

## Reading the plot

The strip below the rows shows the frequency at the left and right edges, the FFT source, its
coupling and window, and the transform length. A tick marks each horizontal division when the grid
is on. The footer shows the peak frequency and the frequency span of one division.

With the dBFS scale, colors run from black at −80 dBFS through blue, cyan, green, yellow and red
to white at 0 dBFS. With the linear scale, the same colors run from zero to the ADC's full-scale
amplitude, so a color means the same amplitude in every row.

Each row comes from one record, so the time between rows follows the acquisition. It depends on the
time/div, the record length, the trigger and the other work the instrument is doing. Triggered
records can have gaps between them. The vertical axis therefore has no time labels.

## Settings

Use **Analyze → Display → FFT settings** to select the source, window, scale, Remove DC,
Full rate and FFT averages. With averaging on, each row shows the running mean at the time of its
record. **Zoom** and **Pan** in **Analyze → Display → Zoom & pan** select the part of the spectrum shown.

The rows are cleared when the frequency axis or the colors would change their meaning:

- another FFT source, window, scale, Remove DC or Full rate setting;
- another zoom, pan or square grid setting;
- another acquisition timebase, sample rate, or bin spacing;
- another input range, coupling, probe setting, or calibration for the FFT source;
- another view, or **Analyze → Display → History → Clear history and reference**.

Digital trace gain, trace position, and persistence settings leave the rows in place.

## RUN, HOLD and Single

In RUN, each displayed record adds a row. HOLD freezes the rows. Repainting the held record adds no row.
A Single capture adds the row of its record. After a zoom or another setting clears the rows of a held
view, the held record provides the first row.

`WAV:SPEC?` returns the newest spectrum in this view, as it does in **FFT**.

## Limits

This first version is display-only. It has no cursors, THD readout, history export or audio
recording. The rows share memory with the time-domain persistence trails, which the Waterfall view
does not use.
