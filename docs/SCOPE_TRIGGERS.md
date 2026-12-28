# Scope trigger types

On the Scope screen, select **Trigger** with F3 and open its menu with MENU. Choose **Type**, then set
the source, polarity or slope, levels and time condition. The same menu sets Auto, Normal or Single,
the holdoff and the pretrigger position. After selecting the Trigger card, a short press of F3 cycles the capture mode.
After a finished Single, choosing Auto or Normal in the menu starts capturing at once. F3 keeps the
captured record on screen and prepares the mode for the next RUN.

| Type | Event | Trigger point |
| --- | --- | --- |
| Edge | A rising or falling crossing of one level | The crossing |
| Pulse width | A positive or negative pulse whose width meets the time condition | The trailing crossing |
| Runt | A positive pulse that returns below the low level before crossing the high level, or a negative pulse that returns above the high level before crossing the low level | The return crossing |
| Rise/fall time | A rise through both levels or a fall through both levels whose transition time meets the time condition | The crossing of the second level |
| Video | A composite video sync event: a field, field 1 or 2, any line or one numbered line (PAL/SECAM or NTSC) | The sync pulse's trailing edge |

Pulse width and Rise/fall time can compare against a lower or upper time limit, or test whether the
time falls between or outside two limits. The comparisons are strict. Runt also offers **Any** to
accept any observed width. The two voltage levels should be distinct. With Noise reject enabled, the
signal must move far enough from its starting threshold to arm the next candidate. A pulse that began
before the buffered samples can still qualify if its observed duration alone exceeds the **Greater**
limit or the upper **Outside** limit. The trailing crossing and any noise rejection still have to be
observed.

The F3 card names the selected qualified type. The horizontal marker and top-bar value show the level
at which the trigger is decided. Up and Down on the Trigger card adjust this level. For Runt it is the low level for a positive pulse and the high
level for a negative pulse. For Rise/fall time it is the high level for a rise and the low level for a
fall. Both levels remain editable in the menu. Arrow direction follows the displayed trace if it is
inverted.

## Video

Feed composite video (or its sync) into a channel, choose **Video**, set **Polarity** to the sync
pulses' direction (negative for standard video), and put the level halfway between the sync tips and
the blanking level. **Standard** is PAL/SECAM (625 lines) or NTSC (525 lines). **Sync on** picks:

- **Any field**: the first broad pulse of each vertical interval.
- **Field 1** or **Field 2**: the same, for one field only. Field 1's broad pulses start a whole number
  of lines after the last line sync, field 2's half a line later.
- **Any line**: every line sync pulse.
- **Line**: the start of one numbered line (PAL line 1 begins at field 1's first broad pulse, NTSC line 4
  does).

Pulses are told apart by width. All video events require a sample rate of at least 1 MS/s.
For **Any field**, **Field 1**, **Field 2** and **Line**, the scope searches a timed window that includes
the vertical sync and enough history to identify the requested event. At fast timebases the scope
reduces the sample rate to fit this window in capture memory. At maximum memory depth it may also
reserve part of the record for the search. The actual sample rate and record length are shown on
the instrument and available through `ACQ:SRAT?` and `ACQ:MDEP?`. **Any line** uses the usual
comparator-based capture. Auto waits at least 120 ms for a video event before showing an untriggered
record. Lines in the vertical interval before the broad pulses count from the previous field
(for NTSC lines 1 to 3, the previous frame).

## Holdoff

Signals that repeat in bursts can trigger the scope again inside the same burst, and the trace then
jumps between its pulses. **Holdoff** sets the shortest time from an accepted trigger to the next one.
Choose a value longer than the burst and shorter than the time from one burst to the next: every record
then starts at the first pulse. The first records after RUN can still start inside a burst. The
following ones move to its first pulse.

- Holdoff is Off by default. Its range is 100 µs to 10 s, and it is saved with the other scope settings.
- It counts in real time from the trigger point, for every trigger type, whatever the time/div and the
  sample rate. Between two records the scope also needs the record's own time and a few milliseconds
  to start again, so a holdoff shorter than that changes nothing.
- The scope keeps sampling during the holdoff, and the next record has its whole pretrigger part.
- While the signal keeps triggering, the screen updates at most once per holdoff. Auto starts waiting
  for an edge when the holdoff ends. Its untriggered records start no holdoff.
- RUN, SINGLE or a changed scope setting starts a new acquisition, which takes its first trigger at
  once. Force trigger works during the holdoff.
- Roll has no trigger and ignores the holdoff. **AUTO** switches it off.

## Capture behavior

Normal and Single re-arm after a rejected candidate. Single holds the first qualified record or an
explicitly forced capture. At slow timebases, the qualified types use finite records. Roll is available with Edge.

