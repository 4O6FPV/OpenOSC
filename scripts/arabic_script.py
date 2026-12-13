#!/usr/bin/env python3
"""Arabic-script texts as the instrument draws them: contextual forms chosen when the catalog is generated.

LVGL draws one glyph per code point and its bidi pass (LV_USE_BIDI) only orders runs. A Persian text
therefore reaches the firmware with each letter already replaced by its Arabic Presentation Form
(isolated, final, initial or medial, and the lam-alef ligatures), so every way of drawing it shows
joined letters: labels, raw lv_draw_label() calls and the text measurements of the layout code alike.

The forms come from the Unicode Character Database (unicodedata decompositions of the presentation
form blocks), so the joining rules follow the standard: a dual-joining letter joins both sides, a
right-joining letter (alef, dal, reh, waw...) only the one before it, and a zero-width non-joiner
breaks the join. The joiners themselves are dropped: they carry no glyph.

A placeholder of a text that uses the script is set between left-to-right marks (U+200E): the value
the firmware writes there (a time, a reading, a range "10..20") stays one left-to-right run inside
the right-to-left sentence, the role of an isolate in the Unicode Bidirectional Algorithm, which
LVGL's bidi pass does not implement.
"""
import re
import unicodedata

ZWNJ, ZWJ, LRM, TATWEEL, LAM = "‌", "‍", "‎", "ـ", "ل"
BLOCK = range(0x0600, 0x0700)
PRESENTATION = (range(0xFE70, 0xFF00), range(0xFB50, 0xFE00))  # Forms-B first: the classic letters.
TAGS = {"<isolated>": "isolated", "<final>": "final", "<initial>": "initial", "<medial>": "medial"}
# A named placeholder; {{ and }} are literal braces (scripts/i18n.py).
PLACEHOLDER = re.compile(r"\{\{|\}\}|\{[a-z][a-z0-9_]*\}")


def _tables():
    letters, ligatures = {}, {}
    for block in PRESENTATION:
        for code in block:
            parts = unicodedata.decomposition(chr(code)).split()
            if not parts or parts[0] not in TAGS:
                continue
            form, base = TAGS[parts[0]], "".join(chr(int(p, 16)) for p in parts[1:])
            target = letters if len(base) == 1 else ligatures
            target.setdefault(base, {}).setdefault(form, chr(code))
    return letters, ligatures


FORMS, LIGATURES = _tables()
# The only mandatory ligatures: lam followed by an alef (the optional ones of the FBxx block are not used).
LAM_ALEF = {alef: LIGATURES[LAM + alef] for alef in "\u0622\u0623\u0625\u0627"}


class ScriptError(ValueError):
    pass


def uses_script(text):
    return any(ord(ch) in BLOCK for ch in text)


def joining(ch):
    """D (joins both sides), R (joins the letter before it only), C (join causing), U (non-joining)."""
    if ch in (ZWJ, TATWEEL):
        return "C"
    forms = FORMS.get(ch, {})
    if "initial" in forms or "medial" in forms:
        return "D"
    return "R" if "final" in forms else "U"


def shape(text):
    """`text` with its Arabic letters as the contextual presentation forms, joiners removed."""
    out, i = [], 0
    for ch in text:
        if unicodedata.category(ch) == "Mn" and ord(ch) in BLOCK:
            raise ScriptError(f"U+{ord(ch):04X} {unicodedata.name(ch)}: LVGL draws a combining mark beside "
                              f"its letter, not on it; write the text without it")
    while i < len(text):
        ch = text[i]
        if ch in (ZWNJ, ZWJ):
            i += 1
            continue
        previous = joining(text[i - 1]) if i else "U"
        joins_before = previous in ("D", "C")
        following = text[i + 1] if i + 1 < len(text) else ""
        if ch == LAM and following in LAM_ALEF: # lam + alef: one ligature, right-joining.
            out.append(LAM_ALEF[following]["final" if joins_before else "isolated"])
            i += 2
            continue
        kind = joining(ch)
        if kind == "C":
            out.append(ch)
        elif kind in ("D", "R"):
            after = following and joining(following) in ("D", "R", "C") and kind == "D"
            form = {(True, True): "medial", (True, False): "final",
                    (False, True): "initial", (False, False): "isolated"}[(joins_before, bool(after))]
            if form not in FORMS[ch]:
                raise ScriptError(f"U+{ord(ch):04X} {unicodedata.name(ch)}: no {form} presentation form")
            out.append(FORMS[ch][form])
        elif ord(ch) in BLOCK and ch in FORMS: # A non-joining letter with an isolated form (hamza).
            out.append(FORMS[ch]["isolated"])
        elif ord(ch) in BLOCK and unicodedata.category(ch).startswith("L"):
            raise ScriptError(f"U+{ord(ch):04X} {unicodedata.name(ch)}: no presentation form")
        else:
            out.append(ch)
        i += 1
    return "".join(out)


def displayed(text):
    """The text the firmware stores: shaped, its placeholders kept left to right. Texts without
    the Arabic script are returned unchanged."""
    if not uses_script(text):
        return text
    isolated = PLACEHOLDER.sub(lambda m: m.group(0) if m.group(0) in ("{{", "}}") else LRM + m.group(0) + LRM, text)
    return shape(isolated)
