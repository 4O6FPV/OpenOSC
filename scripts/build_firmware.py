#!/usr/bin/env python3
"""Build OpenOSC and collect the versioned release assets."""

import argparse
import csv
import gzip
from dataclasses import dataclass
from hashlib import sha256
from http.client import HTTPException
from io import BytesIO
import json
import os
from pathlib import Path
import re
from shutil import copyfile
import struct
import subprocess
from tempfile import TemporaryDirectory
from urllib.error import HTTPError
from urllib.request import urlopen
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo
import zlib

import bin_to_ztk
import board_config
import i18n
import package_image

ROOT = Path(__file__).resolve().parents[1]
ESP = ROOT / "src/esp32"
ESP_BUILD = ESP / ".pio/build"


@dataclass(frozen=True)
class EspTarget:
    """A Wireless Module MCU built from the shared src/esp32 project."""

    key: str  # The ESP-IDF target name and the PlatformIO environment prefix.
    chip: str
    chip_id: int  # esp_chip_id_t in the image header.

    @property
    def app(self):
        return f"{self.key}-supermini"

    @property
    def panel_app(self):
        return f"{self.key}-supermini-panel"

    @property
    def recovery(self):
        return f"{self.key}-recovery"

    def output(self, panel=False):
        output = ROOT / "build" / self.key
        return output / "panel" if panel else output

    def image(self, suffix=""):
        return f"OpenOSC-Companion-{self.chip}{suffix}.bin"

    def archive(self, version):
        return f"OpenOSC-{self.chip}-v{version}.zip"


ESP32C3 = EspTarget("esp32c3", "ESP32-C3", 0x0005)
ESP32S3 = EspTarget("esp32s3", "ESP32-S3", 0x0009)
ESP32C6 = EspTarget("esp32c6", "ESP32-C6", 0x000D)
ESP_TARGETS = (ESP32C3, ESP32S3)  # The release set.
ALL_ESP_TARGETS = (*ESP_TARGETS, ESP32C6)  # The C6 is built only when --esp32-target names it.
PANEL_ASSET = "openosc-panel.html.gz"
PANEL_RELEASES = "https://github.com/Fyfar/openosc-panel/releases"
PANEL_SIZE_LIMIT = 256 * 1024  # Maximum compressed bundle size in bytes.
# Only apply the downstream menu fix to known affected Panel releases (#619).
PANEL_MENU_FIX = {
    "2d3f038d0f2f537fa630e042860962729b105bd1c7536f27d0e12e7a9f8bdba0": "v0.48.0",
    "c2730aa525f7c57b44b86c337c3fe58b025c493b9cc9decd397824837ea703a7": "v0.49.0",
}
STM32_BUILDS = (
    ("zt703s", "recovery", "firmware"),
    ("zt706s", "zt706s_recovery", "zt706s_firmware"),
)


def apply_panel_menu_fix(data):
    version = PANEL_MENU_FIX.get(sha256(data).hexdigest())
    if version is None:
        return data
    html = gzip.decompress(data)
    css = (ESP / "panel_menu.css").read_bytes()
    fixed = html.replace(b"</head>", b"<style>\n" + css + b"</style>\n</head>", 1)
    if fixed == html:
        raise ValueError(f"Cannot insert menu styles in OpenOSC Panel {version}")
    print(f"Applying menu styles for OpenOSC Panel {version}", flush=True)
    return gzip.compress(fixed, compresslevel=9, mtime=0)


