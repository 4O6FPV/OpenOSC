#!/usr/bin/env python3
"""Package an application linked at 0x08040400 for OpenOSC Recovery.

Format 1 is the image Recovery programs: a 1 KiB header and the payload. Format 2 (the .OSC the build
writes) wraps one such image with resources, the font pack: a 256-byte header listing the parts,
each with its own CRC-32, then the image, then the resources in order (include/openosc/update/package.hpp).
"""
import argparse
from pathlib import Path
import struct
import zlib

import board_config

HEADER_BYTES = 1024
LOAD_ADDRESS = board_config.VECTOR_BASE
TRAILER_MAGIC = b"OSCTRLR1"
TRAILER = struct.Struct("<8s5I")
PACKAGE_MAGIC = b"OPENOSC2"
PACKAGE_FORMAT = 2
PACKAGE_HEADER_BYTES = 256
PACKAGE = struct.Struct("<8s7I")         # magic, format, header bytes, board, image offset, bytes, CRC, resources
RESOURCE = struct.Struct("<4I")          # kind, offset, bytes, CRC
MAX_RESOURCES = 4
MAX_RESOURCE_BYTES = 1024 * 1024
RESOURCE_FONTS = 1


def image_name(board):
    """The packaged application's file name, next to firmware.bin: OpenOSC-Firmware-ZT703S.OSC."""
    return f"OpenOSC-Firmware-{board.name}.OSC"


def read_trailer(image):
    """Return (board_id, program_bytes) of a valid trailer, or None for an unmarked image (no trailer
    magic). A marker that does not describe the program before it, as Recovery checks it, is an error:
    such an image is neither marked again nor packaged without its board."""
    if len(image) < TRAILER.size or image[-TRAILER.size:-TRAILER.size + len(TRAILER_MAGIC)] != TRAILER_MAGIC:
        return None
    _, board_id, load, program_bytes, program_crc, crc = TRAILER.unpack_from(image, len(image) - TRAILER.size)
    if (crc != zlib.crc32(image[-TRAILER.size:-4]) or load != LOAD_ADDRESS
            or program_bytes != len(image) - TRAILER.size or program_crc != zlib.crc32(image[:program_bytes])):
        raise ValueError("image board marker does not describe its program")
    return board_id, program_bytes


def add_trailer(program, board):
    """Name the target board after the linked program; the program's own bytes do not move."""
    if read_trailer(program):
        raise ValueError("image already has a board marker")
    body = TRAILER_MAGIC + struct.pack("<4I", board.image_board_id, LOAD_ADDRESS, len(program), zlib.crc32(program))
    return program + body + struct.pack("<I", zlib.crc32(body))


def check_version(encoded):
    if not encoded or len(encoded) > 31 or any(c < 32 or c > 126 for c in encoded):
        raise ValueError("version must contain 1..31 printable ASCII characters")


def check_payload(payload, board):
    """The program's size and vectors as Recovery checks them (ImageValidator::header, vectors)."""
    if not 8 <= len(payload) <= board.max_payload:
        raise ValueError("application does not fit in the application region")
    sp, pc = struct.unpack_from("<II", payload)
    if sp & 7 or not 0x20000000 < sp <= 0x2001FF00:
        raise ValueError("initial stack must be 8-byte aligned in DTCM below 0x2001FF00")
    if not pc & 1 or not LOAD_ADDRESS + 8 <= pc & ~1 < LOAD_ADDRESS + len(payload):
        raise ValueError(f"reset vector must point inside this payload at 0x{LOAD_ADDRESS:08X}")


def package(payload, version, board):
    marker = read_trailer(payload)
    if marker and marker[0] != board.image_board_id:
        raise ValueError(f"image is marked for another board, not {board.name}")
    encoded = version.encode("ascii")
    check_version(encoded)
    check_payload(payload, board)
    header = bytearray(HEADER_BYTES)
    struct.pack_into("<8s6I32s", header, 0, b"OPENOSC1", 1, HEADER_BYTES, board.image_board_id,
                     LOAD_ADDRESS, len(payload), zlib.crc32(payload), encoded)
    struct.pack_into("<I", header, 64, zlib.crc32(header))
    return bytes(header) + payload


def bundle(image, resources, board):
    """A format 2 package: `image` (format 1, from package()) and (kind, bytes) resources after it."""
    check_image(image, board)
    if len(resources) > MAX_RESOURCES or len({kind for kind, _ in resources}) != len(resources):
        raise ValueError("a package lists each resource kind once, at most four")
    table, offset = b"", PACKAGE_HEADER_BYTES + len(image)
    for kind, data in resources:
        check_resource(kind, data)
        table += RESOURCE.pack(kind, offset, len(data), zlib.crc32(data))
        offset += len(data)
    header = bytearray(PACKAGE_HEADER_BYTES)
    PACKAGE.pack_into(header, 0, PACKAGE_MAGIC, PACKAGE_FORMAT, PACKAGE_HEADER_BYTES, board.image_board_id,
                      PACKAGE_HEADER_BYTES, len(image), zlib.crc32(image), len(resources))
    header[PACKAGE.size:PACKAGE.size + len(table)] = table
    struct.pack_into("<I", header, PACKAGE_HEADER_BYTES - 4, zlib.crc32(header[:-4]))
    return bytes(header) + image + b"".join(data for _, data in resources)


