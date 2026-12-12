#!/usr/bin/env python3
"""scripts/build_fonts.py: a downloaded font or the Tabler icon font enters the cache only once it
matches its pinned SHA-256; a cached file is checked again on every run.

  python3 -m unittest discover -s scripts/tests
"""
import hashlib
import importlib.util
import io
from pathlib import Path
import sys
import tarfile
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import build_fonts  # noqa: E402

FONT = b"font bytes"
DIGEST = hashlib.sha256(FONT).hexdigest()


def served(data):
    response = mock.MagicMock()
    response.__enter__.return_value.read.return_value = data
    return mock.patch.object(build_fonts.urllib.request, "urlopen", return_value=response)


class Cache(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.path = self.folder / "sources/Face-Variable.ttf"

    def test_download_is_cached_when_it_matches(self):
        with served(FONT) as urlopen:
            build_fonts.download("https://fonts/face", self.path, DIGEST)
            build_fonts.download("https://fonts/face", self.path, DIGEST)  # from the cache
        self.assertEqual(urlopen.call_count, 1)
        self.assertEqual(self.path.read_bytes(), FONT)
        self.assertEqual(list(self.path.parent.iterdir()), [self.path])  # no partial file left

    def test_mismatched_download_is_not_cached(self):
        with served(b"tampered"), self.assertRaisesRegex(SystemExit, "Face-Variable.ttf: SHA-256"):
            build_fonts.download("https://fonts/face", self.path, DIGEST)
        self.assertFalse(self.path.exists())
        with served(FONT):
            build_fonts.download("https://fonts/face", self.path, DIGEST)  # the next run downloads again
        self.assertEqual(self.path.read_bytes(), FONT)

    def test_failed_write_leaves_no_partial_file(self):
        with served(FONT), mock.patch.object(Path, "replace", side_effect=OSError("disk full")), self.assertRaises(OSError):
            build_fonts.download("https://fonts/face", self.path, DIGEST)
        self.assertEqual(list(self.path.parent.iterdir()), [])

    def test_writers_use_their_own_staging_folders(self):
        partials = []
        replace = Path.replace

        def record(source, target):
            partials.append(source)
            self.assertTrue(source.parent.is_dir())
            return replace(source, target)

        with mock.patch.object(Path, "replace", autospec=True, side_effect=record):
            build_fonts.store(self.path, FONT, DIGEST)
            build_fonts.store(self.path, FONT, DIGEST)
        folders = {p.parent for p in partials}
        self.assertEqual(len(folders), 2)
        self.assertTrue(all(f.parent == self.path.parent and f.name.startswith(self.path.name + ".") for f in folders))
        self.assertEqual(list(self.path.parent.iterdir()), [self.path])  # staging folders removed

    def test_cached_file_is_checked(self):
        self.path.parent.mkdir(parents=True)
        self.path.write_bytes(b"tampered")
        with served(FONT) as urlopen, self.assertRaises(SystemExit):
            build_fonts.download("https://fonts/face", self.path, DIGEST)
        urlopen.assert_not_called()

    @unittest.skipUnless(importlib.util.find_spec("fontTools"), "fontTools is not installed")
    def test_icon_font_is_cached_when_it_matches(self):
        archive = io.BytesIO()
        with tarfile.open(fileobj=archive, mode="w:gz") as tar:
            info = tarfile.TarInfo("package/dist/fonts/tabler-icons.ttf")
            info.size = len(FONT)
            tar.addfile(info, io.BytesIO(FONT))
        icons = self.folder / "sources/tabler-icons.ttf"
        with mock.patch.object(build_fonts, "CACHE", self.folder):
            for digest in ("0" * 64, DIGEST):
                with self.subTest(digest), served(archive.getvalue()):
                    if digest == DIGEST:
                        self.assertEqual(build_fonts.prepare({"fonts": [], "icons": {"tarball": "t", "sha256": digest}}), icons)
                        self.assertEqual(icons.read_bytes(), FONT)
                    else:
                        with self.assertRaisesRegex(SystemExit, "tabler-icons.ttf: SHA-256"):
                            build_fonts.prepare({"fonts": [], "icons": {"tarball": "t", "sha256": digest}})
                        self.assertFalse(icons.exists())


if __name__ == "__main__":
    unittest.main()
