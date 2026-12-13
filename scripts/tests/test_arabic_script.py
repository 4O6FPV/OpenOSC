#!/usr/bin/env python3
"""Arabic-script texts as the catalog stores them (scripts/arabic_script.py)."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import arabic_script  # noqa: E402
import i18n  # noqa: E402

LRM = "‎"


def codes(text):
    return [f"{ord(c):04X}" for c in text]


class Shaping(unittest.TestCase):
    def test_contextual_forms(self):
        # fa (initial) + alef (final) | reh (isolated: alef does not join forward) | seen (initial) + yeh (final).
        self.assertEqual(codes(arabic_script.shape("فارسی")), ["FED3", "FE8E", "FEAD", "FEB3", "FBFD"])
        # The Persian letters of the FB50 block: pe, tcheh, jeh, gaf, keheh, Farsi yeh.
        self.assertEqual(codes(arabic_script.shape("پچژگکی")), ["FB58", "FB7D", "FB8B", "FB94", "FB91", "FBFD"])

    def test_zero_width_non_joiner_breaks_the_join_and_is_dropped(self):
        joined, broken = arabic_script.shape("میگیرد"), arabic_script.shape("می‌گیرد")
        self.assertNotIn("‌", broken)
        self.assertEqual(codes(joined)[:2], ["FEE3", "FBFF"]) # meem initial, yeh medial
        self.assertEqual(codes(broken)[:3], ["FEE3", "FBFD", "FB94"]) # yeh final, gaf initial

    def test_lam_alef_ligature(self):
        self.assertEqual(codes(arabic_script.shape("لا")), ["FEFB"])
        self.assertEqual(codes(arabic_script.shape("بالا")), ["FE91", "FE8E", "FEFB"]) # after alef: isolated
        self.assertEqual(codes(arabic_script.shape("سلام")), ["FEB3", "FEFC", "FEE1"]) # after seen: final

    def test_combining_marks_are_refused(self):
        with self.assertRaises(arabic_script.ScriptError):
            arabic_script.shape("تُن")

    def test_other_scripts_are_unchanged(self):
        for text in ("Up {time}", "Русский", "简体中文", "한국어", "{{literal}}"):
            self.assertEqual(arabic_script.displayed(text), text)

    def test_placeholders_stay_left_to_right(self):
        shaped = arabic_script.displayed("روشن {time}")
        self.assertTrue(shaped.endswith(LRM + "{time}" + LRM))
        self.assertEqual(arabic_script.displayed("{{a}} و"), arabic_script.shape("{{a}} و")) # Literal braces.


class Catalog(unittest.TestCase):
    def test_persian_texts_are_stored_shaped(self):
        locales = i18n.load()
        persian = next(locale for locale in locales if locale.code == "fa")
        used = set(i18n.characters([persian], pseudo_too=False))
        letters = [c for c in used if 0x0620 <= c <= 0x06FF and chr(c).isalpha()]
        self.assertEqual(letters, [], "base letters reach the firmware unshaped")
        self.assertNotIn(0x200C, used)
        self.assertIn(0x200E, used)
        self.assertIn("\\357\\273\\223\\357\\272\\216", (ROOT / "src/i18n/catalog.cpp").read_text(encoding="utf-8")) # The shaped name.


if __name__ == "__main__":
    unittest.main()
