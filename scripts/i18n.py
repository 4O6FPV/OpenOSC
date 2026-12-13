#!/usr/bin/env python3
"""OpenOSC user interface translations: validate locales/*.json and generate the firmware's tables.

  python3 scripts/i18n.py generate      # write include/openosc/i18n/text_id.hpp and src/i18n/catalog.cpp
  python3 scripts/i18n.py check         # validate every locale and fail when the generated files are stale
  python3 scripts/i18n.py report        # per-language coverage, missing and untranslated strings
  python3 scripts/i18n.py characters    # the code points every locale uses (input of scripts/build_fonts.py)

The English file defines every identifier. Other locales may omit strings (English is the fallback),
except languages that locales/languages.json marks "complete". A text with two or more placeholders
lists them in en.json under "args": the order the firmware passes them, kept whatever the wording. The generated catalog is a set of
constant tables in flash: one NUL-separated text blob per language and an offset per identifier and
variant (full, short, compact). Nothing is parsed or allocated on the instrument.
"""
import argparse
import json
import re
import sys
import unicodedata
from dataclasses import dataclass, field
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import arabic_script  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
LOCALES = ROOT / "locales"
HEADER = ROOT / "include/openosc/i18n/text_id.hpp"
CATALOG = ROOT / "src/i18n/catalog.cpp"
VARIANTS = ("full", "short", "compact")
KEY = re.compile(r"^[a-z][a-z0-9]*(?:_[a-z0-9]+)*$")
PLACEHOLDER = re.compile(r"\{\{|\}\}|\{([a-z][a-z0-9_]*)\}|[{}]")
MaxArguments = 4
# Pseudo-localization (tests only): ASCII letters become look-alike multi-byte letters the UI fonts
# carry anyway (Cyrillic for Russian, two CJK ideographs), and every string grows by about 40 %.
PSEUDO_MAP = str.maketrans({"a": "а", "c": "с", "e": "е", "o": "о", "p": "р", "x": "х", "y": "у",
                            "A": "А", "B": "В", "C": "С", "E": "Е", "H": "Н", "K": "К", "M": "М",
                            "O": "О", "P": "Р", "T": "Т", "X": "Х"})
PSEUDO_PAD = "测试"


class LocaleError(Exception):
    pass


def displayed(text):
    """A text as the firmware stores it: Arabic-script texts shaped (scripts/arabic_script.py)."""
    try:
        return arabic_script.displayed(text)
    except arabic_script.ScriptError as error:
        raise LocaleError(f"{text!r}: {error}") from None


@dataclass
class Entry:
    variants: dict            # variant -> text (only the ones the file gives)
    note: str = ""
    args: list = None         # en.json: the placeholders in the order format() takes them


@dataclass
class Locale:
    code: str
    name: str
    english: str
    complete: bool
    path: Path
    entries: dict = field(default_factory=dict)


def camel(key):
    return "".join(part[:1].upper() + part[1:] for part in key.split("_"))


def placeholders(text, where):
    """The placeholder names of `text` in order of appearance; {{ and }} are literal braces."""
    names = []
    for match in PLACEHOLDER.finditer(text):
        token = match.group(0)
        if token in ("{{", "}}"):
            continue
        if match.group(1) is None:
            raise LocaleError(f"{where}: unbalanced brace in {text!r} (write {{{{ or }}}} for a literal brace)")
        names.append(match.group(1))
    return names


def check_text(text, where):
    if not isinstance(text, str):
        raise LocaleError(f"{where}: a string is required")
    if not text:
        raise LocaleError(f"{where}: empty text")
    for ch in text:
        category = unicodedata.category(ch)
        # A line break is a notice's second line; every other control character is refused.
        if (category in ("Cc", "Cs", "Co", "Cn") and ch != "\n") or ch == "�":
            raise LocaleError(f"{where}: invalid character U+{ord(ch):04X}")
    if unicodedata.normalize("NFC", text) != text:
        raise LocaleError(f"{where}: text is not in Unicode NFC form")
    if text != text.strip():
        raise LocaleError(f"{where}: leading or trailing white space")