On a slow edge, noise can make the signal cross the trigger level several times. In Auto and Normal,
Edge checks the samples on both sides of a weak crossing and can re-arm if the signal is moving in the
opposite direction. A clear crossing triggers immediately. On a retry, Auto can use spare
buffer space to look for the next edge. This keeps the selected record length and pretrigger position.

Auto can display an untriggered record when its wait expires. After a rejected comparator event, the
retry budget runs from the start of the first capture. It covers two record durations for Edge and
one for other trigger types, with a minimum of 20 ms (120 ms for Video) and a maximum of 1 s.
If the comparator never fires, the gate still times out after one record duration, bounded
between 20 ms and 1 s.

OpenOSC qualifies these events in the ADC samples around a comparator crossing or in a timed video window. The complete pulse or
transition usually needs to fit in the buffered record along with the samples needed for noise rejection. A longer
timebase, more pretrigger history or a deeper record can help with longer events. Short or isolated
events can fall between samples or during the re-arm interval. A qualified event away from the
comparator crossing can place the trigger outside the requested pretrigger position when the record
cannot fit at that position.

The configurable time range is 1 ns to 1 s. Time qualification counts whole samples at the actual
sample rate (`ACQ:SRAT?`). The smallest usable interval depends on the current timebase and sample rate.

- Counting whole samples introduces up to one sample period of timing uncertainty. A limit that is an
  exact number of samples is compared strictly: a pulse of exactly that many samples is neither shorter
  nor longer.
- One sample period is about 7.1 ns at 140 MS/s and 3.6 ns at 280 MS/s. Qualification also requires
  the signal to cross the configured levels in the observed samples.
- The longest is the history the capture holds before the trigger point: at least the pretrigger part
  of the record, more when the ring has spare memory or the capture waited for the crossing.
- After a rejected candidate the instrument is blind until the next capture is armed: the end of the
  post-trigger part, the search of the record, the restart and the pretrigger fill. A rare runt among
  frequent normal pulses is caught when it falls inside a capture's record around a comparator
  crossing. More frequent events and a longer capture window increase the chance of observing one.

## First edge after an idle interval

For a repeating 1-Wire transaction, set the sweep to **Normal** and the trigger type to **Pulse width**.
Choose **Positive** for an idle-high bus to trigger on the falling edge that starts the next transaction.
For an idle-low signal choose **Negative** to trigger on the rising edge. Select **Greater** and set the
lower limit longer than every idle gap within a transaction, including the gap after the presence pulse,
and shorter than the pause between transactions. The pretrigger history must be long enough to prove
that limit. Use more record memory if the scope cannot observe enough history at the chosen sample rate.
Normal **Edge** arms again after each capture and can also trigger on an edge inside the transaction.
When the transactions have a known longest duration, a [Holdoff](#holdoff) above it does the same with
the **Edge** type.

## SCPI

Each setting below also accepts a query. Voltage and time settings take SI values with optional units.

| Command | Values |
| --- | --- |
| `TRIG:MODE` | `EDGE`, `PULS`, `RUNT`, `SLOP`, `VID` |
| `TRIG:SWE` | `AUTO`, `NORM`, `SING` |
| `TRIG:EDGE:SOUR` | `CHAN1`, `CHAN2` |
| `TRIG:POL` | `POS`, `NEG` |
| `TRIG:WHEN` | `ANY`, `LESS`, `GRE`, `INS`, `OUTS` |
| `TRIG:TIME:LOW`, `TRIG:TIME:UPP` | Lower and upper limit, for example `50us` |
| `TRIG:EDGE:LEV` | Single-level threshold for Edge and Pulse width |
| `TRIG:LEV:LOW`, `TRIG:LEV:HIGH` | Band endpoints for Runt and Rise/fall time |
| `TRIG:EDGE:NREJ` | Noise reject `ON`, `OFF` |
| `TRIG:HOLD` | Holdoff: `0` (off) or 100 µs to 10 s, for example `25ms` |
| `TRIG:VID:STAN` | `PAL` (also `SECAM`), `NTSC` |
| `TRIG:VID:SYNC` | `FIEL` (any field), `ODD` (field 1), `EVEN` (field 2), `ALIN` (any line), `LINE` |
| `TRIG:VID:LINE` | The line for `LINE`: 1 to 625 (PAL), 1 to 525 (NTSC) |

To catch positive pulses shorter than 50 µs on CH1, for example:

```text
TRIG:MODE PULS
TRIG:EDGE:SOUR CHAN1
TRIG:POL POS
TRIG:EDGE:LEV 1.65V
TRIG:WHEN LESS
TRIG:TIME:UPP 50us
SING
```
