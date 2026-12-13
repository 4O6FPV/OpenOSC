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

    def test_default_image_leaves_out_languages_marked_for_their_own_image(self):
        locales = i18n.load()
        default = i18n.build_locales({})
        codes = [locale.code for locale in default]
        # Persian's shaped tables fit beside English alone (GitHub #493); every language stays validated.
        self.assertEqual([locale.code for locale in locales if locale.code != "fa"], codes)
        self.assertIn("pl", codes)
        self.assertIn("fa", [locale.code for locale in locales])
        self.assertEqual(list(i18n.render(default)[2]), [*codes, "en-XA"])
        self.assertEqual(["en", "fa"], [locale.code for locale in i18n.build_locales({"OPENOSC_RELEASE_LANGUAGE": "fa"})])

    def test_development_image_lists_its_languages(self):
        selected = i18n.build_locales({"OPENOSC_LANGUAGES": "fa, pl"})
        self.assertEqual(["en", "pl", "fa"], [locale.code for locale in selected])  # Menu order.
        self.assertEqual(["en", "pl", "fa", "en-XA"], list(i18n.render(selected)[2]))
        for environment in ({"OPENOSC_LANGUAGES": "pl,xx"},
                            {"OPENOSC_LANGUAGES": "pl", "OPENOSC_RELEASE_LANGUAGE": "fa"}):
            with self.subTest(environment=environment), self.assertRaises(i18n.LocaleError):
                i18n.build_locales(environment)

    def test_every_language_in_the_default_image_without_the_flag(self):
        with Locales({"en": ENGLISH, "ru": {**ENGLISH, "between": "От {low} до {high}"}}):
            self.assertIsNone(i18n.build_locales({}))  # The committed catalog.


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

    def test_build_selection_flag(self):
        with Locales({"en": ENGLISH, "ru": {**ENGLISH, "between": "От {low} до {high}"}}) as folder:
            registry = Path(folder.folder.name) / "languages.json"
            for listed, message in (([{"code": "en"}, {"code": "ru", "default_build": "no"}], "\"default_build\" true or false"),
                                    ([{"code": "en"}, {"code": "ru", "image": False}], "\"default_build\" true or false"),
                                    ([{"code": "en", "default_build": False}, {"code": "ru"}], "in every build")):
                with self.subTest(listed=listed):
                    registry.write_text(json.dumps({"schema": 1, "languages": listed}), encoding="utf-8")
                    with self.assertRaises(i18n.LocaleError) as caught:
                        i18n.load()
                    self.assertIn(message, str(caught.exception))
            registry.write_text(json.dumps({"schema": 1, "languages": [{"code": "en"}, {"code": "ru", "default_build": False}]}),
                                encoding="utf-8")
            self.assertEqual(["en"], [locale.code for locale in i18n.build_locales({})])

    def test_english_is_first(self):
        refused(self, {"ru": ENGLISH, "en": ENGLISH}, "English (en) is the first language")


