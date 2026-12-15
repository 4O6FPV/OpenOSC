import gzip
from hashlib import sha256
from io import BytesIO
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from urllib.error import HTTPError, URLError
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import build_firmware as fw


class PanelBundle(unittest.TestCase):
    panel = gzip.compress(b"<!doctype html><html><title>OpenOSC Panel</title></html>")

    def test_downloads_latest_or_tag_without_recompressing(self):
        with TemporaryDirectory() as directory:
            output = Path(directory)
            asset = output / fw.PANEL_ASSET
            previous = None
            for tag, route in ((None, "latest/download"), ("v0.31.0", "download/v0.31.0")):
                with self.subTest(tag=tag), patch.object(fw, "urlopen", return_value=BytesIO(self.panel)) as fetch:
                    self.assertEqual(fw.download_panel(output, tag), self.panel)
                    fetch.assert_called_once_with(f"{fw.PANEL_RELEASES}/{route}/{fw.PANEL_ASSET}", timeout=30)
                    self.assertEqual(asset.read_bytes(), self.panel)
                    current = asset.stat()
                    if previous is not None:
                        self.assertEqual((current.st_ino, current.st_mtime_ns), (previous.st_ino, previous.st_mtime_ns))
                    previous = current

    def test_panel_limit_is_256_kib_inclusive(self):
        # Gzip permits zero padding, so both inputs are valid bundles.
        panel = self.panel.ljust(256 * 1024, b"\0")
        with TemporaryDirectory() as directory:
            output = Path(directory)
            with patch.object(fw, "urlopen", return_value=BytesIO(panel)):
                self.assertEqual(fw.download_panel(output), panel)
            with patch.object(fw, "urlopen", return_value=BytesIO(panel + b"\0")):
                with self.assertRaisesRegex(ValueError, "exceeds 262,144 bytes"):
                    fw.download_panel(output)
            self.assertEqual((output / fw.PANEL_ASSET).read_bytes(), panel)

    def test_failed_download_cannot_reuse_or_replace_a_previous_bundle(self):
        malformed = (b"<html>Not a gzip response</html>", gzip.compress(b"not HTML"), self.panel[:-3])
        with TemporaryDirectory() as directory:
            output = Path(directory)
            asset = output / fw.PANEL_ASSET
            asset.write_bytes(self.panel)
            for data in malformed:
                with patch.object(fw, "urlopen", return_value=BytesIO(data)), self.assertRaises(ValueError):
                    fw.download_panel(output)
                self.assertEqual(asset.read_bytes(), self.panel)
            with patch.object(fw, "urlopen", side_effect=URLError("unreachable")), self.assertRaises(URLError):
                fw.download_panel(output)
            self.assertEqual(asset.read_bytes(), self.panel)
            missing = HTTPError(fw.PANEL_RELEASES, 404, "Not Found", {}, None)
            with patch.object(fw, "urlopen", side_effect=missing), self.assertRaisesRegex(ValueError, "starting with v0.31.0"):
                fw.download_panel(output, "v0.30.0")
            self.assertEqual(asset.read_bytes(), self.panel)

    def test_packaging_checks_that_the_current_bundle_was_linked(self):
        for target in fw.ESP_TARGETS:
            with self.subTest(target=target.chip), TemporaryDirectory() as directory, \
                 patch.object(fw, "ROOT", Path(directory)):
                build = Path(directory) / "pio"
                write_builds(build, target, target.panel_app)
                with patch.object(fw, "esp_image", side_effect=(b"stale build", b"recovery")):
                    with self.assertRaisesRegex(ValueError, "downloaded OpenOSC Panel bundle is missing"):
                        fw.package(target, build, "0.23.4", panel=self.panel)
                self.assertFalse(target.output(panel=True).exists())
                with patch.object(fw, "esp_image", side_effect=(b"application" + self.panel, b"recovery")):
                    usb, ota, recovery = fw.package(target, build, "0.23.4", panel=self.panel)
                self.assertEqual(usb.parent, Path(directory) / "build" / target.key / "panel")
                self.assertIn(self.panel, usb.read_bytes())
                self.assertIn(self.panel, ota.read_bytes())
                self.assertNotIn(self.panel, recovery.read_bytes())