def download_panel(output, tag=None):
    release = "latest/download" if tag is None else f"download/{tag}"
    url = f"{PANEL_RELEASES}/{release}/{PANEL_ASSET}"
    try:
        with urlopen(url, timeout=30) as response:
            data = response.read(PANEL_SIZE_LIMIT + 1)
    except HTTPError as error:
        error.close()
        if error.code == 404:
            raise ValueError(f"No {PANEL_ASSET} found at {url}. Panel releases include it starting with v0.31.0.") from error
        raise
    data = apply_panel_menu_fix(data)
    if len(data) > PANEL_SIZE_LIMIT:
        raise ValueError(f"OpenOSC Panel bundle exceeds {PANEL_SIZE_LIMIT:,} bytes")
    try:
        with gzip.GzipFile(fileobj=BytesIO(data)) as stream:
            start = stream.read(512).removeprefix(b"\xef\xbb\xbf").lstrip().lower()
            if not start.startswith((b"<!doctype html", b"<html")):
                raise ValueError("OpenOSC Panel bundle does not contain HTML")
            while stream.read(64 * 1024):
                pass  # Read through the gzip trailer to check its checksum.
    except (OSError, EOFError, zlib.error) as error:
        raise ValueError(f"Invalid OpenOSC Panel gzip bundle: {error}") from error

    stage_panel(output, data)
    print(f"OpenOSC Panel from {url} ({len(data):,} bytes, SHA-256 {sha256(data).hexdigest()})", flush=True)
    return data


def stage_panel(output, data):
    """Place a checked Panel bundle where a -panel PlatformIO environment embeds it."""
    output.mkdir(parents=True, exist_ok=True)
    asset = output / PANEL_ASSET
    if not asset.is_file() or asset.read_bytes() != data:
        with TemporaryDirectory(prefix=".panel-", dir=output) as directory:
            staged = Path(directory) / PANEL_ASSET
            staged.write_bytes(data)
            staged.replace(asset)


def partitions(target=None):
    # A target may have its own table (partitions_<key>.csv); the others share partitions.csv.
    table = ESP / f"partitions_{target.key}.csv" if target is not None else ESP / "partitions.csv"
    if not table.is_file():
        table = ESP / "partitions.csv"
    with table.open(encoding="ascii") as stream:
        rows = csv.reader(line for line in stream if line.strip() and not line.lstrip().startswith("#"))
        return {row[0].strip(): (int(row[3], 0), int(row[4], 0)) for row in rows}


def ota_selection(size):
    # esp_ota_select_entry_t. Slot 0 starts at sequence 1 and state ESP_OTA_IMG_VALID.
    seq = struct.pack("<I", 1)
    crc = zlib.crc32(seq, 0xFFFFFFFF)
    entry = seq + b"\xff" * 20 + struct.pack("<II", 2, crc)
    return entry.ljust(size, b"\xff")


def check_chip(path, image, target):
    # esp_image_header_t: magic at byte 0 and the 16-bit esp_chip_id_t at byte 12.
    if image[:1] != b"\xe9" or len(image) < 24:
        raise ValueError(f"{path} is not an ESP image")
    chip_id = struct.unpack_from("<H", image, 12)[0]
    if chip_id != target.chip_id:
        raise ValueError(f"{path} was built for chip ID {chip_id}, expected {target.chip} ({target.chip_id})")


def esp_image(path, version, target):
    image = path.read_bytes()
    check_chip(path, image, target)
    # esp_app_desc_t follows the 24-byte image header and the 8-byte segment header.
    descriptor = image[32:80]
    if len(descriptor) != 48 or descriptor[:4] != struct.pack("<I", 0xABCD5432):
        raise ValueError(f"{path} has no ESP application descriptor")
    embedded = descriptor[16:48].split(b"\0", 1)[0]
    if embedded != version.encode("ascii"):
        raise ValueError(f"{path} has version {embedded!r}, expected {version}")
    return image


