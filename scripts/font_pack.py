#!/usr/bin/env python3
"""Split the localized fonts into built-in metrics and an external bitmap pack.

  python3 scripts/font_pack.py --output DIR    # write the firmware's generated files to DIR

The checked-in fonts (src/ui/fonts/*.c of config/fonts.json "localized": the faces that draw translated
text and their CJK fallbacks, from scripts/build_fonts.py) stay the source: the host tests draw them as
they are. The application build derives from them, unchanged:
- each face's C file with the same glyph descriptors, character maps, line metrics and bitmap format
  (RLE for cjk_24), and LVGL's on-demand glyph loader. The bitmaps English needs stay in it, in flash:
  ASCII, the manifest's default symbols, every character of the English texts and of every language's
  own name (Settings > Language reads the same without the pack). The other glyphs' bitmaps go to the
  pack: their bitmap_index then carries External and their offset in it;
- the font pack: those bitmaps byte for byte, per face, behind a small header (format 2). Its CRC-32
  names it (/openosc/FONTS/LNG-XXXXXXXX.FNT) and is compiled into the application, which uses no other;
- font_pack.hpp: the pack's size, CRC and face table, the languages that need it and their cache shapes.
"""
import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import re
import struct
import sys
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import i18n  # noqa: E402

FONTS = ROOT / "src/ui/fonts"
MANIFEST = ROOT / "config/fonts.json"
MAGIC = b"OSCFONT1"
FORMAT = 2                               # Format 1: the CJK pack of earlier firmware (3 faces, whole arrays).
HEADER = struct.Struct("<8s4I")          # magic, format, header bytes, face count, pack bytes
FACE = struct.Struct("<HHII")            # pixel size, flags, offset, bytes
FACE_COMPRESSED = 1
MAX_FACES = {1: 3, 2: 16}
EXTERNAL = 1 << 19                       # bitmap_index flag (LVGL's 20-bit field): the bitmap is in the pack.
GROUPS = (12, 16)                        # Cache pools by pixel size: up to 12, up to 16, larger.
DIRECTORY = "/openosc/FONTS"  # FontPackFile::Directory


def header_bytes(fmt):
    return HEADER.size + MAX_FACES[fmt] * FACE.size + 4  # ... and the CRC-32 of the bytes before it


BITMAP = re.compile(r"/\*Store the image of the glyphs\*/\s*static LV_ATTRIBUTE_LARGE_CONST const uint8_t "
                    r"glyph_bitmap\[\] = \{(.*?)\};\n", re.S)
INDEX = re.compile(r"\.bitmap_index = (\d+),")
BOX = re.compile(r"\.box_w = (\d+), \.box_h = (\d+)")
FORMAT_FIELD = re.compile(r"\.bitmap_format = (\d+),")
BITMAP_FIELD = "    .glyph_bitmap = glyph_bitmap,\n"
SIZE = re.compile(r"\* Size: (\d+) px")
CMAP = re.compile(r"\.range_start = (\d+), \.range_length = (\d+), \.glyph_id_start = (\d+),\s*"
                  r"\.unicode_list = (\w+), \.glyph_id_ofs_list = (\w+), \.list_length = (\d+), \.type = (\w+)", re.S)


class PackError(Exception):
    pass


@dataclass
class Face:
    name: str            # cjk_12
    size: int            # pixel size
    source: str          # the checked-in C file
    bitmap: bytes        # its glyph_bitmap array
    offsets: list        # bitmap_index per glyph id (0: the reserved empty glyph)
    compressed: bool
    characters: list     # code point per glyph id (0 for the reserved glyph)

    def length(self, gid):
        end = self.offsets[gid + 1] if gid + 1 < len(self.offsets) else len(self.bitmap)
        return end - self.offsets[gid]

    def bytes_of(self, gid):
        return self.bitmap[self.offsets[gid]:self.offsets[gid] + self.length(gid)]

    def split(self, resident, allowed=None):
        """The bitmaps kept in flash, those for the pack, and each glyph's new bitmap_index."""
        kept, external, indices = b"", b"", []
        for gid, code in enumerate(self.characters):
            data = self.bytes_of(gid) if allowed is None or code in allowed else b""
            if not gid or not data or code in resident:
                indices.append(len(kept))
                kept += data
            else:
                indices.append(EXTERNAL | len(external))
                external += data
        if len(kept) >= EXTERNAL or len(external) >= EXTERNAL:
            raise PackError(f"{self.name}: bitmaps beyond bitmap_index")
        return kept, external, indices

    def external(self, resident):
        return [gid for gid, code in enumerate(self.characters) if gid and self.length(gid) and code not in resident]

    @property
    def group(self):
        return sum(self.size > limit for limit in GROUPS)


def manifest():
    return json.loads(MANIFEST.read_text(encoding="utf-8"))