def check_image(image, board):
    """A format 1 image for `board` as Recovery checks it: header, CRCs, version, size and vectors."""
    if len(image) < HEADER_BYTES + 8 or image[:8] != b"OPENOSC1":
        raise ValueError("not a format 1 image")
    _, fmt, size, board_id, load, payload, crc, version = struct.unpack_from("<8s6I32s", image)
    if version[31] or b"\0" not in version:
        raise ValueError("format 1 image version is not terminated")
    check_version(version.split(b"\0", 1)[0])
    header = bytearray(image[:HEADER_BYTES])
    struct.pack_into("<I", header, 64, 0)
    if fmt != 1 or size != HEADER_BYTES or load != LOAD_ADDRESS or payload != len(image) - HEADER_BYTES \
            or crc != zlib.crc32(image[HEADER_BYTES:]) or struct.unpack_from("<I", image, 64)[0] != zlib.crc32(header):
        raise ValueError("format 1 image header does not describe its payload")
    if board_id != board.image_board_id:
        raise ValueError(f"image is for another board, not {board.name}")
    check_payload(image[HEADER_BYTES:], board)


def check_resource(kind, data):
    """A resource Recovery accepts: a font pack with a valid header (FontPackFile::read)."""
    if kind != RESOURCE_FONTS or not 0 < len(data) <= MAX_RESOURCE_BYTES:
        raise ValueError(f"unsupported resource kind {kind} or size {len(data)}")
    import font_pack
    font_pack.check(data)


def unbundle(data, board):
    """(image, [(kind, bytes)]) of a format 2 package for `board`, checked as Recovery checks it."""
    if len(data) < PACKAGE_HEADER_BYTES or data[:8] != PACKAGE_MAGIC:
        raise ValueError("not a format 2 package")
    _, fmt, size, board_id, offset, image_bytes, image_crc, count = PACKAGE.unpack_from(data)
    if fmt != PACKAGE_FORMAT or size != PACKAGE_HEADER_BYTES \
            or struct.unpack_from("<I", data, PACKAGE_HEADER_BYTES - 4)[0] != zlib.crc32(data[:PACKAGE_HEADER_BYTES - 4]):
        raise ValueError("format 2 package header is invalid")
    if board_id != board.image_board_id:
        raise ValueError(f"package is for another board, not {board.name}")
    tail = data[PACKAGE.size + MAX_RESOURCES * RESOURCE.size:PACKAGE_HEADER_BYTES - 4]
    if offset != PACKAGE_HEADER_BYTES or count > MAX_RESOURCES or any(tail):
        raise ValueError("format 2 package layout is invalid")
    image = data[offset:offset + image_bytes]
    if len(image) != image_bytes or zlib.crc32(image) != image_crc:
        raise ValueError("format 2 package image CRC failed")
    check_image(image, board)
    resources, end = [], offset + image_bytes
    for index in range(MAX_RESOURCES):
        kind, start, length, crc = RESOURCE.unpack_from(data, PACKAGE.size + index * RESOURCE.size)
        if index >= count:
            if kind or start or length or crc:
                raise ValueError("format 2 package lists an unused resource")
            continue
        part = data[start:start + length]
        if kind != RESOURCE_FONTS or start != end or not 0 < length <= MAX_RESOURCE_BYTES \
                or len(part) != length or zlib.crc32(part) != crc or kind in (k for k, _ in resources):
            raise ValueError(f"format 2 package resource {index} is invalid")
        check_resource(kind, part)
        resources.append((kind, part))
        end += length
    if end != len(data):
        raise ValueError("format 2 package has bytes after its last part")
    return image, resources


def image_section(data, board):
    """The format 1 image Recovery programs from an .OSC of either format."""
    if data[:8] == PACKAGE_MAGIC:
        return unbundle(data, board)[0]
    check_image(data, board)
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--version", required=True)
    parser.add_argument("--board", required=True, choices=board_config.available())
    parser.add_argument("--fonts", type=Path, help="font pack (scripts/font_pack.py): write format 2")
    args = parser.parse_args()
    board = board_config.load(args.board)
    try:
        image = package(args.input.read_bytes(), args.version, board)
        data = bundle(image, [(RESOURCE_FONTS, args.fonts.read_bytes())], board) if args.fonts else image
    except (ValueError, UnicodeError, OSError) as error:
        parser.error(str(error))
    args.output.write_bytes(data)
    print(f"{args.output}: {len(data)} bytes, payload CRC32 {zlib.crc32(image[HEADER_BYTES:]):08X}")


if __name__ == "__main__":
    main()