def read_json(path):
    raw = path.read_bytes()
    if raw.startswith(b"\xef\xbb\xbf"):
        raise LocaleError(f"{path.name}: remove the UTF-8 byte order mark")
    try:
        text = raw.decode("utf-8", errors="strict")
    except UnicodeDecodeError as error:
        raise LocaleError(f"{path.name}: invalid UTF-8 at byte {error.start}") from None

    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise LocaleError(f"{path.name}: duplicate key {key!r}")
            result[key] = value
        return result
    try:
        return json.loads(text, object_pairs_hook=unique)
    except json.JSONDecodeError as error:
        raise LocaleError(f"{path.name}: {error}") from None


def load_locale(path, complete):
    data = read_json(path)
    if not isinstance(data, dict) or data.get("schema") != 1 or not isinstance(data.get("language"), dict) or not isinstance(data.get("strings"), dict):
        raise LocaleError(f"{path.name}: expected schema 1 with \"language\" and \"strings\" objects")
    language = data["language"]
    for name in ("code", "name", "english"):
        check_text(language.get(name), f"{path.name}: language.{name}")
    if path.stem != language["code"]:
        raise LocaleError(f"{path.name}: language.code {language['code']!r} must match the file name")
    locale = Locale(language["code"], language["name"], language["english"], complete, path)
    for key, value in data["strings"].items():
        where = f"{path.name}: {key}"
        if not KEY.match(key):
            raise LocaleError(f"{where}: identifiers are lower_snake_case")
        if isinstance(value, str):
            value = {"full": value}
        if not isinstance(value, dict) or "full" not in value:
            raise LocaleError(f"{where}: a text or an object with \"full\" is required")
        unknown = set(value) - set(VARIANTS) - {"note", "args"}
        if unknown:
            raise LocaleError(f"{where}: unknown field(s) {', '.join(sorted(unknown))}")
        variants = {v: value[v] for v in VARIANTS if v in value}
        for variant, text in variants.items():
            check_text(text, f"{where}.{variant}")
        note = value.get("note", "")
        if note and not isinstance(note, str):
            raise LocaleError(f"{where}.note: a string is required")
        args = value.get("args")
        if args is not None and (not isinstance(args, list) or not all(isinstance(a, str) for a in args)):
            raise LocaleError(f"{where}.args: a list of placeholder names is required")
        locale.entries[key] = Entry(variants, note, args)
    return locale


def load():
    registry = read_json(LOCALES / "languages.json")
    if not isinstance(registry, dict) or registry.get("schema") != 1 or not isinstance(registry.get("languages"), list):
        raise LocaleError("languages.json: expected schema 1 with a \"languages\" list")
    listed = registry["languages"]
    for item in listed:
        if not isinstance(item, dict) or not isinstance(item.get("code"), str) or not item["code"] \
                or not isinstance(item.get("complete", False), bool):
            raise LocaleError(f"languages.json: each language is an object with a \"code\" text and an optional "
                              f"\"complete\" true or false, found {item!r}")
    if not listed or listed[0].get("code") != "en":
        raise LocaleError("languages.json: English (en) is the first language and the fallback")
    locales = []
    for item in listed:
        code = item.get("code")
        path = LOCALES / f"{code}.json"
        if not path.exists():
            raise LocaleError(f"languages.json: {code}: {path.relative_to(ROOT)} is missing")
        locales.append(load_locale(path, bool(item.get("complete", False))))
    codes = [l.code for l in locales]
    if len(set(codes)) != len(codes):
        raise LocaleError("languages.json: a language is listed twice")
    extra = sorted(p.name for p in LOCALES.glob("*.json") if p.stem not in codes and p.name != "languages.json")
    if extra:
        raise LocaleError(f"locales: unregistered file(s) {', '.join(extra)}; add them to languages.json")
    validate(locales)
    return locales


