"""Merge main into a clean contribution branch and leave conflicts for review."""

import argparse
from pathlib import Path
import subprocess
import sys


def git(*args, capture=False, check=True):
    return subprocess.run(
        ["git", *args], check=check, stdout=subprocess.PIPE if capture else None
    )


def read_git(*args):
    return git(*args, capture=True).stdout.decode("utf-8", errors="surrogateescape").rstrip("\r\n")


def merge_main(remote):
    branch = git("symbolic-ref", "--quiet", "HEAD", capture=True, check=False)
    if branch.returncode or branch.stdout.rstrip() == b"refs/heads/main":
        raise ValueError("Switch to your contribution branch before merging main.")

    git_dir = Path(read_git("rev-parse", "--absolute-git-dir"))
    in_progress = ("MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply", "sequencer")
    if any((git_dir / entry).exists() for entry in in_progress):
        raise ValueError("Finish or abort the current Git operation first.")
    if read_git("status", "--porcelain=v1", "--untracked-files=normal"):
        raise ValueError("Commit or safely set aside local changes before merging main.")
    if remote not in read_git("remote").splitlines():
        raise ValueError(f"Unknown remote {remote!r}. Select the remote that hosts Project J's main.")

    tracking_ref = f"refs/remotes/{remote}/main"
    git("check-ref-format", tracking_ref)
    git("fetch", "--no-tags", "--", remote, f"refs/heads/main:{tracking_ref}")
    main_commit = read_git("rev-parse", "--verify", f"{tracking_ref}^{{commit}}")
    print(f"Using {remote}/main at {main_commit}", flush=True)

    ancestor = git("merge-base", "--is-ancestor", "HEAD", main_commit, check=False)
    if ancestor.returncode == 0:
        git("merge", "--ff-only", "--no-autostash", main_commit)
        return 0
    if ancestor.returncode != 1:
        ancestor.check_returncode()

    result = git(
        "-c", "rerere.enabled=false", "-c", "merge.default=text", "merge", "-s", "ort",
        "--no-ff", "--no-commit", "--no-autostash", main_commit, check=False,
    )
    if (git_dir / "MERGE_HEAD").exists():
        if result.returncode:
            print("Inspect the conflicts with git status and use incoming main (MERGE_HEAD) as the resolution baseline.", file=sys.stderr)
        else:
            print("Review the pending merge before committing. Compare with git diff --cached MERGE_HEAD.")
    return result.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--remote", default="origin", help="Remote hosting the target main branch (default: origin).")
    args = parser.parse_args()
    try:
        return merge_main(args.remote)
    except ValueError as error:
        print(error, file=sys.stderr)
        return 1
    except subprocess.CalledProcessError as error:
        return error.returncode
    except OSError as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
