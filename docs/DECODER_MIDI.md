# MIDI decoder

The Scope decodes MIDI 1.0 (DIN, 31250 baud, 8N1) on one channel. Select **Analyze → Decoder → Protocol → MIDI**.

## Connect the probe

A DIN MIDI link uses a current loop. For a voltage measurement, probe the UART side of the receiver's optocoupler or the sender's UART output before the MIDI line driver. Use the local logic ground on the same side of the isolation barrier. Keep the probe ground off the DIN signal pins. See the MIDI Association's [electrical specification](https://midi.org/5-pin-din-electrical-specs).

Select the input channel and set **Idle level** to **High** for a normal UART signal. Choose **Inverted** for an idle-low signal. MIDI shares the input channel and polarity with UART (`DEC:UART:SOUR` and `DEC:UART:POL`). Its baud rate and frame format are fixed.

Use at least 10 samples per bit (312.5 kS/s). A 512K record at this rate holds about 1.7 s. Include at least 320 µs of idle before the first byte. The decoder marks earlier bytes as fragments until it finds this gap. After a framing error it waits for the same idle period to regain synchronization. Each record holds up to 512 decoded events and 4096 payload bytes.

## What the table shows

| Message | ID | DATA | Detail |
| --- | --- | --- | --- |
| Note On / Off | channel 1–16 | `On C4 100`, `Off C4 64` | Note number and velocity. Note On with velocity 0 appears as Off. Detail identifies the original status. |
| Poly Pressure | channel | `PAT C4 30` | |
| Control Change | channel | `CC7 100` | the controller's name (Volume, Sustain, All Notes Off, ...) |
| Program Change | channel | `PC 5` | the program, also counted from 1 |
| Channel Pressure | channel | `CAT 30` | |
| Pitch Bend | channel | `PB +1024` | −8192 to +8191 |
| System Common | `--` | `MTC 3:5`, `SPP 64`, `Song 2`, `Tune` | |
| Real-time | `--` | `Clock`, `Start`, `Cont`, `Stop`, `ASens`, `Reset` | |
| SysEx | `--` | `SysEx 7E 7F 06 01 F7` | universal, non-commercial or the manufacturer ID, and the length |

Notes are named with middle C (60) as C4. Some manufacturers call it C3.

- **Running status.** A sender may leave out a repeated channel status. These messages show their status as usual, and Detail says "running status". System Common, SysEx and System Reset cancel running status. Data bytes with no status before them show as a `fragment`.
- **Real-time bytes** may arrive in the middle of another message. They get their own row, listed after the message they interrupted.
- **SysEx** runs from `F0` to `EOX` (`F7`). A long dump continues on `CONT` rows every 255 bytes. Open Detail on the first row for the full stored message or on a continuation for that segment.

| Status | Meaning |
| --- | --- |
| `FE` | Framing error at the stop bit |
| `CUT` | The record ended inside a message or another status interrupted it |
| `EOX?` | Another status ended a SysEx without `F7` |
| `UND` | Undefined status (`F4`, `F5`, `F9`, `FD`) or stray `F7` |
| `EVT>` | The record exceeded the event or payload capacity |

The CSV export names the events `midi_message`, `midi_realtime`, `midi_sysex` and `midi_fragment`. The `id_hex` column gives the status byte, including a carried running status, and stays blank for fragments. The `data_hex` column contains the bytes as received.

## Test with the Generator

For a local loopback test, connect GEN to CH1. The Arbitrary waveform repeats the same table at 31250 S/s, with one point per bit (32 µs). The ZT703S accepts up to 1024 points and the ZT706S up to 255. Leave at least 10 idle points at the end so the decoder can synchronize on the next repetition. For example, 100 bytes fit on the ZT703S and 24 on the ZT706S with this gap.

Run `scripts/midi_csv.py` from the repository root. The following commands create a clock, an All Notes Off message and a Program Change message. A clock table sends one `F8` per repetition, with 24 clocks per quarter note. At 120 BPM this takes 651 points, which fits on the ZT703S only. The lowest clock tempos are about 76.3 BPM on the ZT703S and 306.4 BPM on the ZT706S.

```sh
python3 scripts/midi_csv.py clock 120              # 651 points at 31250 S/s
python3 scripts/midi_csv.py bytes "B0 7B 00"       # All Notes Off on channel 1, 1024 points
python3 scripts/midi_csv.py --board 706 bytes "C0 05" --points 255
```

1. Copy the CSV to `/openosc/AWG` and [load it in the Generator](AWG.md). Accept the 31250 S/s rate suggested by the filename.
2. Select CH1 in the MIDI decoder. Use **Idle level → Inverted** with the default idle-low tables or **High** if you passed `--idle-high` before the command.
3. Enable the output and capture at least two repetitions. The clock example should show a `Clock` row every 20.83 ms.

For external equipment use a compatible, buffered MIDI OUT interface following the [DIN electrical specification](https://midi.org/5-pin-din-electrical-specs). Check the interface input levels and polarity before use. The generator output is intended for local waveform tests. Direct connection to a DIN input has not been verified.