def package(target, build, version, *, panel=None):
    layout = partitions(target)
    app_environment = target.app if panel is None else target.panel_app
    output = target.output(panel is not None)
    app = esp_image(build / app_environment / "firmware.bin", version, target)
    recovery = esp_image(build / target.recovery / "firmware.bin", version, target)
    bootloader_path = build / target.recovery / "bootloader.bin"
    bootloader = bootloader_path.read_bytes()
    check_chip(bootloader_path, bootloader, target)
    table = (build / target.recovery / "partitions.bin").read_bytes()
    if table != (build / app_environment / "partitions.bin").read_bytes():
        raise RuntimeError(f"The two {target.chip} builds used different partition tables")
    regions = [
        (0x0000, 0x8000, bootloader),
        (0x8000, 0x1000, table),
        (*layout["otadata"], ota_selection(layout["otadata"][1])),
        (*layout["factory"], recovery),
        (*layout["companion"], app),
    ]
    merged = bytearray()
    for offset, capacity, data in regions:
        if len(merged) > offset or len(data) > capacity:
            raise RuntimeError(f"{target.chip} image does not fit the region at 0x{offset:x}")
        merged.extend(b"\xff" * (offset - len(merged)))
        merged.extend(data)
    if panel is not None and (panel not in app or panel not in merged):
        raise ValueError(f"The downloaded OpenOSC Panel bundle is missing from an {target.chip} image")
    output.mkdir(parents=True, exist_ok=True)
    ota = output / target.image()
    web_recovery = output / target.image("-Recovery")
    usb = output / target.image("-USB")
    ota.write_bytes(app)
    web_recovery.write_bytes(recovery)
    usb.write_bytes(merged)
    for path in (ota, web_recovery, usb):
        print(f"{path.relative_to(ROOT)} ({path.stat().st_size} bytes)")
    return usb, ota, web_recovery


def zip_file(archive, name, data):
    # Timestamp-independent ZIP entries so identical inputs have identical checksums.
    archive.writestr(ZipInfo(name), data, compress_type=ZIP_DEFLATED)


def build_stm32(version, staged):
    # Reuse objects between languages while keeping release builds out of the normal .pio/build.
    with TemporaryDirectory(prefix="stm32-release-", dir=ROOT / "build") as directory, \
         ZipFile(staged / f"OpenOSC-Localized-Firmware-v{version}.zip", "w") as translations:
        build = Path(directory)
        for locale in i18n.load():
            english_only = locale.code == "en"
            environments = [env for _, recovery, firmware in STM32_BUILDS
                            for env in ((recovery, firmware) if english_only else (firmware,))]
            command = ["pio", "run"] + [arg for env in environments for arg in ("-e", env)]
            environment = {**os.environ, "PLATFORMIO_BUILD_DIR": directory, "OPENOSC_RELEASE_LANGUAGE": locale.code}
            print(f"Building {locale.code if english_only else 'en+' + locale.code}", flush=True)
            subprocess.run(command, cwd=ROOT, env=environment, check=True)

            for board_id, recovery_env, firmware_env in STM32_BUILDS:
                board = board_config.load(board_id)
                firmware = build / firmware_env / package_image.image_name(board)
                data = firmware.read_bytes()
                _, resources = package_image.unbundle(data, board)
                if bool(resources) == english_only:
                    raise ValueError(f"Unexpected font resources for {board.name}/{locale.code}")
                if english_only:
                    recovery = build / recovery_env / bin_to_ztk.MODELS[str(board.model)].filename
                    copyfile(recovery, staged / f"{recovery.stem}-v{version}.ZTK")
                    (staged / f"{firmware.stem}-v{version}.OSC").write_bytes(data)
                else:
                    zip_file(translations, f"{firmware.stem}-v{version}-en-{locale.code}.OSC", data)


def esp_members(target, version, esp_images):
    usb, ota, recovery = esp_images
    prefix = f"{target.key}-addon"
    return (
        (usb, f"{prefix}-v{version}.bin"),
        (ota, f"{prefix}-app-v{version}.bin"),
        (recovery, f"{prefix}-recovery-v{version}.bin"),
    )


def stage_esp(version, esp_packages, staged):
    """Write one ZIP per Wireless Module target and return the names of its members."""
    members = set()
    for target, esp_images in esp_packages:
        target_members = esp_members(target, version, esp_images)
        with ZipFile(staged / target.archive(version), "w") as archive:
            for source, name in target_members:
                zip_file(archive, name, source.read_bytes())
        members.update(name for _, name in target_members)
    return members


