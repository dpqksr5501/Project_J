"""Regression coverage for invalid assets in a resolved Git merge."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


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

    def test_checks_staged_pointer_against_actual_working_asset_size(self):
        valid = b"tiny\0test\0asset"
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

    def test_staged_check_refuses_any_unresolved_merge(self):
        first = self.git("hash-object", "-w", "--stdin", data=b"current").strip()
        second = self.git("hash-object", "-w", "--stdin", data=b"incoming").strip()
        self.git("update-index", "--index-info", data=b"100644 " + first + b" 2\tConflict.txt\n100644 " + second + b" 3\tConflict.txt\n")
        result = self.invoke("--staged")
        self.assertEqual(1, result.returncode)
        self.assertIn(b"Unresolved merge conflicts remain", result.stderr)


if __name__ == "__main__":
    unittest.main()
