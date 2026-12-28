# MIDI decoder

The Scope decodes MIDI 1.0 (DIN, 31250 baud, 8N1) on one channel. Select **Analyze → Decoder → Protocol → MIDI**.

## Connect the probe

A MIDI cable carries a 5 mA current loop, not a logic signal, so probe it where it is a voltage:

- **At the receiver:** the optocoupler's output (for example a 6N138 or H11L1, the pin that goes to the UART RX). It idles high. This is the cleanest place.
- **At a sender:** DIN pin 5 against the sender's ground (pin 2 or the shield), with the cable plugged into a receiver. It idles high, about 5 V or 3.3 V, and drops to about 1 V while a 0 bit is sent. Set the threshold half way.

Do not put the probe ground on pin 4 or 5 of a cable between two devices: the loop is isolated at the receiver, and the probe's ground is the meter's.

**MIDI line** selects the channel. **Idle level** is **High** for both places above. Choose **Inverted** for a line that idles low, such as the Generator wiring described below. The UART decoders share this setting (`DEC:UART:POL`).

Use at least 10 points a bit: 312.5 kS/s or more. A 512K record at 312.5 kS/s holds about 1.7 s of MIDI. Decoding starts once the line has been idle for a whole character, so a record that begins in a dense stream of back-to-back bytes shows them as a fragment until the first pause.

## What the table shows

| Message | ID | DATA | Detail |
| --- | --- | --- | --- |
| Note On / Off | channel 1–16 | `On C4 100`, `Off C4 64` | the note number, the velocity; Note On with velocity 0 is named a Note Off |
| Poly Pressure | channel | `PAT C4 30` | |
| Control Change | channel | `CC7 100` | the controller's name (Volume, Sustain, All Notes Off, ...) |
| Program Change | channel | `PC 5` | the program, also counted from 1 |
| Channel Pressure | channel | `CAT 30` | |
| Pitch Bend | channel | `PB +1024` | −8192 to +8191 |
| System Common | `--` | `MTC 3:5`, `SPP 64`, `Song 2`, `Tune` | |
| Real-time | `--` | `Clock`, `Start`, `Cont`, `Stop`, `ASens`, `Reset` | |
| SysEx | `--` | `SysEx 7E 7F 06 01 F7` | universal, non-commercial or the manufacturer ID, and the length |

Notes are named with middle C (60) as C4. Some manufacturers call it C3.

- **Running status.** A sender may leave out a repeated channel status. These messages show their status as usual, and Detail says "running status". System Common and SysEx messages cancel running status. Data bytes with no status before them show as a `fragment`.
- **Real-time bytes** may arrive in the middle of another message. They get their own row, listed after the message they interrupted.
- **SysEx** runs from `F0` to `EOX` (`F7`). A long dump continues on `CONT` rows every 255 bytes.

Status codes: `FE` stop bit at space; `CUT` the record ended inside the message, or another status interrupted it; `EOX?` a SysEx ended by another status; `UND` an undefined status (`F4`, `F5`, `F9`, `FD`) or an `F7` with no SysEx.

The CSV export names the events `midi_message`, `midi_realtime`, `midi_sysex` and `midi_fragment`, with the status in `id_hex` and the bytes as received in `data_hex`.

## Send MIDI from the Generator

The Generator's Arbitrary waveform can send a few MIDI bytes. Each CSV point is one bit (32 µs), and the table plays at 31250 S/s. The table repeats endlessly, and its length is limited: 1024 points (about 100 bytes, 32.8 ms) on the ZT703S, 255 points (25 bytes, 8.2 ms) on the ZT706S. So it can't play a melody. Use it for:

- **A MIDI clock.** One `F8` byte per table, so the table length sets the tempo: BPM = 31250 × 60 / (24 × points). 651 points give 120.0 BPM. The slowest tempo is 76.3 BPM on the ZT703S and 306 BPM on the ZT706S.
- **Messages that may repeat:** a fixed controller value, a Program Change, All Notes Off (`B0 7B 00`).
- **Tests:** a device's MIDI input, a receiver you built, the decoder itself.

`scripts/midi_csv.py` writes the CSV, with a filename ending in `_31250Sps.csv` so the Generator offers the right rate:

```sh
python3 scripts/midi_csv.py clock 120              # MIDI_Clock_120.0bpm_31250Sps.csv, 651 points
python3 scripts/midi_csv.py bytes "B0 7B 00"       # All Notes Off on channel 1, 1024 points
python3 scripts/midi_csv.py --board 706 bytes "C0 05" --points 255
```

Copy the file to `/openosc/AWG` and load it as described in [AWG.md](AWG.md).

### Wiring

The Generator has no +5 V for the usual loop, so by default the script writes the table for this wiring:

- Generator output → 47–100 Ω → DIN pin 4
- Generator ground → DIN pin 5

Current flows while the output is high, which the receiver reads as a 0 bit, so the table idles at code 0 and the line rests when the output is off. To decode this line with the Scope, set **Idle level** to **Inverted**.

With a buffer of your own (a transistor or a 74HCT gate powered from 5 V, wired as the MIDI specification shows), use `--idle-high` instead.

The ZT703S DAC reaches about 2.5 V, and its output current is not specified. A standard receiver has 220 Ω in its loop, which gives roughly 5 mA, enough for most optocouplers but marginal. If a device does not respond, use a buffer. The ZT706S module's output voltage has not been measured.
