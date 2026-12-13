#!/usr/bin/env python3
"""scripts/i18n.py: what it refuses in locale files, how it resolves missing texts and versions, and
that the generated tables are current and reproducible.

  python3 -m unittest discover -s scripts/tests
"""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import i18n  # noqa: E402

ENGLISH = {
    "greeting": "Hello",
    "range": {"full": "Range {value}", "short": "Rng {value}", "note": "The DMM's range."},
    "sample_rate": {"full": "Sample rate", "short": "Rate", "compact": "SR"},
    "between": {"full": "From {low} to {high}", "args": ["low", "high"]},
}


class Locales:
    """A locales/ directory in a temporary folder: languages.json and one file per language."""

    def __init__(self, strings_by_code, complete=None, raw=None):
        self.folder = tempfile.TemporaryDirectory()
        root = Path(self.folder.name)
        complete = complete or {}
        listed = [{"code": code, "complete": complete.get(code, True)} for code in strings_by_code]
        (root / "languages.json").write_text(json.dumps({"schema": 1, "languages": listed}), encoding="utf-8")
        for code, strings in strings_by_code.items():
            document = {"schema": 1, "language": {"code": code, "name": code, "english": code}, "strings": strings}
            (root / f"{code}.json").write_text(json.dumps(document, ensure_ascii=False), encoding="utf-8")
        for name, data in (raw or {}).items():
            (root / name).write_bytes(data)
        self.patch = mock.patch.object(i18n, "LOCALES", root)

    def __enter__(self):
        self.patch.start()
        return self

    def __exit__(self, *exc):
        self.patch.stop()
        self.folder.cleanup()


def load(strings_by_code, **kwargs):
    with Locales(strings_by_code, **kwargs):
        return i18n.load()


def refused(test, strings_by_code, message, **kwargs):
    with test.assertRaises(i18n.LocaleError) as caught:
        load(strings_by_code, **kwargs)
    test.assertIn(message, str(caught.exception))


class Repository(unittest.TestCase):
    def test_locales_valid_and_tables_current(self):
        self.assertEqual([], i18n.stale(), "run python3 scripts/i18n.py generate")

    def test_generation_is_reproducible(self):
        locales = i18n.load()
        self.assertEqual(i18n.render(locales)[:2], i18n.render(i18n.load())[:2])

    def test_english_first_and_languages(self):
        self.assertEqual(["en", "de", "zh-CN", "ru", "es", "uk", "fr", "sk", "it", "ko", "nl", "pl", "fa"], [l.code for l in i18n.load()])  # The supported languages, in menu order.

    def test_release_catalogs_select_one_language_with_english(self):
        for locale in i18n.load():
            with self.subTest(language=locale.code):
                selected = i18n.release_locales(locale.code)
                expected = ["en"] if locale.code == "en" else ["en", locale.code]
                self.assertEqual([entry.code for entry in selected], expected)
                _, _, sizes = i18n.render(selected)
                self.assertEqual(list(sizes), [*expected, "en-XA"])
        with self.assertRaises(i18n.LocaleError):
            i18n.release_locales("unknown")