def release_locales(language):
    """English alone, or English and one language from the registry."""
    locales = load()
    if not any(locale.code == language for locale in locales):
        raise LocaleError(f"unknown release language {language!r}")
    return [locale for locale in locales if locale.code in ("en", language)]


def order(entry, key):
    """The placeholders of an English text in the order format() takes them: its "args", or the only one."""
    return entry.args if entry.args is not None else placeholders(entry.variants["full"], key)


def validate(locales):
    english = locales[0]
    problems = []
    names_of = {}
    for key, entry in english.entries.items():
        names = placeholders(entry.variants["full"], f"en.json: {key}")
        if len(names) != len(set(names)):
            problems.append(f"en.json: {key}: a placeholder appears twice")
        if len(names) > MaxArguments:
            problems.append(f"en.json: {key}: at most {MaxArguments} placeholders")
        if len(names) > 1 and entry.args is None:
            problems.append(f"en.json: {key}: list the placeholders in \"args\" (the order the firmware passes them)")
        if entry.args is not None and (len(entry.args) != len(set(entry.args)) or sorted(entry.args) != sorted(set(names))):
            problems.append(f"en.json: {key}: \"args\" {entry.args} must name each placeholder of the text once")
        names_of.setdefault(camel(key), []).append(key)
    for name, keys in names_of.items():
        if name == "Count":
            problems.append(f"en.json: {keys[0]}: the name Count is reserved (TextId::Count ends the list)")
        if len(keys) > 1:
            problems.append(f"en.json: {', '.join(sorted(keys))}: the same TextId name {name}")
    for locale in locales:
        for key, entry in locale.entries.items():
            if key not in english.entries:
                problems.append(f"{locale.path.name}: unknown identifier {key!r} (not in en.json)")
                continue
            if locale is not english and entry.args is not None:
                problems.append(f"{locale.path.name}: {key}: \"args\" belongs to en.json only")
            expected = sorted(placeholders(english.entries[key].variants["full"], key))
            for variant, text in entry.variants.items():
                try:
                    found = placeholders(text, f"{locale.path.name}: {key}.{variant}")
                except LocaleError as error:
                    problems.append(str(error))
                    continue
                if sorted(found) != expected:
                    problems.append(f"{locale.path.name}: {key}.{variant}: placeholders {sorted(found)} differ from "
                                    f"English {expected}")
        if locale.complete:
            missing = [k for k in english.entries if k not in locale.entries]
            if missing:
                problems.append(f"{locale.path.name}: {len(missing)} missing translation(s), e.g. {', '.join(missing[:8])}")
    if problems:
        raise LocaleError("\n".join(problems))


def resolved(locale, english, key):
    """Full, short and compact of `key` in `locale`: a missing variant takes the next longer one of
    the same language; a missing string takes English's."""
    entry = locale.entries.get(key) or english.entries[key]
    full = entry.variants["full"]
    short = entry.variants.get("short", full)
    compact = entry.variants.get("compact", short)
    return full, short, compact


