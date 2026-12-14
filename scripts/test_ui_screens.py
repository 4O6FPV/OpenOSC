#!/usr/bin/env python3
"""The instrument's main screens in every language through the real views (test/ui_screens), under
AddressSanitizer and UndefinedBehaviorSanitizer:

  python3 scripts/test_ui_screens.py                 # build and run; exit code 1 on a failed gate
  python3 scripts/test_ui_screens.py --screenshots   # also write build/tests/ui_screens/<code>-<screen>.bmp

The Scope (time, FFT and waterfall), its Trigger and Analyze panels, the DMM (digital, analog, live trend
and menus), the generator and its panels, the Bode plot, results and table, the decoder's panels,
table and strip, and a notice, drawn in
each language of locales/languages.json at 320x240 with the firmware's fonts (test/support/lv_conf.h).
A setting, value, reading or state that does not fit (a critical overflow), a label outside its box or
the screen, or a text shortened by its buffer fails the run. Every finding is written to
build/tests/ui_screens/report.tsv. No private files are needed.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import cmsis_dsp  # noqa: E402
import ui_sources  # noqa: E402

BUILD = ROOT / "build/tests/ui_screens"
FLAGS = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-fno-omit-frame-pointer",
         "-DLV_CONF_INCLUDE_SIMPLE=1", "-DOPENOSC_BOARD=703", "-DOPENOSC_TEXT_DIAGNOSTICS=1", "-Itest/support",
         "-Ivendor/lvgl", "-Iinclude", f"-I{cmsis_dsp.INCLUDE}", "-Ivendor/cmsis", *[f"-D{d}" for d in cmsis_dsp.DEFINES]]
CC = ["gcc", "-std=c99", *FLAGS]
CXX = ["g++", "-std=c++17", "-Wall", "-Wextra", "-Werror", *FLAGS]


def prerequisites(text):
    """The prerequisites of a -MMD rule with GCC's escapes (\\ , \\#, $$) undone; [] when it has no rule
    separator (the first colon before whitespace: a drive letter's is not)."""
    rule = re.split(r":(?:\s|$)", text.replace("\\\n", " "), maxsplit=1)
    if len(rule) != 2:
        return []
    return [re.sub(r"\\([ \t#])", r"\1", name).replace("$$", "$") for name in re.findall(r"(?:\\.|[^\s\\])+", rule[1])]


def compile_one(command, source):
    """One object, rebuilt when the source, a header it includes (its -MMD file) or the command changed."""
    source = Path(source) if Path(source).is_absolute() else ROOT / source
    output = BUILD / "objects" / source.relative_to(ROOT).with_suffix(".o")
    depends, stamp = output.with_suffix(".d"), output.with_suffix(".cmd")
    digest = hashlib.sha256("\0".join(command).encode()).hexdigest()
    if output.exists() and depends.exists() and stamp.exists() and stamp.read_text() == digest:
        built = output.stat().st_mtime_ns
        inputs = [ROOT / name for name in prerequisites(depends.read_text())]
        # A complete rule always lists the source; an empty or truncated one rebuilds.
        if source in inputs and all(i.exists() and i.stat().st_mtime_ns <= built for i in inputs):
            return output
    output.parent.mkdir(parents=True, exist_ok=True)
    stamp.unlink(missing_ok=True)
    subprocess.run([*command, "-MMD", "-MF", str(depends), "-c", str(source), "-o", str(output)], cwd=ROOT, check=True)
    stamp.write_text(digest)
    return output


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--screenshots", action="store_true", help="write every screen as a BMP")
    args = parser.parse_args(argv)
    c_sources = ui_sources.lvgl(ROOT) + list(cmsis_dsp.SOURCES)
    cpp_sources = sorted((ROOT / "test/ui_screens").glob("*.cpp")) + ui_sources.ui(ROOT) + ui_sources.COMMON + ui_sources.RESULTS
    with ThreadPoolExecutor() as pool:
        objects = list(pool.map(lambda s: compile_one(CC, s), c_sources))
        objects += list(pool.map(lambda s: compile_one(CXX, s), cpp_sources))
    binary = BUILD / "ui_screens"
    subprocess.run([*CXX, *map(str, objects), "-lm", "-o", str(binary)], cwd=ROOT, check=True)
    command = [str(binary), str(BUILD)] + (["--screenshots"] if args.screenshots else [])
    return subprocess.run(command, cwd=ROOT).returncode


if __name__ == "__main__":
    sys.exit(main())