def image_header(chip_id):
    # esp_image_header_t with the chip ID at byte 12.
    return b"\xe9" + bytes(11) + struct.pack("<H", chip_id) + bytes(10)


def application(chip_id, version):
    descriptor = struct.pack("<I", 0xABCD5432) + bytes(12) + version.encode("ascii").ljust(32, b"\0")
    return image_header(chip_id) + bytes(8) + descriptor + b"code"


def write_builds(build, target, app_environment, version="0.23.4", chip_id=None):
    chip_id = target.chip_id if chip_id is None else chip_id
    for environment in (app_environment, target.recovery):
        path = build / environment
        path.mkdir(parents=True)
        (path / "partitions.bin").write_bytes(b"partition table")
        (path / "firmware.bin").write_bytes(application(chip_id, version) + environment.encode("ascii"))
    (build / target.recovery / "bootloader.bin").write_bytes(image_header(chip_id) + b"bootloader")


class WirelessModuleTargets(unittest.TestCase):
    def test_release_names_keep_the_esp32_c3_layout(self):
        self.assertEqual([target.key for target in fw.ESP_TARGETS], ["esp32c3", "esp32s3"])
        expected = {
            "esp32c3": ("OpenOSC-ESP32-C3-v1.2.3.zip", "OpenOSC-Companion-ESP32-C3-USB.bin",
                        "esp32c3-supermini", "esp32c3-supermini-panel", "esp32c3-recovery"),
            "esp32s3": ("OpenOSC-ESP32-S3-v1.2.3.zip", "OpenOSC-Companion-ESP32-S3-USB.bin",
                        "esp32s3-supermini", "esp32s3-supermini-panel", "esp32s3-recovery"),
        }
        for target in fw.ESP_TARGETS:
            with self.subTest(target=target.chip):
                self.assertEqual((target.archive("1.2.3"), target.image("-USB"), target.app, target.panel_app,
                                  target.recovery), expected[target.key])
                self.assertEqual(target.output(), fw.ROOT / "build" / target.key)
                names = [name for _, name in fw.esp_members(target, "1.2.3", ("usb", "app", "recovery"))]
                self.assertEqual(names, [f"{target.key}-addon-v1.2.3.bin", f"{target.key}-addon-app-v1.2.3.bin",
                                         f"{target.key}-addon-recovery-v1.2.3.bin"])

    def test_platformio_defines_each_environment(self):
        config = (fw.ESP / "platformio.ini").read_text(encoding="ascii")
        for target in fw.ESP_TARGETS:
            for environment in (target.app, target.panel_app, target.recovery):
                self.assertIn(f"[env:{environment}]", config)
            self.assertIn(f"custom_panel_bundle = ../../build/{target.key}/panel/{fw.PANEL_ASSET}", config)

    def test_packaging_rejects_images_for_the_other_target(self):
        c3, s3 = fw.ESP_TARGETS
        for target, other in ((c3, s3), (s3, c3)):
            with self.subTest(target=target.chip), TemporaryDirectory() as directory, \
                 patch.object(fw, "ROOT", Path(directory)):
                build = Path(directory) / "pio"
                write_builds(build, target, target.app, chip_id=other.chip_id)
                with self.assertRaisesRegex(ValueError, f"expected {target.chip}"):
                    fw.package(target, build, "0.23.4")
                self.assertFalse(target.output().exists())

    def test_packaging_merges_each_target_at_its_partitions(self):
        layout = fw.partitions()
        for target in fw.ESP_TARGETS:
            with self.subTest(target=target.chip), TemporaryDirectory() as directory, \
                 patch.object(fw, "ROOT", Path(directory)):
                build = Path(directory) / "pio"
                write_builds(build, target, target.app)
                usb, ota, recovery = fw.package(target, build, "0.23.4")
                self.assertEqual([path.name for path in (usb, ota, recovery)],
                                 [target.image("-USB"), target.image(), target.image("-Recovery")])
                merged = usb.read_bytes()
                bootloader = (build / target.recovery / "bootloader.bin").read_bytes()
                self.assertEqual(merged[:len(bootloader)], bootloader)
                for name, image in (("factory", recovery), ("companion", ota)):
                    offset = layout[name][0]
                    self.assertEqual(merged[offset:offset + image.stat().st_size], image.read_bytes())
                with self.assertRaisesRegex(ValueError, "has version"):
                    fw.package(target, build, "0.23.5")