def pseudo(text):
    """A longer, multi-byte version of an English text; placeholders and braces are kept."""
    out, last = [], 0
    for match in PLACEHOLDER.finditer(text):
        out.append(text[last:match.start()].translate(PSEUDO_MAP))
        out.append(match.group(0))
        last = match.end()
    out.append(text[last:].translate(PSEUDO_MAP))
    body = "".join(out)
    letters = sum(ch.isalpha() for ch in text)
    pad = max(1, (letters * 2 + 4) // 5)  # About 40 %.
    padding = (PSEUDO_PAD * pad)[:pad]
    return f"[{body}{padding}]"


def pseudo_locale(english):
    locale = Locale("en-XA", "Pseudo", "Pseudo-localization", True, english.path)
    for key, entry in english.entries.items():
        locale.entries[key] = Entry({v: pseudo(t) for v, t in entry.variants.items()})
    return locale


def numbered(text, order):
    """{name} placeholders as {0}..{3} in the English order; {{ and }} stay escaped."""
    def replace(match):
        token = match.group(0)
        if token in ("{{", "}}"):
            return token
        return "{" + str(order.index(match.group(1))) + "}"
    return PLACEHOLDER.sub(replace, text)


def c_string(text):
    out = []
    for byte in text.encode("utf-8"):
        if byte in (0x22, 0x5C):
            out.append("\\" + chr(byte))
        elif 0x20 <= byte < 0x7F:
            out.append(chr(byte))
        else:
            out.append(f"\\{byte:03o}")
    return "".join(out)


def blob(locale, english, keys, orders):
    """The language's texts, each once (NUL-terminated), and the offset of every key's variants."""
    data = bytearray(b"\0")  # Offset 0: the empty string.
    seen = {"": 0}
    offsets = []
    for key in keys:
        for text in resolved(locale, english, key):
            text = numbered(displayed(text), orders[key])
            if text not in seen:
                seen[text] = len(data)
                data += text.encode("utf-8") + b"\0"
            offsets.append(seen[text])
    return bytes(data), offsets


def chunks(data, width=96):
    """The blob as C string literals cut at NUL bytes or about `width` characters (no split escapes)."""
    lines, current = [], ""
    for text in data.split(b"\0")[:-1]:
        piece = c_string(text.decode("utf-8")) + "\\000"  # Three digits: a digit after it stays a digit.
        if current and len(current) + len(piece) > width:
            lines.append(current)
            current = ""
        current += piece
    if current:
        lines.append(current)
    return lines


def render(locales):
    english = locales[0]
    keys = sorted(english.entries)
    orders = {k: order(english.entries[k], k) for k in keys}
    header = ["// Generated by scripts/i18n.py from locales/en.json: do not edit.", "#pragma once",
              "#include <cstddef>", "#include <cstdint>", "", "namespace openosc::i18n {",
              f"inline constexpr unsigned TextCount = {len(keys)};",
              "enum class TextId : uint16_t {"]
    for key in keys:
        args = orders[key]
        comment = f" // {{{'}, {'.join(args)}}}" if args else ""
        header.append(f"    {camel(key)},{comment}")
    header += ["    Count", "};",
               "// The arguments each text's template takes, in the order format() is given them.",
               "inline constexpr uint8_t ArgumentCounts[TextCount] = {"]
    counts = [str(len(orders[k])) for k in keys]
    for i in range(0, len(counts), 32):
        header.append("    " + ", ".join(counts[i:i + 32]) + ",")
    header += ["};", "constexpr unsigned argumentCount(TextId id) { return id < TextId::Count ? ArgumentCounts[unsigned(id)] : 0; }",
               f"inline constexpr unsigned GeneratedLanguageCount = {len(locales)};",
               "} // namespace openosc::i18n", ""]

    tables = [("", locale) for locale in locales] + [("pseudo", pseudo_locale(english))]
    sizes = {}
    body = ["// Generated by scripts/i18n.py from locales/*.json: do not edit.",
            "#include \"openosc/i18n/catalog.hpp\"", "", "namespace openosc::i18n {", "namespace {"]
    for kind, locale in tables:
        data, offsets = blob(locale, english, keys, orders)
        ident = re.sub(r"[^A-Za-z0-9]", "_", locale.code)
        width = "uint16_t" if len(data) < 65536 else "uint32_t"
        sizes[locale.code] = (len(data), len(offsets) * (2 if width == "uint16_t" else 4))
        if kind:
            body.append("#if defined(OPENOSC_I18N_PSEUDO)")
        body.append(f"// {locale.english}: {len(data)} bytes of text.")
        body.append(f"constexpr char Text_{ident}[] =")
        for line in chunks(data):
            body.append(f"    \"{line}\"")
        body[-1] += ";"
        body.append(f"constexpr {width} Offsets_{ident}[TextCount * VariantCount] = {{")
        for i in range(0, len(offsets), 24):
            body.append("    " + ", ".join(map(str, offsets[i:i + 24])) + ",")
        body.append("};")
        if kind:
            body.append("#endif")
    body += ["} // namespace", "", "const Catalog Catalogs[] = {"]
    for kind, locale in tables:
        ident = re.sub(r"[^A-Za-z0-9]", "_", locale.code)
        line = (f"    {{\"{c_string(locale.code)}\", \"{c_string(displayed(locale.name))}\", Text_{ident}, sizeof Text_{ident}, "
                f"Offsets_{ident}, sizeof Offsets_{ident}[0]}},")
        if kind:
            body += ["#if defined(OPENOSC_I18N_PSEUDO)", line, "#endif"]
        else:
            body.append(line)
    body += ["};", "const unsigned CatalogCount = sizeof Catalogs / sizeof *Catalogs;",
             "static_assert(CatalogCount == GeneratedLanguageCount",
             "#if defined(OPENOSC_I18N_PSEUDO)", "    + 1", "#endif",
             ");", "} // namespace openosc::i18n", ""]
    return "\n".join(header), "\n".join(body), sizes


def stale():
    """The generated files that differ from what the locales produce now (an empty list: current)."""
    header, catalog, _ = render(load())
    return [path for path, text in ((HEADER, header), (CATALOG, catalog))
            if not path.exists() or path.read_text(encoding="utf-8") != text]


def characters(locales=None, pseudo_too=True):
    """Every code point the texts of all locales draw (and the pseudo-locale's), as a sorted list."""
    locales = locales or load()
    used = set()
    for locale in locales:
        used.update(displayed(locale.name))
        for entry in locale.entries.values():
            for text in entry.variants.values():
                used.update(ch for ch in PLACEHOLDER.sub("", displayed(text)) if ch != "\n")
    if pseudo_too:
        used.update(PSEUDO_MAP.values())
        used.update(PSEUDO_PAD + "[]")
    return sorted(ord(ch) for ch in used)


def report(locales):
    english = locales[0]
    lines = []
    for locale in locales[1:]:
        missing = [k for k in english.entries if k not in locale.entries]
        same = [k for k, e in locale.entries.items() if e.variants["full"] == english.entries[k].variants["full"]]
        lines.append(f"{locale.code} ({locale.english}): {len(locale.entries)}/{len(english.entries)} strings, "
                     f"{len(missing)} missing, {len(same)} identical to English")
        lines += [f"  missing: {k}" for k in missing]
        lines += [f"  same as English: {k} = {english.entries[k].variants['full']!r}" for k in same]
    return "\n".join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=("generate", "check", "report", "characters"))
    args = parser.parse_args(argv)
    try:
        locales = load()
        if args.command == "generate":
            header, catalog, sizes = render(locales)
            HEADER.parent.mkdir(parents=True, exist_ok=True)
            CATALOG.parent.mkdir(parents=True, exist_ok=True)
            # newline: keep LF on every platform, like the checked-in files (text mode on Windows writes CRLF).
            HEADER.write_text(header, encoding="utf-8", newline="\n")
            CATALOG.write_text(catalog, encoding="utf-8", newline="\n")
            for code, (text, offsets) in sizes.items():
                print(f"{code}: {text} bytes of text, {offsets} bytes of offsets")
        elif args.command == "check":
            out_of_date = stale()
            if out_of_date:
                print("i18n: generated files are out of date; run scripts/i18n.py generate: "
                      + ", ".join(str(p.relative_to(ROOT)) for p in out_of_date), file=sys.stderr)
                return 1
            print(f"i18n: {len(locales)} languages, {len(locales[0].entries)} strings, generated files current")
        elif args.command == "report":
            print(report(locales))
        else:
            print(" ".join(f"U+{c:04X}" for c in characters(locales)))
    except LocaleError as error:
        print(f"i18n: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
