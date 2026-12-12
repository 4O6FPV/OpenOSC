#!/usr/bin/env python3
"""scripts/test_ui_screens.py: an object is reused only while its -MMD rule is complete and older than
the object, and a failed compile leaves no stamp.

  python3 -m unittest discover -s scripts/tests
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import test_ui_screens as ui  # noqa: E402


class Prerequisites(unittest.TestCase):
    def test_gcc_escapes(self):
        # gcc -MMD for "o x.o" including "a b.h", "c#d.h" and "e$f.h".
        self.assertEqual(ui.prerequisites("o\\ x.o: t.c a\\ b.h c\\#d.h e$$f.h\n"), ["t.c", "a b.h", "c#d.h", "e$f.h"])
        self.assertEqual(ui.prerequisites("/b/x.o: \\\n /s/x.cpp \\\n include/y.hpp\n"), ["/s/x.cpp", "include/y.hpp"])

    def test_drive_letters(self):
        self.assertEqual(ui.prerequisites("C:/b/x.o: C:/s/x.cpp C:\\s\\y.h\n"), ["C:/s/x.cpp", "C:\\s\\y.h"])

    def test_malformed_rules(self):
        for text in ("", "/b/x.o", "/b/x.o:", "/b/x.o:\n"):
            with self.subTest(text):
                self.assertEqual(ui.prerequisites(text), [])


class CompileOne(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        for name, value in (("ROOT", self.root), ("BUILD", self.root / "build")):
            patcher = mock.patch.object(ui, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)
        self.source = self.root / "src/x.cpp"
        self.header = self.root / "include/my header.hpp"
        for path in (self.source, self.header):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("")
        self.output = self.root / "build/objects/src/x.o"

    def build(self, rule):
        """Runs compile_one with a compiler that writes the object and `rule` as its -MMD file."""
        def compiler(args, **kwargs):
            self.output.write_bytes(b"object")
            Path(args[args.index("-MF") + 1]).write_text(rule)
        with mock.patch.object(ui.subprocess, "run", side_effect=compiler) as run:
            ui.compile_one(["g++"], self.source)
        return run.called

    def test_reuse_and_rebuild(self):
        complete = f"{self.output}: {self.source} include/my\\ header.hpp\n"
        self.assertTrue(self.build(complete))
        self.assertFalse(self.build(complete))  # up to date
        later = self.output.stat().st_mtime_ns + 1_000_000
        os.utime(self.header, ns=(later, later))
        self.assertTrue(self.build(complete))   # the header (a path with a space) changed

    def test_incomplete_rules_rebuild(self):
        for rule in (f"{self.output}:\n", f"{self.output}: include/my\\ header.hpp\n", "garbage"):
            with self.subTest(rule):
                self.output.unlink(missing_ok=True)
                self.assertTrue(self.build(rule))  # writes the rule
                self.assertTrue(self.build(rule))

    def test_failed_compile_leaves_no_stamp(self):
        self.build(f"{self.output}: {self.source}\n")
        stamp = self.output.with_suffix(".cmd")
        self.assertTrue(stamp.exists())
        with mock.patch.object(ui.subprocess, "run", side_effect=subprocess.CalledProcessError(1, "g++")), \
                self.assertRaises(subprocess.CalledProcessError):
            ui.compile_one(["g++", "-DCHANGED"], self.source)
        self.assertFalse(stamp.exists())


if __name__ == "__main__":
    unittest.main()