def faces_of_manifest():
    """The CJK fallbacks, then the faces that draw translated text."""
    localized = manifest()["localized"]
    return [*localized["cjk"], *localized["faces"]]


def used_characters(locale):
    used = set(i18n.displayed(locale.name))
    for entry in locale.entries.values():
        for text in entry.variants.values():
            used.update(i18n.displayed(text))
    return {ord(c) for c in used}


def resident_characters(locales=None):
    """What stays in flash: ASCII, the default symbols, English's texts and every language's own name."""
    locales = locales or i18n.load()
    english = next(locale for locale in locales if locale.code == "en")
    symbols = manifest()["converter"]["default_symbols"]
    return set(range(0x20, 0x7f)) | set(map(ord, symbols)) | used_characters(english) | \
        {ord(c) for locale in locales for c in i18n.displayed(locale.name)}


def parse(name, text):
    """A lv_font_conv C file: its bitmap bytes, glyph offsets and the code point of each glyph."""
    match = BITMAP.search(text)
    if not match:
        raise PackError(f"{name}: no glyph_bitmap array")
    bitmap = bytes(int(value, 16) for value in re.findall(r"0x[0-9a-fA-F]+", match.group(1)))
    offsets = [int(value) for value in INDEX.findall(text)]
    if not offsets or offsets[0] != 0 or offsets != sorted(offsets) or offsets[-1] > len(bitmap):
        raise PackError(f"{name}: glyph offsets do not describe the bitmap array")
    if text.count(BITMAP_FIELD) != 1:
        raise PackError(f"{name}: unexpected font descriptor")
    fmt = FORMAT_FIELD.search(text)
    size = SIZE.search(text)
    if not fmt or not size:
        raise PackError(f"{name}: no bitmap format or size")
    characters = [0] * len(offsets)
    for start, length, first, listed, offsets_list, count, kind in CMAP.findall(text):
        start, first, count = int(start), int(first), int(count)
        glyphs = None # Glyph id offsets other than 0, 1, 2...: FORMAT0_FULL.
        if kind == "LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY" and listed == "NULL" and offsets_list == "NULL":
            codes = range(start, start + int(length))
        elif kind == "LV_FONT_FMT_TXT_CMAP_FORMAT0_FULL" and listed == "NULL":
            # A range with holes (lv_font_conv): an offset of 0 after the first character is a missing one.
            match = re.search(rf"static const uint8_t {re.escape(offsets_list)}\[\] = \{{(.*?)\}};", text, re.S)
            if not match:
                raise PackError(f"{name}: missing glyph offsets {offsets_list}")
            offsets_of = [int(x, 0) for x in re.findall(r"0x[0-9a-fA-F]+|\d+", match.group(1))]
            if len(offsets_of) != int(length):
                raise PackError(f"{name}: {offsets_list} has {len(offsets_of)} entries, not {length}")
            present = [(i, o) for i, o in enumerate(offsets_of) if i == 0 or o]
            codes, glyphs = [start + i for i, _ in present], [o for _, o in present]
        elif kind == "LV_FONT_FMT_TXT_CMAP_SPARSE_TINY" and offsets_list == "NULL":
            match = re.search(rf"static const uint16_t {re.escape(listed)}\[\] = \{{(.*?)\}};", text, re.S)
            if not match:
                raise PackError(f"{name}: missing sparse table {listed}")
            body = match.group(1)
            codes = [start + int(x, 0) for x in re.findall(r"0x[0-9a-fA-F]+|\d+", body)]
            if len(codes) != count:
                raise PackError(f"{name}: {listed} has {len(codes)} entries, not {count}")
        else:
            raise PackError(f"{name}: unsupported character map {kind}")
        for index, code in enumerate(codes):
            glyph = first + (glyphs[index] if glyphs else index)
            if not 0 < glyph < len(characters):
                raise PackError(f"{name}: glyph id {glyph} outside the glyph table")
            characters[glyph] = code
    if any(c == 0 for c in characters[1:]):
        raise PackError(f"{name}: a glyph without a character")
    return Face(name, int(size.group(1)), text, bitmap, offsets, fmt.group(1) != "0", characters)


def load(names=None, folder=FONTS):
    return [parse(name, (folder / f"{name}.c").read_text(encoding="utf-8")) for name in names or faces_of_manifest()]


def pack(parts, fmt=FORMAT):
    """A pack file of `parts` ((pixel size, compressed, bitmaps) per face): the header, then the bitmaps."""
    if not 1 <= len(parts) <= MAX_FACES[fmt] or any(not data for _, _, data in parts):
        raise PackError(f"{len(parts)} faces or an empty one; format {fmt} holds 1..{MAX_FACES[fmt]}")
    size = header_bytes(fmt)
    offset, table, body = size, b"", b""
    for pixels, compressed, data in parts:
        table += FACE.pack(pixels, FACE_COMPRESSED if compressed else 0, offset, len(data))
        body += data
        offset += len(data)
    table = table.ljust(MAX_FACES[fmt] * FACE.size, b"\0")
    header = HEADER.pack(MAGIC, fmt, size, len(parts), size + len(body)) + table
    return header + struct.pack("<I", zlib.crc32(header)) + body


