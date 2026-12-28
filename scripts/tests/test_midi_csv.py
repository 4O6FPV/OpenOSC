import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import midi_csv  # noqa: E402


def decode(codes, idle_high):
    """Reads the table back as a receiver would: bytes from START bits, LSB first."""
    mark = 4095 if idle_high else 0
    bits = [1 if c == mark else 0 for c in codes]
    out, i = [], 0
    while i + 10 <= len(bits):
        if bits[i] == 0:
            value = sum(bits[i + 1 + k] << k for k in range(8))
            assert bits[i + 9] == 1, "stop bit"
            out.append(value)
            i += 10
        else:
            i += 1
    return out


class MidiCsvTest(unittest.TestCase):
    def test_bytes_round_trip(self):
        for idle_high in (False, True):
            codes = midi_csv.table([0x90, 0x3C, 0x64], 100, idle_high)
            self.assertEqual(100, len(codes))
            self.assertEqual([0x90, 0x3C, 0x64], decode(codes, idle_high))
            self.assertEqual(4095 if idle_high else 0, codes[-1])  # Idle at the end.

    def test_default_idle_is_low(self):
        codes = midi_csv.table([0xF8], 20, False)
        self.assertEqual(4095, codes[0])  # START: current flows.
        self.assertEqual(0, codes[19])

    def test_too_many_bytes(self):
        with self.assertRaises(ValueError):
            midi_csv.table([0] * 11, 100, False)

    def test_generator_line_limit_at_maximum_payload(self):
        with tempfile.TemporaryDirectory() as d:
            out = pathlib.Path(d, "table.csv")
            for board, points in (("703", 1024), ("706", 255)):
                data = [0xF8] * (points // 10)
                args = ["--board", board, "--idle-high", "-o", str(out), "bytes", "F8 " * len(data)]
                self.assertEqual(0, midi_csv.main(args))
                lines = out.read_bytes().splitlines()
                self.assertLessEqual(max(map(len, lines)), 64)
                self.assertEqual(points, len(lines) - 2)
                self.assertEqual(data, decode([int(x) for x in lines[2:]], True))

    def test_invalid_input_leaves_output_untouched(self):
        with tempfile.TemporaryDirectory() as d:
            out = pathlib.Path(d, "table.csv")
            args = ["-o", str(out)]
            for bpm in ("0", "-10", "nan", "inf", "1e-309", "10000"):
                self.assertEqual(2, midi_csv.main(args + ["clock", bpm]))
            self.assertEqual(2, midi_csv.main(args + ["bytes", "F8", "--points", "0"]))
            self.assertFalse(out.exists())

    def test_clock_file(self):
        with tempfile.TemporaryDirectory() as d:
            out = pathlib.Path(d, "clock.csv")
            self.assertEqual(0, midi_csv.main(["-o", str(out), "clock", "120"]))
            lines = out.read_text().splitlines()
            self.assertLessEqual(max(map(len, lines)), 64)
            codes = [int(x) for x in lines[2:]]
            self.assertEqual(651, len(codes))  # 31250 * 60 / (24 * 120)
            self.assertEqual([0xF8], decode(codes, False))
            self.assertEqual(2, midi_csv.main(["-o", str(out), "clock", "60"]))  # Slower than 1024 points.
            self.assertEqual(2, midi_csv.main(["--board", "706", "-o", str(out), "clock", "120"]))

    def test_default_name_suggests_the_rate(self):
        with tempfile.TemporaryDirectory() as d:
            cwd = pathlib.Path.cwd()
            try:
                import os
                os.chdir(d)
                self.assertEqual(0, midi_csv.main(["bytes", "B0 7B 00"]))
                self.assertTrue(pathlib.Path(d, "MIDI_B07B00_31250Sps.csv").exists())
                for tail in ("FA", "FC"):
                    self.assertEqual(0, midi_csv.main(["bytes", "F8 " * 12 + tail]))
                self.assertEqual(3, len(list(pathlib.Path(d).glob("MIDI_*_31250Sps.csv"))))
            finally:
                os.chdir(cwd)


if __name__ == "__main__":
    unittest.main()
