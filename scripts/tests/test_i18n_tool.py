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

    def test_default_image_is_the_english_release_image(self):
        default = i18n.build_locales({})
        self.assertEqual(["en"], [locale.code for locale in default])
        self.assertEqual(["en", "en-XA"], list(i18n.render(default)[2]))
        self.assertEqual(i18n.render(i18n.build_locales({"OPENOSC_RELEASE_LANGUAGE": "en"})), i18n.render(default))
        self.assertEqual(["en", "fa"], [locale.code for locale in i18n.build_locales({"OPENOSC_RELEASE_LANGUAGE": "fa"})])

    def test_lite_history_action_has_no_reference_trace(self):
        languages = [locale.code for locale in i18n.load()]
        env = {"OPENOSC_LANGUAGES": ",".join(languages)}
        lite = i18n.build_locales(env, lite=True)
        full = i18n.build_locales(env)
        for regular, minimal in zip(full, lite):
            with self.subTest(language=regular.code):
                entry = regular.entries["controls_clear"]
                self.assertTrue(entry.lite)
                self.assertNotEqual(entry.variants["full"], entry.lite)
                self.assertEqual(minimal.entries["controls_clear"].variants, {"full": entry.lite})
        self.assertEqual("Clear history", lite[0].entries["controls_clear"].variants["full"])
        self.assertEqual("Clear history and reference", full[0].entries["controls_clear"].variants["full"])

    def test_lite_preserves_placeholders(self):
        refused(self, {"en": {"amount": {"full": "Value {amount}", "lite": "Value"}}}, "placeholders")

    def test_development_image_lists_its_languages(self):
        selected = i18n.build_locales({"OPENOSC_LANGUAGES": "fa, pl"})
        self.assertEqual(["en", "pl", "fa"], [locale.code for locale in selected])  # Menu order.
        self.assertEqual(["en", "pl", "fa", "en-XA"], list(i18n.render(selected)[2]))
        for environment in ({"OPENOSC_LANGUAGES": "pl,xx"},
                            {"OPENOSC_LANGUAGES": "pl", "OPENOSC_RELEASE_LANGUAGE": "fa"}):
            with self.subTest(environment=environment), self.assertRaises(i18n.LocaleError):
                i18n.build_locales(environment)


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

    def test_note_is_a_string(self):
        # The falsy ones too: an empty object is no more a note than a filled one.
        for note in (None, False, 0, 0.0, [], {}, True, 5, ["x"], {"full": "x"}):
            for code, strings in (("en", {"en": {**ENGLISH, "greeting": {"full": "Hello", "note": note}}}),
                                  ("ru", {"en": ENGLISH, "ru": {"greeting": {"full": "Привет", "note": note}}})):
                with self.subTest(note=note, language=code):
                    refused(self, strings, f"{code}.json: greeting.note: a string is required", complete={"ru": False})

    def test_note_is_optional(self):
        for fields, note in (({}, ""), ({"note": ""}, ""), ({"note": "On the start page."}, "On the start page.")):
            with self.subTest(fields=fields):
                english, = load({"en": {**ENGLISH, "greeting": {"full": "Hello", **fields}}})
                self.assertEqual(note, english.entries["greeting"].note)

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

    def test_complete_flag_is_true_or_false(self):
        with Locales({"en": ENGLISH, "ru": {**ENGLISH, "between": "От {low} до {high}"}}, complete={"ru": "no"}):
            with self.assertRaises(i18n.LocaleError) as caught:
                i18n.load()
            self.assertIn("\"complete\" true or false", str(caught.exception))

    def test_english_is_first(self):
        refused(self, {"ru": ENGLISH, "en": ENGLISH}, "English (en) is the first language")


def lookup(table, english, index, variant):
    """What tr() reads for identifier `index`: ("own" or "en", the offset, the text)."""
    def read(table, variant):
        entry = table.entries[index]
        row = (1 << (8 * table.width)) - 1 - entry - 3
        if not 0 <= row < len(table.alternates):
            return entry
        return table.alternates[row + min(variant, 2 if row < table.compact else 1)]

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
        self.assertEqual(len(keys), len(table.entries))
        self.assertEqual(1, table.data.count(b"\0Hello\0"))  # Full = Short = Compact: stored once.
        self.assertEqual(table.data.index(b"Hello\0"), table.entries[keys.index("greeting")])  # No row.
        self.assertEqual(3, table.compact)  # sample_rate: full, short and compact.
        self.assertEqual(3 + 2, len(table.alternates))  # Then range: full and short.
        self.assertEqual(i18n.sentinel(2, 3), table.entries[keys.index("sample_rate")])
        self.assertEqual(i18n.sentinel(2, 3 + 3), table.entries[keys.index("range")])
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
        self.assertEqual(i18n.sentinel(2, 0), ru_table.entries[rate])
        full = lookup(ru_table, en_table, rate, 0)
        self.assertEqual(("en", "Sample rate"), (full[0], full[2]))
        self.assertEqual(full, lookup(ru_table, en_table, rate, 1))
        self.assertEqual(full, lookup(ru_table, en_table, rate, 2))
        for index, key in enumerate(keys):
            for variant, text in enumerate(i18n.resolved(ru, english, key)):
                self.assertEqual(i18n.numbered(text, orders[key]), lookup(ru_table, en_table, index, variant)[2])

    def test_offsets_widen_before_they_reach_the_reserved_values(self):
        # Three values name English's variants, and range's row takes two more.
        largest = (1 << 16) - 3 - 2
        for size, width in ((largest, 2), (largest + 1, 4)):
            strings = {"range": {"full": "Range", "short": "Rng"}, "wide": ""}
            strings["wide"] = "W" * (size - len("\0Range\0Rng\0\0"))
            english = load({"en": strings})[0]
            keys = sorted(english.entries)
            table = i18n.blob(english, english, keys, {k: [] for k in keys})
            self.assertEqual((size, width), (len(table.data), table.width))
            for index, key in enumerate(keys):
                for variant, text in enumerate(i18n.resolved(english, english, key)):
                    self.assertEqual(text, lookup(table, None, index, variant)[2])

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