def stage_release(version, esp_packages, release, *, esp_only=False):
    output = release / "assets"
    output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=".staging-", dir=release) as directory:
        staged = Path(directory)
        if not esp_only:
            build_stm32(version, staged)
        # Releases before the ZIP layout staged these same generated images individually.
        legacy = stage_esp(version, esp_packages, staged)

        files = sorted(staged.iterdir())
        kept = []
        if esp_only:
            # Keep the instrument files of an earlier full build in the same release.
            replaced = {path.name for path in files} | legacy
            kept = sorted(path for path in output.iterdir() if path.name not in replaced)
        else:
            unexpected = {path.name for path in output.iterdir()} - {path.name for path in files} - legacy
            if unexpected:
                raise ValueError(f"Unexpected files in {output}: {', '.join(sorted(unexpected))}. Use --release-dir for a separate build.")
        checksums = [f"{sha256(path.read_bytes()).hexdigest()}  {path.name}\n"
                     for path in sorted(files + kept, key=lambda path: path.name)]
        manifest = staged / "SHA256SUMS"
        manifest.write_text("".join(checksums), encoding="ascii")
        for path in files:
            destination = output / path.name
            path.replace(destination)
            print(destination)
        for name in legacy:
            (output / name).unlink(missing_ok=True)
        manifest.replace(release / "SHA256SUMS")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--esp32-only", action="store_true",
                        help="Build only the Wireless Module images. Add --release-dir to stage their ZIPs.")
    parser.add_argument("--esp32-target", choices=[target.key for target in ALL_ESP_TARGETS],
                        help="With --esp32-only, build only this Wireless Module target")
    parser.add_argument("--panel", action="store_true", help="Include the OpenOSC Panel bundle in the Wireless Module images")
    parser.add_argument("--panel-tag", help="Fetch a specific OpenOSC Panel release tag instead of latest")
    parser.add_argument("--release-dir", type=Path, help="Stage release assets here instead of build/releases/vX.Y.Z")
    options = parser.parse_args()
    version = (ROOT / "VERSION").read_text(encoding="ascii").strip()
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        parser.error("VERSION must have the form MAJOR.MINOR.PATCH")
    if options.panel_tag is not None:
        if not options.panel:
            parser.error("--panel-tag requires --panel")
        if not re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z.-]+)?", options.panel_tag):
            parser.error("--panel-tag must be a release tag such as v0.31.0")
    if options.esp32_target is not None and not options.esp32_only:
        parser.error("--esp32-target requires --esp32-only")
    targets = tuple(target for target in ALL_ESP_TARGETS if target.key == options.esp32_target) or ESP_TARGETS
    panel = None
    if options.panel:
        try:
            panel = download_panel(targets[0].output(panel=True), options.panel_tag)
        except (OSError, HTTPException, ValueError) as error:
            parser.error(f"Cannot prepare the OpenOSC Panel release bundle. {error}")
        for target in targets[1:]:
            stage_panel(target.output(panel=True), panel)
    environments = [environment for target in targets
                    for environment in (target.app if panel is None else target.panel_app, target.recovery)]
    for environment in environments:
        build = ESP_BUILD / environment
        description = build / "project_description.json"
        # PlatformIO reuses its CMake results when only the shared VERSION file changes.
        if description.is_file() and json.loads(description.read_text(encoding="utf-8")).get("project_version") != version:
            (build / "CMakeCache.txt").unlink(missing_ok=True)
    command = ["pio", "run", "-d", str(ESP)] + [arg for environment in environments for arg in ("-e", environment)]
    subprocess.run(command, cwd=ROOT, check=True)
    esp_packages = [(target, package(target, ESP_BUILD, version, panel=panel)) for target in targets]
    if options.esp32_only and options.release_dir is None:
        return
    release = options.release_dir or ROOT / "build/releases" / f"v{version}"
    stage_release(version, esp_packages, release.resolve(), esp_only=options.esp32_only)


if __name__ == "__main__":
    main()
