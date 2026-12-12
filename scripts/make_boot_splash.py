#!/usr/bin/env python3
"""Convert an image to the 320 × 240 OpenOSC startup image format."""

import argparse
from pathlib import Path
import struct
import zlib

from PIL import Image, ImageOps

WIDTH, HEIGHT = 320, 240
HEADER = struct.Struct("<8sHHI")
MAGIC = b"OSCRGB1\0"


def encode(source: Path) -> bytes:
    with Image.open(source) as image:
        rgba = ImageOps.exif_transpose(image).convert("RGBA")
        fitted = ImageOps.contain(rgba, (WIDTH, HEIGHT), Image.Resampling.LANCZOS)
    background = Image.new("RGBA", (WIDTH, HEIGHT), "black")
    background.alpha_composite(fitted, ((WIDTH - fitted.width) // 2, (HEIGHT - fitted.height) // 2))

    pixels = bytearray(WIDTH * HEIGHT * 2)
    for index, (red, green, blue) in enumerate(struct.iter_unpack("BBB", background.convert("RGB").tobytes())):
        rgb565 = ((red >> 3) << 11) | ((green >> 2) << 5) | (blue >> 3)
        struct.pack_into("<H", pixels, index * 2, rgb565)
    return HEADER.pack(MAGIC, WIDTH, HEIGHT, zlib.crc32(pixels)) + pixels


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, help="input image such as PNG or JPEG")
    parser.add_argument("--output", type=Path, default=Path("BOOT.RGB"), help="destination (default: BOOT.RGB)")
    args = parser.parse_args()
    if args.image.resolve() == args.output.resolve():
        parser.error("the input and output paths must be different")
    try:
        args.output.write_bytes(encode(args.image))
    except (OSError, ValueError, Image.DecompressionBombError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