def check(data):
    """A pack Recovery accepts (FontPackFile::valid, format 1 or 2): header, its CRC, faces filling the file."""
    if len(data) < HEADER.size:
        raise ValueError("font pack shorter than its header")
    magic, fmt, size, count, total = HEADER.unpack_from(data)
    if magic != MAGIC or fmt not in MAX_FACES or size != header_bytes(fmt) or len(data) < size or total != len(data) \
            or not 1 <= count <= MAX_FACES[fmt] or struct.unpack_from("<I", data, size - 4)[0] != zlib.crc32(data[:size - 4]):
        raise ValueError("font pack header is invalid")
    end = size
    for index in range(MAX_FACES[fmt]):
        pixels, flags, offset, length = FACE.unpack_from(data, HEADER.size + index * FACE.size)
        if index >= count:
            if pixels or flags or offset or length:
                raise ValueError("font pack lists an unused face")
            continue
        if not pixels or not length or flags & ~FACE_COMPRESSED or offset != end or length > len(data) - end:
            raise ValueError(f"font pack face {index} is invalid")
        end += length
    if end != len(data):
        raise ValueError("font pack faces do not fill the file")


def file_name(data):
    """FontPackFile::path: format 1 (the CJK pack of earlier firmware) CJK-, format 2 LNG-."""
    prefix = "CJK" if HEADER.unpack_from(data)[1] == 1 else "LNG"
    return f"{prefix}-{zlib.crc32(data):08X}.FNT"


def external_source(face, kept, indices, allowed=None):
    """The face's C file with its resident bitmaps and the others' places in the pack: the glyph
    descriptors' metrics, the character maps, line metrics and bitmap format exactly as generated."""
    loader = f"openosc_{face.name}_loader"
    note = (f"/*Generated from src/ui/fonts/{face.name}.c by scripts/font_pack.py: do not edit. The bitmaps of\n"
            f" *English, the default symbols and the languages' own names; the others are in the font pack\n"
            f" *(bitmap_index with bit 19 set), read by LVGL's glyph loader {loader} (src/ui/external_fonts/).\n"
            f" *Padded: LVGL's RLE reader may look one byte past a glyph.*/\n"
            f"const uint8_t openosc_{face.name}_resident[] = {{\n{c_bytes(kept + bytes(4))}\n}};\n"
            f"extern const lv_font_fmt_txt_glyph_loader_t {loader};\n")
    text = BITMAP.sub(lambda _: note, face.source, count=1)
    numbers = iter(indices)
    text = INDEX.sub(lambda _: f".bitmap_index = {next(numbers)},", text)
    if allowed is not None:
        if len(BOX.findall(text)) != len(face.characters):
            raise PackError(f"{face.name}: unexpected glyph boxes")
        # An omitted character has no bitmap. A zero-sized box keeps LVGL from reading one.
        codes = iter(face.characters)
        text = BOX.sub(lambda match: match[0] if next(codes) in allowed else ".box_w = 0, .box_h = 0", text)
    return text.replace(BITMAP_FIELD, f"    .glyph_bitmap = (const uint8_t *)&{loader},\n"
                                      f"    .are_glyphs_dynamic_loaded = true,\n", 1)


def pack_languages(faces, resident, locales=None):
    """The languages whose texts draw any glyph of the pack."""
    external = {face.characters[gid] for face in faces for gid in face.external(resident)}
    return [locale.code for locale in locales or i18n.load() if used_characters(locale) & external]


def shapes(faces, resident, languages, locales=None):
    """Per language and cache pool: the largest bitmap its texts take from the pack (0: none), plus one."""
    by_code = {locale.code: locale for locale in locales or i18n.load()}
    table = []
    for code in languages:
        used = used_characters(by_code[code])
        largest = [0] * (len(GROUPS) + 1)
        for face in faces:
            for gid in face.external(resident):
                if face.characters[gid] in used:
                    largest[face.group] = max(largest[face.group], face.length(gid) + 1)
        table.append((code, largest))
    return table


def c_bytes(data, indent="    "):
    lines = [indent + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) + "," for i in range(0, len(data), 16)]
    return "\n".join(lines) if lines else indent + "0"


