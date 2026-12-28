#!/usr/bin/env python3
"""scripts/font_pack.py: the firmware's localized faces keep every metric of the checked-in fonts, keep
English's bitmaps (and every language's own name) built in, and the pack holds the other bitmaps byte
for byte; the files are reproducible.

  python3 -m unittest discover -s scripts/tests
"""
from pathlib import Path
import re
import struct
import sys
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import font_pack  # noqa: E402
import i18n  # noqa: E402

FACES = ("cjk_12", "cjk_14", "cjk_24", "hangul_12", "hangul_14", "hangul_24", "arabic_12", "arabic_14", "arabic_24", "ui_11c", "ui_12", "ui_14", "ui_24", "mono_12", "mono_14", "mono_24")


def generated_indices(text):
    return [int(value) for value in font_pack.INDEX.findall(text)]


def resident_array(text, name):
    body = re.search(rf"const uint8_t openosc_{name}_resident\[\] = \{{(.*?)\}};", text, re.S).group(1)
    return bytes(int(b, 16) for b in re.findall(r"0x([0-9a-f]{2})", body))


class Generated(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.output = Path(cls.folder.name)
        cls.data = font_pack.generate(cls.output)
        cls.faces = font_pack.load()
        cls.resident = font_pack.resident_characters()

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def test_every_localized_face(self):
        self.assertEqual(tuple(face.name for face in self.faces), FACES)

    def test_faces_keep_their_metrics(self):
        for face in self.faces:
            original = (ROOT / f"src/ui/fonts/{face.name}.c").read_text(encoding="utf-8")
            external = (self.output / f"{face.name}.c").read_text(encoding="utf-8")
            self.assertNotIn("glyph_bitmap[]", external)
            self.assertIn(f"extern const lv_font_fmt_txt_glyph_loader_t openosc_{face.name}_loader;", external)
            self.assertIn(".are_glyphs_dynamic_loaded = true,", external)
            strip = lambda text: re.sub(r"\.bitmap_index = \d+,", "", text)  # noqa: E731  Only where the bitmap lies.
            for pattern in (r"static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc\[\] = \{.*?\};",
                            r"static const uint16_t unicode_list_\d\[\] = \{.*?\};",
                            r"static const lv_font_fmt_txt_cmap_t cmaps\[\] =\s*\{.*?\n\};",
                            r"\.line_height = \d+,", r"\.base_line = -?\d+,", r"\.bitmap_format = \d+,",
                            r"\.bpp = \d+,", r"\.cmap_num = \d+,", r"\.fallback = [^,]+,", r"\.kern_dsc = [^,]+,"):
                self.assertEqual(re.findall(pattern, strip(original), re.S), re.findall(pattern, strip(external), re.S),
                                 f"{face.name}: {pattern}")

    def test_every_bitmap_is_where_its_index_says(self):
        for index, face in enumerate(self.faces):
            text = (self.output / f"{face.name}.c").read_text(encoding="utf-8")
            kept = resident_array(text, face.name)
            pixels, flags, offset, size = font_pack.FACE.unpack_from(self.data, font_pack.HEADER.size + index * 12)
            self.assertEqual((pixels, flags & 1), (face.size, int(face.compressed)))
            external = self.data[offset:offset + size]
            indices = generated_indices(text)
            self.assertEqual(len(indices), len(face.offsets))
            for gid, value in enumerate(indices):
                data = face.bytes_of(gid)
                if value & font_pack.EXTERNAL:
                    start = value & (font_pack.EXTERNAL - 1)
                    self.assertNotIn(face.characters[gid], self.resident)
                    self.assertEqual(external[start:start + len(data)], data, f"{face.name} glyph {gid}")
                else:
                    self.assertTrue(not gid or not data or face.characters[gid] in self.resident)
                    self.assertEqual(kept[value:value + len(data)], data, f"{face.name} glyph {gid}")
            self.assertEqual(kept[-4:], bytes(4)) # The RLE reader's look-ahead.

    def test_resident_repertoire(self):
        english = next(locale for locale in i18n.load() if locale.code == "en")
        for character in "AZaz09 °±µΩΔ×÷−↓Русский" "Español" "简体中文" "Français" "한국어" + i18n.displayed("فارسی"):
            self.assertIn(ord(character), self.resident, character)
        self.assertTrue(font_pack.used_characters(english) <= self.resident)
        for face in self.faces[len(font_pack.manifest()["localized"]["cjk"]):]: # Cyrillic and Spanish beyond the names: in the pack.
            external = {face.characters[gid] for gid in face.external(self.resident)}
            for character in "ЖЩЯжщяÁÚáéíóú¿«»":
                self.assertIn(ord(character), external, f"{face.name} {character}")

    def test_header_and_names(self):
        magic, fmt, header_bytes, count, total = font_pack.HEADER.unpack_from(self.data)
        self.assertEqual((magic, fmt, header_bytes, count, total), (b"OSCFONT1", 2, 220, len(FACES), len(self.data)))
        self.assertEqual(struct.unpack_from("<I", self.data, 216)[0], zlib.crc32(self.data[:216]))
        font_pack.check(self.data)
        self.assertEqual(font_pack.file_name(self.data), f"LNG-{zlib.crc32(self.data):08X}.FNT")
        header = (self.output / "font_pack.hpp").read_text(encoding="utf-8")
        self.assertIn(f"PackCrc = 0x{zlib.crc32(self.data):08X}U;", header)
        self.assertIn(f"PackBytes = {len(self.data)}U;", header)
        largest = max(face.length(gid) for face in self.faces for gid in face.external(self.resident))
        self.assertIn(f"LargestExternal = {largest}U;", header)
        languages = re.search(r"> Languages = \{\{(.*?)\}\};", header, re.S).group(1)
        self.assertEqual(re.findall(r'"([\w-]+)"', languages), ["de", "zh-CN", "ru", "es", "uk", "fr", "sk", "it", "ko", "nl", "pl", "fa"]) # English needs no pack.

    def test_release_packs_hold_only_the_selected_glyphs(self):
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder)
            for locale in i18n.load():
                with self.subTest(language=locale.code):
                    languages = i18n.release_locales(locale.code)
                    resident = font_pack.resident_characters(languages)
                    used = resident.union(*(font_pack.used_characters(entry) for entry in languages))
                    pack = font_pack.generate(output, locales=languages)
                    self.assertEqual(bool(pack), locale.code != "en")
                    if pack:
                        font_pack.check(pack)
                        self.assertLess(len(pack), len(self.data))
                    for face_index, face in enumerate(self.faces):
                        source = (output / f"{face.name}.c").read_text(encoding="utf-8")
                        kept = resident_array(source, face.name)
                        external = b""
                        if pack:
                            _, _, offset, size = font_pack.FACE.unpack_from(pack, font_pack.HEADER.size + face_index * 12)
                            external = pack[offset:offset + size]
                        for gid, (index, box) in enumerate(zip(generated_indices(source), font_pack.BOX.findall(source), strict=True)):
                            character = face.characters[gid]
                            if character not in used:
                                self.assertEqual(box, ("0", "0"), (face.name, character))
                                self.assertFalse(index & font_pack.EXTERNAL)
                                continue
                            bitmap = face.bytes_of(gid)
                            if bitmap and character not in resident:
                                self.assertTrue(index & font_pack.EXTERNAL)
                                start = index & (font_pack.EXTERNAL - 1)
                                self.assertEqual(external[start:start + len(bitmap)], bitmap)
                            else:
                                self.assertFalse(index & font_pack.EXTERNAL)
                                self.assertEqual(kept[index:index + len(bitmap)], bitmap)

    def test_legacy_pack_format(self):
        cjk = self.faces[:3]
        legacy = font_pack.pack([(face.size, face.compressed, face.bitmap) for face in cjk], fmt=1)
        font_pack.check(legacy)
        self.assertEqual(font_pack.HEADER.unpack_from(legacy)[2], 64)
        self.assertEqual(font_pack.file_name(legacy), f"CJK-{zlib.crc32(legacy):08X}.FNT")

    def test_check_refuses_malformed_packs(self):
        def resealed(data, size=220):
            data = bytearray(data)
            struct.pack_into("<I", data, size - 4, zlib.crc32(data[:size - 4]))
            return bytes(data)
        broken = {
            "short": self.data[:20],
            "truncated": self.data[:-1],
            "header CRC": self.data[:30] + bytes([self.data[30] ^ 1]) + self.data[31:],
            "format 3": resealed(self.data[:8] + struct.pack("<I", 3) + self.data[12:]),
            "17 faces": resealed(self.data[:16] + struct.pack("<I", 17) + self.data[20:]),
            "no faces": resealed(self.data[:16] + struct.pack("<I", 0) + self.data[20:]),
            "gap": resealed(self.data[:28] + struct.pack("<I", 224) + self.data[32:]),
            "empty face": resealed(self.data[:32] + struct.pack("<I", 0) + self.data[36:]),
        }
        if len(FACES) < font_pack.MAX_FACES[2]: # A slot after the last face (none while all 16 are used).
            broken["unused face"] = resealed(self.data[:24 + len(FACES) * 12] + struct.pack("<H", 12) +
                                             self.data[24 + len(FACES) * 12 + 2:])
        for name, data in broken.items():
            with self.subTest(name), self.assertRaises(ValueError):
                font_pack.check(data)

    def test_generation_is_reproducible(self):
        with tempfile.TemporaryDirectory() as again:
            self.assertEqual(font_pack.generate(Path(again)), self.data)
            for name in (*(f"{face}.c" for face in FACES), "font_pack.hpp"):
                self.assertEqual((Path(again) / name).read_bytes(), (self.output / name).read_bytes(), name)

    def test_reads_ranges_with_holes(self):
        # lv_font_conv writes a dense range with missing characters as FORMAT0_FULL (the Arabic subsets).
        import build_fonts
        source = (ROOT / "src/ui/fonts/arabic_12.c").read_text(encoding="utf-8")
        self.assertIn("LV_FONT_FMT_TXT_CMAP_FORMAT0_FULL", source)
        face = font_pack.parse("arabic_12", source)
        covered, _ = build_fonts.coverage(ROOT / "src/ui/fonts/arabic_12.c")
        self.assertEqual(sorted(face.characters[1:]), sorted(covered))
        start, length = map(int, re.search(r"\.range_start = (\d+), \.range_length = (\d+), \.glyph_id_start = \d+,\s*"
                                           r"\.unicode_list = NULL, \.glyph_id_ofs_list = glyph_id_ofs_list", source).groups())
        self.assertLess(len(covered & set(range(start, start + length))), length) # The holes are not characters.

    def test_rejects_a_font_it_cannot_split(self):
        source = (ROOT / "src/ui/fonts/cjk_12.c").read_text(encoding="utf-8")
        for broken in (source.replace("glyph_bitmap[] = {", "glyphs[] = {", 1),
                       source.replace(".glyph_bitmap = glyph_bitmap,", ".glyph_bitmap = NULL,", 1),
                       source.replace(".bitmap_index = 10,", ".bitmap_index = 999999,", 1)):
            with self.assertRaises(font_pack.PackError):
                font_pack.parse("cjk_12", broken)

    def test_layout_paths_match_the_firmware(self):
        header = (ROOT / "include/openosc/storage/font_pack_file.hpp").read_text(encoding="utf-8")
        self.assertIn(f'Directory = "{font_pack.DIRECTORY}"', header)
        self.assertIn(f"MaxHeaderBytes = {font_pack.header_bytes(2)};", header)


if __name__ == "__main__":
    unittest.main()