class ReleaseStaging(unittest.TestCase):
    version = "0.23.4"

    def esp_packages(self, root):
        packages = []
        for target in fw.ESP_TARGETS:
            images = []
            for suffix in ("-USB", "", "-Recovery"):
                path = root / target.key / target.image(suffix)
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(f"{target.key}{suffix}".encode("ascii"))
                images.append(path)
            packages.append((target, tuple(images)))
        return packages

    @staticmethod
    def manifest(release):
        lines = (release / "SHA256SUMS").read_text(encoding="ascii").splitlines()
        return dict(reversed(line.split("  ", 1)) for line in lines)

    def check_archives(self, assets):
        for target in fw.ESP_TARGETS:
            with ZipFile(assets / target.archive(self.version)) as archive:
                members = {name: archive.read(name) for name in archive.namelist()}
            self.assertEqual(members, {
                f"{target.key}-addon-v{self.version}.bin": f"{target.key}-USB".encode("ascii"),
                f"{target.key}-addon-app-v{self.version}.bin": target.key.encode("ascii"),
                f"{target.key}-addon-recovery-v{self.version}.bin": f"{target.key}-Recovery".encode("ascii"),
            })

    def test_full_release_stages_both_wireless_module_archives(self):
        def instrument(version, staged):
            (staged / f"OpenOSC-Firmware-ZT703S-v{version}.OSC").write_bytes(b"firmware")

        with TemporaryDirectory() as directory, patch.object(fw, "build_stm32", side_effect=instrument):
            root = Path(directory)
            release = root / "release"
            legacy = release / "assets" / f"esp32c3-addon-v{self.version}.bin"
            legacy.parent.mkdir(parents=True)
            legacy.write_bytes(b"old")
            fw.stage_release(self.version, self.esp_packages(root), release)
            assets = release / "assets"
            names = sorted(path.name for path in assets.iterdir())
            self.assertEqual(names, [f"OpenOSC-ESP32-C3-v{self.version}.zip", f"OpenOSC-ESP32-S3-v{self.version}.zip",
                                     f"OpenOSC-Firmware-ZT703S-v{self.version}.OSC"])
            self.assertEqual(list(self.manifest(release)), names)
            for name, digest in self.manifest(release).items():
                self.assertEqual(digest, sha256((assets / name).read_bytes()).hexdigest())
            self.check_archives(assets)
            (assets / "notes.txt").write_text("stray")
            with self.assertRaisesRegex(ValueError, "Unexpected files"):
                fw.stage_release(self.version, self.esp_packages(root), release)

    def test_wireless_module_only_release_keeps_the_instrument_files(self):
        with TemporaryDirectory() as directory, patch.object(fw, "build_stm32") as instrument:
            root = Path(directory)
            release = root / "release"
            assets = release / "assets"
            assets.mkdir(parents=True)
            firmware = assets / f"OpenOSC-Firmware-ZT703S-v{self.version}.OSC"
            firmware.write_bytes(b"firmware")
            (assets / f"OpenOSC-ESP32-C3-v{self.version}.zip").write_bytes(b"previous archive")
            fw.stage_release(self.version, self.esp_packages(root), release, esp_only=True)
            instrument.assert_not_called()
            self.assertEqual(firmware.read_bytes(), b"firmware")
            manifest = self.manifest(release)
            self.assertEqual(list(manifest), sorted(path.name for path in assets.iterdir()))
            self.assertEqual(set(manifest), {firmware.name, f"OpenOSC-ESP32-C3-v{self.version}.zip",
                                             f"OpenOSC-ESP32-S3-v{self.version}.zip"})
            for name, digest in manifest.items():
                self.assertEqual(digest, sha256((assets / name).read_bytes()).hexdigest())
            self.check_archives(assets)


if __name__ == "__main__":
    unittest.main()