def lookup(table, english, index, variant):
    """What tr() reads for identifier `index`: ("own" or "en", the offset, the text)."""
    def read(table, variant):
        word, bit = table.keys[index // 32], 1 << (index % 32)
        if variant and word & bit:
            rank = table.ranks[index // 32] + bin(word & (bit - 1)).count("1")
            return table.alternates[rank * 2 + variant - 1]
        return table.full[index]

    def text(table, offset):
        return table.data[offset:table.data.index(b"\0", offset)].decode("utf-8")
    offset = read(table, variant)
    named = (1 << (8 * table.width)) - 1 - offset
    if named < 3:
        assert english is not None and english is not table, "English names no other text"
        offset = read(english, named)
        return "en", offset, text(english, offset)
    return "own", offset, text(table, offset)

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
        table = i18n.blob(english, english, keys, orders)
        self.assertEqual(len(keys), len(table.full))
        self.assertEqual(1, table.data.count(b"\0Hello\0"))  # Full = Short = Compact: stored once.
        greeting = keys.index("greeting")
        self.assertFalse(table.keys[0] >> greeting & 1)  # No alternates: Short and Compact are the full text.
        self.assertEqual(2 * 2, len(table.alternates))  # range and sample_rate.
        for index, key in enumerate(keys):
            for variant, text in enumerate(i18n.resolved(english, english, key)):
                self.assertEqual(i18n.numbered(text, orders[key]), lookup(table, None, index, variant)[2])

    def test_suffixes_share_bytes(self):
        data, offsets = i18n.shared_suffixes(["Trigger level", "level", "Level", "Trigger level", "el"])
        self.assertEqual(b"\0Trigger level\0Level\0", data)
        self.assertEqual(offsets["level"], offsets["Trigger level"] + len("Trigger "))
        for text, start in offsets.items():
            self.assertEqual(text.encode(), data[start:data.index(b"\0", start)])

    def test_texts_equal_to_english_name_its_variant(self):
        # Russian keeps the English full text of "sample_rate" without a short one: its short text is
        # its own full text, never English's "Rate".
        russian = {"greeting": "Привет", "range": {"full": "Range {value}", "short": "Диап. {value}"},
                   "sample_rate": "Sample rate", "between": "От {low} до {high}"}
        locales = load({"en": ENGLISH, "ru": russian})
        english, ru = locales
        keys = sorted(english.entries)
        orders = {k: i18n.order(english.entries[k], k) for k in keys}
        en_table, ru_table = (i18n.blob(locale, english, keys, orders) for locale in locales)
        self.assertNotIn(b"Sample rate", ru_table.data)
        self.assertNotIn(b"Range {0}", ru_table.data)
        rate = keys.index("sample_rate")
        self.assertEqual(i18n.sentinel(2, 0), ru_table.full[rate])
        full = lookup(ru_table, en_table, rate, 0)
        self.assertEqual(("en", "Sample rate"), (full[0], full[2]))
        self.assertEqual(full, lookup(ru_table, en_table, rate, 1))
        self.assertEqual(full, lookup(ru_table, en_table, rate, 2))
        for index, key in enumerate(keys):
            for variant, text in enumerate(i18n.resolved(ru, english, key)):
                self.assertEqual(i18n.numbered(text, orders[key]), lookup(ru_table, en_table, index, variant)[2])

    def test_every_generated_text_is_exact(self):
        # What src/i18n/text.cpp reads from the tables of locales/*.json: each language's resolved text,
        # equal variants at one offset.
        locales = i18n.load()
        english = locales[0]
        keys = sorted(english.entries)
        orders = {k: i18n.order(english.entries[k], k) for k in keys}
        en_table = i18n.blob(english, english, keys, orders)
        for locale in [*locales, i18n.pseudo_locale(english)]:
            table = i18n.blob(locale, english, keys, orders)
            self.assertLess(len(table.data), 1 << (8 * table.width))
            for index, key in enumerate(keys):
                texts = [i18n.numbered(i18n.displayed(t), orders[key]) for t in i18n.resolved(locale, english, key)]
                found = [lookup(table, en_table, index, v) for v in range(3)]
                self.assertEqual(texts, [text for _, _, text in found], f"{locale.code}: {key}")
                for shorter in (1, 2):
                    if texts[shorter] == texts[shorter - 1]:
                        self.assertEqual(found[shorter - 1], found[shorter], f"{locale.code}: {key}")

    def test_pseudo_locale_is_longer_and_multibyte(self):
        for text in ("Sample rate", "Range {value}", "Brightness"):
            pseudo = i18n.pseudo(text)
            self.assertGreaterEqual(len(pseudo.encode("utf-8")), 1.3 * len(text.encode("utf-8")))
            self.assertTrue(any(ord(ch) > 0x7F for ch in pseudo))
            self.assertEqual(i18n.placeholders(text, "en"), i18n.placeholders(pseudo, "pseudo"))


if __name__ == "__main__":
    unittest.main()
