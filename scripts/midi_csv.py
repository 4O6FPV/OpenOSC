#!/usr/bin/env python3
"""MIDI bytes as an Arbitrary waveform for the Generator (docs/DECODER_MIDI.md).

One CSV point is one MIDI bit (32 us), so the table plays at 31250 S/s: START, eight data bits LSB
first, STOP, then idle to the end of the table, which then repeats. The Generator only loops, so the
table suits a MIDI clock (one 0xF8 per table) and messages that may repeat: a fixed controller value,
a program change, All Notes Off.

  midi_csv.py clock 120                      a MIDI clock at 120 BPM (one F8 every 651 points)
  midi_csv.py bytes "B0 7B 00" --points 1024 All Notes Off on channel 1, about 30 times a second
  midi_csv.py bytes "C0 05"                  Program Change 6 (program 5) on channel 1

The default wiring needs only the Generator: its output to DIN pin 4 through 47-100 ohms, its ground to
pin 5, so current flows (a 0 bit) while the output is high: idle is code 0. --idle-high writes the
usual polarity for a driver of your own (idle code 4095, a 0 bit at code 0).
"""
import argparse
import pathlib
import sys

BAUD = 31250
LIMITS = {"703": (2, 1024), "706": (20, 255)}  # Points per table (ArbitraryLimits).


def bits(data):
    for b in data:
        yield 0  # START
        for i in range(8):
            yield (b >> i) & 1
        yield 1  # STOP


def table(data, points, idle_high):
    line = list(bits(data))
    if points < len(line):
        raise ValueError(f"{len(data)} bytes need {len(line)} points, more than {points}")
    line += [1] * (points - len(line))  # Idle (mark) to the end of the table.
    mark, space = (4095, 0) if idle_high else (0, 4095)
    return [mark if b else space for b in line]


def parse_bytes(text):
    out = []
    for token in text.replace(",", " ").split():
        value = int(token, 16)
        if not 0 <= value <= 255:
            raise ValueError(f"byte {token} is not 00..FF")
        out.append(value)
    if not out:
        raise ValueError("no bytes")
    return out


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--board", choices=LIMITS, default="703", help="ZT703S (1024 points) or ZT706S (255)")
    parser.add_argument("--idle-high", action="store_true", help="idle at code 4095 (a driver of your own)")
    parser.add_argument("-o", "--output", help="the CSV file (default: a name ending in _31250Sps.csv)")
    sub = parser.add_subparsers(dest="command", required=True)
    clock = sub.add_parser("clock", help="a MIDI clock: 24 F8 bytes a quarter note")
    clock.add_argument("bpm", type=float)
    raw = sub.add_parser("bytes", help="MIDI bytes in hex, repeated")
    raw.add_argument("hex")
    raw.add_argument("--points", type=int, help="table length (default: the board's maximum)")
    args = parser.parse_args(argv)
    low, high = LIMITS[args.board]
    try:
        if args.command == "clock":
            points = round(BAUD * 60 / (24 * args.bpm))
            if not low <= points <= high or points < 10:
                slowest = BAUD * 60 / (24 * high)
                raise ValueError(f"{args.bpm:g} BPM needs {points} points; this board plays {slowest:.1f} BPM or faster")
            data = [0xF8]
            name = f"MIDI_Clock_{BAUD * 60 / (24 * points):.1f}bpm_{BAUD}Sps.csv"
        else:
            data = parse_bytes(args.hex)
            points = args.points or high
            if not low <= points <= high:
                raise ValueError(f"--points must be {low}..{high} on this board")
            name = "MIDI_" + "".join(f"{b:02X}" for b in data)[:24] + f"_{BAUD}Sps.csv"
        codes = table(data, points, args.idle_high)
    except ValueError as error:
        print(f"midi_csv: {error}", file=sys.stderr)
        return 2
    path = pathlib.Path(args.output or name)
    with path.open("w", newline="\n") as f:
        f.write(f"# MIDI {' '.join(f'{b:02X}' for b in data)} at {BAUD} S/s, {points} points, "
                f"repeats every {points / BAUD * 1000:.2f} ms, idle {'high' if args.idle_high else 'low'}\n")
        f.write("code\n")
        f.writelines(f"{c}\n" for c in codes)
    print(f"{path}: {points} points, every {points / BAUD * 1000:.2f} ms")
    return 0


if __name__ == "__main__":
    sys.exit(main())
