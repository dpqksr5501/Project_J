"""Regression coverage for invalid assets in a resolved Git merge."""

import os
from hashlib import sha256
from io import BytesIO
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import wave
from zipfile import ZipFile
import zlib


SCRIPT = Path(__file__).resolve().parents[1] / "Validation/Validate-LfsAssets.py"
CONFIG = os.environ | {"GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_NOSYSTEM": "1"}


def pointer(size):
    return f"version https://git-lfs.github.com/spec/v1\noid sha256:{'a' * 64}\nsize {size}\n".encode("ascii")


class ValidateLfsAssetsTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="ProjectJ-LfsAssets-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.assertEqual(Path(tempfile.gettempdir()).resolve(), self.root.parent)
        self.git("init", "-b", "main")
        self.git("config", "user.name", "Project J Test")
        self.git("config", "user.email", "lfs-assets@example.invalid")
        self.git("config", "core.autocrlf", "false")
        self.write(".gitattributes", b"*.umap filter=lfs -text\n*.uasset filter=lfs -text\n*.png filter=lfs -text\n")
        self.write("Legacy.umap", b"")
        self.write("Removed.umap", pointer(500))
        self.base = self.commit().decode("ascii")

    def git(self, *args, data=None):
        return subprocess.check_output(["git", *args], cwd=self.root, env=CONFIG, input=data)

    def write(self, path, content):
        (self.root / path).write_bytes(content)

    def commit(self):
        self.git("add", "--all")
        self.git("commit", "-m", "fixture")
        return self.git("rev-parse", "HEAD").strip()

    def invoke(self, *args):
        return subprocess.run([sys.executable, str(SCRIPT), *args], cwd=self.root, env=CONFIG, capture_output=True)

    def stage_payload(self, path, payload):
        document = pointer(len(payload)).replace(b"a" * 64, sha256(payload).hexdigest().encode("ascii"))
        oid = self.git("hash-object", "-w", "--stdin", data=document).strip().decode("ascii")
        self.git("update-index", "--add", "--cacheinfo", f"100644,{oid},{path}")
        self.write(path, payload)

    def cache_payload(self, payload):
        media = next(line[len(b"LocalMediaDir="):] for line in self.git("lfs", "env").splitlines()
                     if line.startswith(b"LocalMediaDir="))
        oid = sha256(payload).hexdigest()
        file = Path(os.fsdecode(media)) / oid[:2] / oid[2:4] / oid
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(payload)

    def test_checks_changed_pointers_without_requiring_lfs_downloads(self):
        self.write("World Map.umap", pointer(300))
        self.write("Preview.png", pointer(25))
        self.git("rm", "--", "Removed.umap")
        self.commit()
        result = self.invoke("--base", self.base)
        self.assertEqual(0, result.returncode, result.stderr)
        self.assertIn(b"Checked 2 changed LFS assets", result.stdout)

    def test_rejects_empty_blobs_zero_sizes_and_invalid_pointers(self):
        self.write("Empty.umap", b"")
        self.write("Zero.uasset", pointer(0))
        self.write("EmptyHash.umap", pointer(20).replace(b"a" * 64, b"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"))
        self.write("Broken.png", pointer(300).replace(b"sha256:", b"invalid:"))
        self.write("Embedded.uasset", b"\0" * 2000)
        self.commit()
        result = self.invoke("--base", self.base)
        self.assertEqual(1, result.returncode)
        self.assertIn(b"'Empty.umap': 0-byte Git blob", result.stderr)
        self.assertIn(b"'Zero.uasset': pointer refers to a 0-byte payload", result.stderr)
        self.assertIn(b"'EmptyHash.umap': pointer refers to a 0-byte payload", result.stderr)
        self.assertIn(b"'Broken.png': malformed Git LFS pointer", result.stderr)
        self.assertIn(b"'Embedded.uasset': expected a regular file stored as a Git LFS pointer", result.stderr)

    def test_checks_renamed_asset_at_the_new_path(self):
        self.git("mv", "--", "Legacy.umap", "NewName.umap")
        self.commit()
        result = self.invoke("--base", self.base)
        self.assertEqual(1, result.returncode)
        self.assertIn(b"'NewName.umap': 0-byte Git blob", result.stderr)

    def test_rejects_packages_that_lose_lfs_tracking(self):
        self.write(".gitattributes", b"*.umap -filter -text\n")
        self.write("UntrackedPackage.umap", pointer(100))
        self.commit()
        result = self.invoke("--base", self.base)
        self.assertEqual(1, result.returncode)
        self.assertIn(b"'UntrackedPackage.umap': Unreal package is missing the filter=lfs attribute", result.stderr)

    def test_attribute_only_change_cannot_untrack_an_unchanged_lfs_asset(self):
        self.write("Preview.png", pointer(25))
        base = self.commit().decode("ascii")
        self.write(".gitattributes", b"*.umap filter=lfs -text\n*.uasset filter=lfs -text\n")
        self.commit()
        result = self.invoke("--base", base)
        self.assertEqual(1, result.returncode)
        self.assertIn(b"'Preview.png': attribute change removes filter=lfs", result.stderr)

    def test_deleting_an_asset_alongside_its_lfs_rule_is_allowed(self):
        self.write("Preview.png", pointer(25))
        base = self.commit().decode("ascii")
        self.git("rm", "--", "Preview.png")
        self.write(".gitattributes", b"*.umap filter=lfs -text\n*.uasset filter=lfs -text\n")
        self.commit()
        result = self.invoke("--base", base)
        self.assertEqual(0, result.returncode, result.stderr)

    def test_checks_staged_pointer_against_actual_working_asset_size(self):
        valid = b"\xc1\x83\x2a\x9e" + b"sample\0" * 8 + b"\xc1\x83\x2a\x9e"
        path = "Staged.umap"
        document = pointer(len(valid))
        oid = self.git("hash-object", "-w", "--stdin", data=document).strip().decode("ascii")
        self.git("update-index", "--add", "--cacheinfo", f"100644,{oid},{path}")
        self.write(path, valid)
        result = self.invoke("--staged")
        self.assertEqual(0, result.returncode, result.stderr)
        for content, error in ((document, b"still an LFS pointer"), (b"different", b"staged pointer expects"), (b"", b"not a non-empty file")):
            with self.subTest(error=error):
                self.write(path, content)
                result = self.invoke("--staged")
                self.assertEqual(1, result.returncode)
                self.assertIn(error, result.stderr)

    def test_new_lfs_pointer_does_not_hide_truncated_unreal_package(self):
        tag = b"\xc1\x83\x2a\x9e"
        trailer = struct.pack("<QIIQI", 0xD1C43B2E80A5F697, 1, 28, 0, 0)
        footer = struct.pack("<QQI", 0x29BFCA045138DE76, 48, 0x9E2A83C1)
        source = tag + b"U" * 10000 + trailer + footer
        path = "Level.umap"
        self.stage_payload(path, source)
        self.assertEqual(0, self.invoke("--staged").returncode)
        self.cache_payload(source)
        self.git("commit", "-m", "complete map")

        self.stage_payload(path, source[:4096])
        broken = self.invoke("--staged")
        self.assertEqual(1, broken.returncode)
        self.assertIn(b"Unreal end-of-package tag is missing", broken.stderr)
        bad_footer = struct.pack("<QQI", 0x29BFCA045138DE76, len(source) * 2, 0x9E2A83C1)
        self.stage_payload(path, source[:-20] + bad_footer)
        bad_trailer = self.invoke("--staged")
        self.assertEqual(1, bad_trailer.returncode)
        self.assertIn(b"Unreal package trailer extends outside the file", bad_trailer.stderr)
        self.stage_payload(path, tag + b"V" * 3000 + trailer + footer)
        resized = self.invoke("--staged")
        self.assertEqual(0, resized.returncode, resized.stderr)
        self.assertNotIn(b"possible truncation", resized.stderr)

    def test_opaque_binary_truncation_is_visible_without_rejecting_intentional_edits(self):
        previous = b"raw bulk contents\0" * 500
        attrs = (self.root / ".gitattributes").read_bytes()
        self.write(".gitattributes", attrs + b"*.ubulk filter=lfs -text\n")
        self.git("add", ".gitattributes")
        self.stage_payload("Level.ubulk", previous)
        self.cache_payload(previous)
        self.git("commit", "-m", "complete bulk data")

        self.stage_payload("Level.ubulk", previous[:2000])
        truncated = self.invoke("--staged")
        self.assertEqual(0, truncated.returncode, truncated.stderr)
        self.assertIn(b"warning: 'Level.ubulk': shorter payload exactly matches", truncated.stderr)
        self.stage_payload("Level.ubulk", b"different, shorter payload")
        resized = self.invoke("--staged")
        self.assertEqual(0, resized.returncode, resized.stderr)
        self.assertEqual(b"", resized.stderr)

    def test_truncated_png_wav_and_zip_are_rejected_after_restaging(self):
        def chunk(name, payload):
            return struct.pack(">I", len(payload)) + name + payload + struct.pack(">I", zlib.crc32(name + payload))

        png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 0, 0, 0, 0))
               + chunk(b"IDAT", zlib.compress(b"\0\xff")) + chunk(b"IEND", b""))
        audio = BytesIO()
        with wave.open(audio, "wb") as wav:
            wav.setparams((1, 1, 44100, 100, "NONE", "not compressed"))
            wav.writeframes(b"\x80" * 100)
        compressed = BytesIO()
        with ZipFile(compressed, "w") as archive:
            archive.writestr("payload.bin", b"asset data")
            archive.comment = b"optional ZIP comment"

        attrs = (self.root / ".gitattributes").read_bytes()
        self.write(".gitattributes", attrs + b"*.wav filter=lfs -text\n*.zip filter=lfs -text\n")
        self.git("add", ".gitattributes")
        assets = {"Image.png": png, "Sound.wav": audio.getvalue(), "Archive.zip": compressed.getvalue()}
        for path, payload in assets.items():
            self.stage_payload(path, payload)
        valid = self.invoke("--staged")
        self.assertEqual(0, valid.returncode, valid.stderr)

        for path, payload in assets.items():
            self.stage_payload(path, payload[:-8])
        broken = self.invoke("--staged")
        self.assertEqual(1, broken.returncode)
        for path in assets:
            self.assertIn(path.encode("ascii"), broken.stderr)

    def test_staged_check_refuses_any_unresolved_merge(self):
        first = self.git("hash-object", "-w", "--stdin", data=b"current").strip()
        second = self.git("hash-object", "-w", "--stdin", data=b"incoming").strip()
        self.git("update-index", "--index-info", data=b"100644 " + first + b" 2\tConflict.txt\n100644 " + second + b" 3\tConflict.txt\n")
        result = self.invoke("--staged")
        self.assertEqual(1, result.returncode)
        self.assertIn(b"Unresolved merge conflicts remain", result.stderr)


if __name__ == "__main__":
    unittest.main()