class Validation(unittest.TestCase):
    def test_missing_translation_of_a_complete_language(self):
        refused(self, {"en": ENGLISH, "ru": {"greeting": "Привет"}}, "missing translation")

    def test_incomplete_language_falls_back_to_english(self):
        locales = load({"en": ENGLISH, "ru": {"greeting": "Привет"}}, complete={"ru": False})
        english, russian = locales
        self.assertEqual(("Привет",) * 3, i18n.resolved(russian, english, "greeting"))
        self.assertEqual(("Sample rate", "Rate", "SR"), i18n.resolved(russian, english, "sample_rate"))
        self.assertIn("missing: range", i18n.report(locales))

    def test_arguments_listed_in_english(self):
        refused(self, {"en": {**ENGLISH, "two": "{a} and {b}"}}, 'list the placeholders in "args"')
        refused(self, {"en": {**ENGLISH, "two": {"full": "{a} and {b}", "args": ["a"]}}}, "must name each placeholder")
        refused(self, {"en": {**ENGLISH, "two": {"full": "{a} and {b}", "args": ["a", "a", "b"]}}}, "must name each placeholder")
        refused(self, {"en": ENGLISH, "ru": {**ENGLISH, "between": {"full": "От {low} до {high}", "args": ["high", "low"]}}},
                '"args" belongs to en.json only')

    def test_reserved_and_colliding_names(self):
        refused(self, {"en": {**ENGLISH, "count": "Count"}}, "the name Count is reserved")
        refused(self, {"en": {**ENGLISH, "level_2": "A", "level2": "B"}}, "the same TextId name Level2")

    def test_registry_and_file_types(self):
        for registry in ([], {"schema": 1, "languages": ["en"]}, {"schema": 1, "languages": [None]},
                         {"schema": 1, "languages": [{"code": 5}]}, {"schema": 1, "languages": [{"code": "en", "complete": "yes"}]}):
            with self.subTest(registry=registry):
                refused(self, {"en": ENGLISH}, "languages.json", raw={"languages.json": json.dumps(registry).encode()})
        refused(self, {"en": ENGLISH}, "expected schema 1", raw={"en.json": b"[]"})

    def test_unknown_identifier(self):
        refused(self, {"en": ENGLISH, "ru": {**ENGLISH, "nonexistent": "?"}}, "unknown identifier 'nonexistent'")

    def test_placeholders_must_match_english(self):
        refused(self, {"en": ENGLISH, "ru": {**ENGLISH, "range": "Предел {valeu}"}}, "placeholders ['valeu'] differ")
        refused(self, {"en": ENGLISH, "ru": {**ENGLISH, "range": {"full": "Предел {value}", "short": "Пр."}}},
                "range.short: placeholders [] differ")

    def test_unbalanced_brace(self):
        refused(self, {"en": {**ENGLISH, "brace": "Set {value"}}, "unbalanced brace")

    def test_too_many_placeholders(self):
        refused(self, {"en": {**ENGLISH, "many": "{a}{b}{c}{d}{e}"}}, "at most")

    def test_text_rules(self):
        for text, message in (("", "empty text"), (" Hello", "white space"), ("Bad\tline", "invalid character"),
                              ("Cafe\u0301", "NFC"), (5, "a text or an object")):
            refused(self, {"en": {**ENGLISH, "bad": text}}, message)

    def test_identifier_form(self):
        refused(self, {"en": {**ENGLISH, "BadKey": "x"}}, "lower_snake_case")

    def test_unknown_variant_field(self):
        refused(self, {"en": {**ENGLISH, "bad": {"full": "x", "tiny": "y"}}}, "unknown field(s) tiny")

    def test_file_encoding(self):
        english = json.dumps({"schema": 1, "language": {"code": "en", "name": "English", "english": "English"},
                              "strings": ENGLISH}).encode()
        for raw, message in ((b"\xef\xbb\xbf" + english, "byte order mark"),
                             (english.replace(b"Hello", b"Hel\xfflo"), "invalid UTF-8"),
                             (english.replace(b'{"greeting"', b'{"greeting": "A", "greeting"'), "duplicate key")):
            with self.subTest(message=message):
                refused(self, {"en": ENGLISH}, message, raw={"en.json": raw})

    def test_unregistered_file(self):
        refused(self, {"en": ENGLISH}, "unregistered file(s) de.json",
                raw={"de.json": json.dumps({"schema": 1}).encode()})

    def test_english_is_first(self):
        refused(self, {"ru": ENGLISH, "en": ENGLISH}, "English (en) is the first language")


class Generation(unittest.TestCase):
    def test_placeholders_numbered_in_the_listed_order(self):
        locales = load({"en": ENGLISH, "ru": {**ENGLISH, "between": "До {high}, от {low}"}})
        header, catalog, _ = i18n.render(locales)
        self.assertIn("Between, // {low}, {high}", header)
        self.assertIn(i18n.c_string("До {1}, от {0}"), catalog)
        self.assertEqual("{{x}} {1}", i18n.numbered("{{x}} {high}", ["low", "high"]))

    def test_rewording_english_keeps_the_argument_order(self):
        russian = {**ENGLISH, "between": "От {low} до {high}"}
        before = i18n.render(load({"en": ENGLISH, "ru": russian}))[1]
        reworded = {**ENGLISH, "between": {"full": "Up to {high}, from {low}", "args": ["low", "high"]}}
        after = i18n.render(load({"en": reworded, "ru": russian}))[1]
        self.assertIn(i18n.c_string("От {0} до {1}"), before)
        self.assertIn(i18n.c_string("От {0} до {1}"), after)
        self.assertIn(i18n.c_string("Up to {1}, from {0}"), after)

    def test_variants_and_texts_shared(self):
        english = load({"en": ENGLISH})[0]
        keys = sorted(english.entries)
        orders = {k: i18n.placeholders(english.entries[k].variants["full"], k) for k in keys}
        data, offsets = i18n.blob(english, english, keys, orders)
        self.assertEqual(3 * len(keys), len(offsets))
        self.assertEqual(1, data.count(b"\0Hello\0"))  # Full = Short = Compact: stored once.
        greeting = keys.index("greeting") * 3
        self.assertEqual(offsets[greeting], offsets[greeting + 2])

    def test_pseudo_locale_is_longer_and_multibyte(self):
        for text in ("Sample rate", "Range {value}", "Brightness"):
            pseudo = i18n.pseudo(text)
            self.assertGreaterEqual(len(pseudo.encode("utf-8")), 1.3 * len(text.encode("utf-8")))
            self.assertTrue(any(ord(ch) > 0x7F for ch in pseudo))
            self.assertEqual(i18n.placeholders(text, "en"), i18n.placeholders(pseudo, "pseudo"))


if __name__ == "__main__":
    unittest.main()
