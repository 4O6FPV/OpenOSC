#!/usr/bin/env python3
"""MIDI bytes as an Arbitrary waveform for the Generator (docs/DECODER_MIDI.md).

One CSV point is one MIDI bit (32 us), so the table plays at 31250 S/s: START, eight data bits LSB
first, STOP, then idle to the end of the table, which then repeats. The Generator only loops, so the
table suits a MIDI clock (one 0xF8 per table) and messages that may repeat: a fixed controller value,
a program change, All Notes Off.

  midi_csv.py clock 120                      a MIDI clock at 120 BPM (one F8 every 651 points)
  midi_csv.py bytes "B0 7B 00" --points 1024 All Notes Off on channel 1, about 30 times a second
  midi_csv.py bytes "C0 05"                  Program Change 6 (program 5) on channel 1

For a local Generator-to-Scope test, select inverted idle in the decoder (idle code 0).
Use --idle-high for normal UART polarity (idle code 4095). A DIN input needs a MIDI OUT driver.
"""
import argparse
import math
import pathlib
import sys
import zlib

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
    parser.add_argument("--idle-high", action="store_true", help="idle at code 4095 (normal UART polarity)")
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
            if not math.isfinite(args.bpm) or args.bpm <= 0:
                raise ValueError("BPM must be finite and positive")
            period = BAUD * 60 / 24
            low = max(low, 10)  # One complete 8N1 character.
            length = period / args.bpm
            if not math.isfinite(length) or not low <= round(length) <= high:
                raise ValueError(f"clock tempo must be about {period / high:.1f} to {period / low:.1f} BPM on this board")
            points = round(length)
            data = [0xF8]
            name = f"MIDI_Clock_{period / points:.1f}bpm_{BAUD}Sps.csv"
        else:
            data = parse_bytes(args.hex)
            points = args.points if args.points is not None else high
            if not low <= points <= high:
                raise ValueError(f"--points must be {low}..{high} on this board")
            label = bytes(data[:12]).hex().upper()
            if len(data) > 12:
                label += f"_{zlib.crc32(bytes(data)):08X}"
            if args.points is not None or args.board != "703":
                label += f"_{points}pts"
            name = f"MIDI_{label}_{BAUD}Sps.csv"
        codes = table(data, points, args.idle_high)
    except ValueError as error:
        print(f"midi_csv: {error}", file=sys.stderr)
        return 2
    if args.idle_high:
        name = name.replace("MIDI_", "MIDI_High_", 1)
    path = pathlib.Path(args.output or name)
    with path.open("w", newline="\n") as f:
        # ArbitraryCsv limits even comment lines to 64 bytes. Keep the header independent of payload size.
        f.write(f"# MIDI {BAUD} S/s, {points} points, idle {'high' if args.idle_high else 'low'}\n")
        f.write("code\n")
        f.writelines(f"{c}\n" for c in codes)
    print(f"{path}: {points} points, every {points / BAUD * 1000:.2f} ms")
    return 0


if __name__ == "__main__":
    sys.exit(main())
