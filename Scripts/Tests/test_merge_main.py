"""Git integration tests for resolving overlaps on a contribution branch."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


PROJECT = Path(__file__).resolve().parents[2]
SCRIPT = PROJECT / "Scripts/Maintenance/Merge-Main.py"
CONFIG = os.environ | {"GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_NOSYSTEM": "1"}


def git(folder, *args, check=True):
    return subprocess.run(["git", *args], cwd=folder, env=CONFIG, capture_output=True, check=check)


def write_text(folder, path, content):
    (folder / path).write_text(content, encoding="utf-8", newline="\n")


def write_asset(folder, oid, size):
    write_text(folder, "Test.uasset", f"version https://git-lfs.github.com/spec/v1\noid sha256:{oid * 64}\nsize {size}\n")


def commit(folder, message):
    git(folder, "add", "--all")
    git(folder, "commit", "-m", message)
    return git(folder, "rev-parse", "HEAD").stdout.strip()


class MergeMainTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="ProjectJ-MergeMain-")
        self.addCleanup(temporary.cleanup)
        root = Path(temporary.name).resolve()
        self.assertEqual(Path(tempfile.gettempdir()).resolve(), root.parent)
        self.upstream = root / "upstream"
        self.topic = root / "working"
        self.upstream.mkdir()
        git(self.upstream, "init", "-b", "main")
        self.configure(self.upstream)
        (self.upstream / ".gitattributes").write_bytes((PROJECT / ".gitattributes").read_bytes())
        self.lines = "mode=base\n" + "\n".join(f"setting_{i}=0" for i in range(12)) + "\nflag=base\n"
        write_text(self.upstream, "settings.txt", self.lines)
        write_asset(self.upstream, "a", 100)
        commit(self.upstream, "base")
        git(root, "clone", str(self.upstream), str(self.topic))
        self.configure(self.topic)

    def configure(self, folder):
        git(folder, "config", "user.name", "Project J Test")
        git(folder, "config", "user.email", "merge-main@example.invalid")
        git(folder, "config", "core.autocrlf", "false")

    def invoke(self, *args):
        return subprocess.run([sys.executable, str(SCRIPT), *args], cwd=self.topic, env=CONFIG, capture_output=True)

    def test_text_and_binary_conflicts_stay_visible_before_main_resolution(self):
        git(self.topic, "switch", "-c", "feature")
        write_text(self.topic, "settings.txt", self.lines.replace("mode=base", "mode=feature").replace("flag=base", "flag=feature"))
        write_text(self.topic, "feature.txt", "feature only\n")
        write_asset(self.topic, "b", 200)
        feature = commit(self.topic, "feature")
        write_text(self.upstream, "settings.txt", self.lines.replace("mode=base", "mode=main"))
        write_asset(self.upstream, "c", 100)
        main = commit(self.upstream, "main edits")

        result = self.invoke()

        self.assertEqual(1, result.returncode, result.stderr)
        self.assertIn(b"CONFLICT (content)", result.stdout)
        self.assertEqual(feature, git(self.topic, "rev-parse", "HEAD").stdout.strip())
        self.assertEqual(main, git(self.topic, "rev-parse", "MERGE_HEAD").stdout.strip())
        unresolved = git(self.topic, "diff", "--name-only", "--diff-filter=U").stdout.splitlines()
        self.assertEqual({b"Test.uasset", b"settings.txt"}, set(unresolved))
        pending = (self.topic / "settings.txt").read_text(encoding="utf-8")
        self.assertIn("<" * 7, pending)
        self.assertIn("mode=feature", pending)
        self.assertIn("mode=main", pending)
        self.assertIn("flag=feature", pending)

        write_text(self.topic, "settings.txt", self.lines.replace("mode=base", "mode=main").replace("flag=base", "flag=feature"))
        git(self.topic, "add", "--", "settings.txt")
        git(self.topic, "--literal-pathspecs", "restore", "--source=MERGE_HEAD", "--staged", "--worktree", "--", "Test.uasset")

        self.assertEqual(b"", git(self.topic, "ls-files", "-u").stdout)
        self.assertEqual(self.lines.replace("mode=base", "mode=main").replace("flag=base", "flag=feature"),
                         (self.topic / "settings.txt").read_text(encoding="utf-8"))
        self.assertEqual("feature only\n", (self.topic / "feature.txt").read_text(encoding="utf-8"))
        self.assertEqual(git(self.upstream, "show", "HEAD:Test.uasset").stdout,
                         git(self.topic, "show", ":Test.uasset").stdout)

    def test_modify_delete_conflict_stays_pending(self):
        git(self.topic, "switch", "-c", "feature")
        write_text(self.topic, "settings.txt", "feature edit\n")
        commit(self.topic, "edit settings")
        git(self.upstream, "rm", "settings.txt")
        main = commit(self.upstream, "remove settings")

        result = self.invoke()

        self.assertEqual(1, result.returncode, result.stderr)
        self.assertEqual(main, git(self.topic, "rev-parse", "MERGE_HEAD").stdout.strip())
        self.assertEqual(b"settings.txt", git(self.topic, "diff", "--name-only", "--diff-filter=U").stdout.strip())
        self.assertIn(b"current Git operation", self.invoke().stderr)
        git(self.topic, "--literal-pathspecs", "rm", "--", "settings.txt")
        self.assertFalse((self.topic / "settings.txt").exists())
        self.assertEqual(b"", git(self.topic, "ls-files", "-u").stdout)

    def test_refuses_main_and_dirty_checkout(self):
        git(self.topic, "tag", "main")
        self.assertIn(b"contribution branch", self.invoke().stderr)
        git(self.topic, "switch", "-c", "feature")
        write_text(self.topic, "unsaved.txt", "local work\n")
        result = self.invoke()
        self.assertNotEqual(0, result.returncode)
        self.assertIn(b"local changes", result.stderr)
        self.assertEqual("local work\n", (self.topic / "unsaved.txt").read_text(encoding="utf-8"))

    def test_uses_selected_remote_and_fast_forwards_without_merge_commit(self):
        git(self.topic, "switch", "-c", "feature")
        git(self.topic, "remote", "rename", "origin", "upstream")
        write_text(self.upstream, "settings.txt", "new main\n")
        main = commit(self.upstream, "advance main")

        result = self.invoke("--remote", "upstream")

        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(main, git(self.topic, "rev-parse", "HEAD").stdout.strip())
        self.assertNotEqual(0, git(self.topic, "rev-parse", "--verify", "MERGE_HEAD", check=False).returncode)

    def test_disjoint_changes_stay_pending_for_review_without_conflict(self):
        git(self.topic, "switch", "-c", "feature")
        write_text(self.topic, "feature.txt", "new feature\n")
        feature = commit(self.topic, "add feature")
        write_text(self.upstream, "settings.txt", "new main\n")
        main = commit(self.upstream, "advance main")

        result = self.invoke()

        self.assertEqual(0, result.returncode, result.stderr)
        self.assertEqual(feature, git(self.topic, "rev-parse", "HEAD").stdout.strip())
        self.assertEqual(main, git(self.topic, "rev-parse", "MERGE_HEAD").stdout.strip())
        self.assertEqual(b"", git(self.topic, "ls-files", "-u").stdout)


if __name__ == "__main__":
    unittest.main()