def header_source(faces, splits, data, resident, locales=None):
    """font_pack.hpp: what the application knows of its pack."""
    languages = pack_languages(faces, resident, locales)
    lines = [
        "// Generated by scripts/font_pack.py from the localized fonts of src/ui/fonts: do not edit.",
        "#pragma once",
        "#include <array>",
        "#include <cstdint>",
        "",
        "namespace openosc::fonts::generated {",
        f"inline constexpr uint32_t PackBytes = {len(data)}U;",
        f"inline constexpr uint32_t PackCrc = 0x{zlib.crc32(data):08X}U;",
        f"inline constexpr uint32_t PackFormat = {FORMAT};",
        f"// Published as {DIRECTORY}/{file_name(data)} (FontPackFile::path)." if data else "// No external bitmaps.",
        f"inline constexpr unsigned FaceCount = {len(faces)};",
        f"inline constexpr uint32_t External = 0x{EXTERNAL:X}U; // In bitmap_index: an offset in the face's pack bitmaps.",
        "// The faces in pack order: X(name) for each openosc_<name> font, its openosc_<name>_loader and the",
        "// bitmaps kept in flash, openosc_<name>_resident.",
        f"#define OPENOSC_FONT_PACK_FACES(X) {' '.join(f'X({face.name})' for face in faces)}",
        "struct Face {",
        "    uint16_t pixels, flags;      // As the pack's header lists them.",
        "    uint32_t offset, bytes;      // Its bitmaps in the pack.",
        "    uint16_t glyphs;             // Glyph ids (0 reserved).",
        "    uint8_t pool;                // The cache pool of its size.",
        "};",
        "inline constexpr Face Faces[FaceCount] = {",
    ]
    offset = header_bytes(FORMAT) if data else 0
    for face, (_, external, _) in zip(faces, splits):
        flags = FACE_COMPRESSED if face.compressed else 0
        lines.append(f"    {{{face.size}, {flags}, {offset}U, {len(external)}U, {len(face.offsets)}, {face.group}}}, // {face.name}")
        offset += len(external)
    pools = [max((face.length(gid) + 1 for face, (_, _, indices) in zip(faces, splits) if face.group == group
                  for gid, index in enumerate(indices) if index & EXTERNAL), default=0)
             for group in range(len(GROUPS) + 1)]
    lines += [
        "};",
        f"inline constexpr unsigned Pools = {len(GROUPS) + 1};",
        "// Per pool the largest bitmap of any of its faces in the pack, and one byte the RLE reader may take.",
        f"inline constexpr uint16_t PoolLargest[Pools] = {{{', '.join(map(str, pools))}}};",
        f"inline constexpr uint16_t LargestExternal = {max(pools)};",
        "// The languages whose texts draw glyphs of the pack, and per cache pool the largest such bitmap",
        "// (and one byte; 0: none) as those texts need it.",
        "struct Language { const char *code; uint16_t slotBytes[Pools]; };",
        f"inline constexpr std::array<Language, {len(languages)}> Languages = {{{{",
        *(f"    {{\"{code}\", {{{', '.join(map(str, sizes))}}}}}," for code, sizes in shapes(faces, resident, languages, locales)),
        "}};",
        "} // namespace openosc::fonts::generated",
        "",
    ]
    return "\n".join(lines)


def generate(output, names=None, folder=FONTS, locales=None):
    """Writes the firmware's files to `output` (only those whose content changed); returns the pack."""
    faces = load(names, folder)
    languages = locales if locales is not None else i18n.load()
    resident = resident_characters(languages)
    allowed = resident.union(*(used_characters(locale) for locale in languages)) if locales is not None else None
    splits = [face.split(resident, allowed) for face in faces]
    data = b""
    if any(external for _, external, _ in splits):
        # Format 2 lists all faces in loader order and requires a nonempty entry for each.
        splits = [(kept, external or b"\0", indices) for kept, external, indices in splits]
        data = pack([(face.size, face.compressed, external) for face, (_, external, _) in zip(faces, splits)])
    output.mkdir(parents=True, exist_ok=True)
    files = {f"{face.name}.c": external_source(face, kept, indices, allowed)
             for face, (kept, _, indices) in zip(faces, splits)}
    files["font_pack.hpp"] = header_source(faces, splits, data, resident, languages)
    for name, text in files.items():
        path = output / name
        if not path.exists() or path.read_text(encoding="utf-8") != text:
            path.write_text(text, encoding="utf-8")
    pack_path = output / "font_pack.bin"
    if not pack_path.exists() or pack_path.read_bytes() != data:
        pack_path.write_bytes(data)
    return data


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        data = generate(args.output)
    except (PackError, i18n.LocaleError) as error:
        parser.error(str(error))
    if data:
        print(f"{args.output / 'font_pack.bin'}: {len(data)} bytes, {DIRECTORY}/{file_name(data)}")
    else:
        print(f"{args.output / 'font_pack.bin'}: 0 bytes (no external font pack needed)")


if __name__ == "__main__":
    main()
