#!/usr/bin/env python3
"""scripts/vector_table.py: section_address finds a section by name and refuses malformed ELF files
with ValueError.

  python3 -m unittest discover -s scripts/tests
"""
from pathlib import Path
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import vector_table  # noqa: E402

SECTION = struct.Struct("<IIIIIIIIII")  # name, type, flags, address, offset, size, link, info, align, entsize


def elf(names=b"\0.isr_vector\0.shstrtab\0", sections=((0, 0), (1, 0x08020000), (13, 0)), shstrndx=2,
        string_size=None):
    """A minimal ELF32 little-endian file: the header, the section name table, the section headers."""
    strings = 52
    shoff = strings + len(names)
    headers = b""
    for index, (name, address) in enumerate(sections):
        offset, size = (strings, len(names) if string_size is None else string_size) if index == shstrndx else (0, 0)
        headers += SECTION.pack(name, 3 if index == shstrndx else 1, 0, address, offset, size, 0, 0, 1, 0)
    header = b"\x7fELF\x01\x01\x01" + bytes(9) + struct.pack("<HHIIIIIHHHHHH", 2, 40, 1, 0, 0, shoff, 0, 52, 0, 0,
                                                             SECTION.size, len(sections), shstrndx)
    return header + names + headers


class SectionAddress(unittest.TestCase):
    def test_finds_the_section(self):
        self.assertEqual(vector_table.section_address(elf(), ".isr_vector"), 0x08020000)
        with self.assertRaisesRegex(ValueError, "No .text section"):
            vector_table.section_address(elf(), ".text")

    def test_refuses_malformed_files(self):
        good = elf()
        broken = {
            "short": good[:40],
            "not ELF": b"\0" + good[1:],
            "section table beyond the file": good[:-1],
            "name table index": elf(shstrndx=3),
            "name table beyond the file": elf(string_size=1000),
            # .isr_vector's name runs to the NUL after it only outside the declared table.
            "name ends outside its table": elf(string_size=5),
            "name starts outside its table": elf(sections=((0, 0), (500, 0x08020000), (13, 0))),
        }
        for name, data in broken.items():
            with self.subTest(name), self.assertRaises(ValueError):
                vector_table.section_address(data, ".isr_vector")


if __name__ == "__main__":
    unittest.main()
