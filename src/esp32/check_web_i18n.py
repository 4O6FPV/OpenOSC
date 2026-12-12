#!/usr/bin/env python3
"""Check the web page dictionaries of the Wireless Module.

The pages are English. main/i18n_<lang>.hpp maps each English text to its translation, and a text without an entry
stays English. This script fails when
  * an entry is not valid JSON or has an empty translation,
  * a key does not occur in the sources (a typo, or a text that has changed since), or
  * an entry does not use the same {placeholders} as its key,
and lists static page texts that have no entry yet.
"""

import json
import re
import sys
from html.parser import HTMLParser
from pathlib import Path

MAIN = Path(__file__).resolve().parent / "main"
DICTIONARIES = sorted(MAIN.glob("i18n_*.hpp"))
SOURCES = [path for path in sorted(MAIN.rglob("*")) if path.suffix in {".hpp", ".cpp"} and path not in DICTIONARIES
           and "swd" not in path.relative_to(MAIN).parts]


def source_text(path):
    # A page names its chip through OPENOSC_COMPANION_CHIP; the dictionaries write {chip} for it.
    text = path.read_text(encoding="utf-8")
    text = re.sub(r'\)html"\s*OPENOSC_COMPANION_CHIP\s*R"html\(', "{chip}", text)
    return re.sub(r'"\s*OPENOSC_COMPANION_CHIP\s*"', "{chip}", text)


def load(path):
    match = re.search(r'R"json\((.*?)\)json"', path.read_text(encoding="utf-8"), re.S)
    if not match:
        sys.exit(f"{path.name}: no R\"json(...)json\" block")
    return json.loads(match.group(1))


class Texts(HTMLParser):
    def __init__(self):
        super().__init__()
        self.found = set()

    def handle_data(self, data):
        text = " ".join(data.split())
        if text and not text.startswith("%"):
            self.found.add(text)

    def handle_starttag(self, tag, attrs):
        for name, value in attrs:
            if name in {"placeholder", "aria-label", "title"} and value:
                self.found.add(value)


def static_texts():
    # The Recovery page is English only.
    texts = Texts()
    for path in SOURCES:
        if path.name == "recovery.cpp":
            continue
        for block in re.findall(r'R"html\((.*?)\)html"', source_text(path), re.S):
            block = re.sub(r"<(script|style)\b.*?</\1>", "", block, flags=re.S)
            texts.feed(block)
    return texts.found


def main():
    source = "\n".join(source_text(path) for path in SOURCES)
    failed = False
    pages = static_texts()
    for path in DICTIONARIES:
        entries = load(path)
        for key, value in entries.items():
            if not value.strip():
                print(f"{path.name}: empty translation of {key!r}")
                failed = True
            if key not in source:
                print(f"{path.name}: key not found in the sources: {key!r}")
                failed = True
            if sorted(re.findall(r"\{\w+\}", key)) != sorted(re.findall(r"\{\w+\}", value)):
                print(f"{path.name}: placeholders differ: {key!r}")
                failed = True
        for text in sorted(pages - entries.keys()):
            print(f"{path.name}: no entry for page text {text!r}")
        print(f"{path.name}: {len(entries)} entries")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
