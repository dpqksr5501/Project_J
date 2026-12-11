"""Check changed LFS pointers, and staged assets' working files when requested."""

import argparse
from io import BytesIO
import os
from pathlib import Path
import re
import stat
import subprocess
import sys


PACKAGE_SUFFIXES = (b".uasset", b".umap", b".uexp", b".ubulk", b".uptnl")
VERSION = b"version https://git-lfs.github.com/spec/v1\n"
IDENTITY = re.compile(rb"oid sha256:([0-9a-f]{64})\nsize (0|[1-9][0-9]{0,18})\n\Z")
EMPTY_OID = b"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
MAX_POINTER_BYTES = 1024  # Git LFS v1 pointers are smaller than this.


def git(*args, data=None):
    return subprocess.check_output(["git", "--no-optional-locks", "-c", "core.fsmonitor=false", *args], input=data)


def changed_entries(base, staged):
    base = git("rev-parse", "--verify", "--end-of-options", f"{base}^{{commit}}").strip().decode("ascii")
    target = ("--cached", base) if staged else (base, "HEAD")
    entries = git("diff", "--raw", "-z", "--no-abbrev", "--no-renames", "--no-relative", "--no-ext-diff",
                  "--diff-filter=AMT", *target, "--").split(b"\0")
    result = {}
    for header, path in zip(entries[::2], entries[1::2]):
        _, mode, _, oid, _ = header.split()
        result[path] = (mode, oid)
    return result


def lfs_paths(entries, staged):
    attribute_source = "--cached" if staged else "--source=HEAD"
    names = b"\0".join(entries) + b"\0"
    result = git("check-attr", attribute_source, "-z", "--stdin", "filter", data=names).split(b"\0")
    return {path: value for path, _, value in zip(result[::3], result[1::3], result[2::3])
            if value == b"lfs" or path.lower().endswith(PACKAGE_SUFFIXES)}


def small_blobs(oids):
    queries = b"\n".join(sorted(oids)) + b"\n"
    blob_sizes = {}
    for line in git("cat-file", "--batch-check", data=queries).splitlines():
        oid, kind, *number = line.split()
        if kind == b"blob" and int(number[0]) < MAX_POINTER_BYTES:
            blob_sizes[oid] = int(number[0])
    if not blob_sizes:
        return {}
    stream = BytesIO(git("cat-file", "--batch", data=b"\n".join(blob_sizes) + b"\n"))
    blobs = {}
    for oid, size in blob_sizes.items():
        if stream.readline().split() != [oid, b"blob", str(size).encode("ascii")]:
            raise ValueError("Unexpected Git blob response.")
        blobs[oid] = stream.read(size)
        if stream.read(1) != b"\n":
            raise ValueError("Incomplete Git blob response.")
    return blobs


def pointer_size(blob):
    if not blob:
        raise ValueError("0-byte Git blob")
    fields = IDENTITY.search(blob)
    if not fields or not blob.startswith(VERSION):
        raise ValueError("malformed Git LFS pointer")
    if fields.start() != len(VERSION):
        # Extension pointers use Git LFS's canonical parser.
        result = subprocess.run(["git", "lfs", "pointer", "--check", "--strict", "--stdin"], input=blob, capture_output=True)
        if result.returncode:
            raise ValueError("malformed or non-canonical Git LFS pointer")
    oid, size = fields[1], int(fields[2])
    if not size or oid == EMPTY_OID:
        raise ValueError("pointer refers to a 0-byte payload")
    if size > 2**63 - 1:
        raise ValueError("invalid Git LFS size")
    return size


def check_working_file(root, path, blob, declared_size):
    file = root / os.fsdecode(path)
    if file.is_symlink() or not file.resolve().is_relative_to(root):
        raise ValueError("working asset is a link or outside the checkout")
    props = file.stat()
    if not stat.S_ISREG(props.st_mode) or not props.st_size:
        raise ValueError("working asset is not a non-empty file")
    if props.st_size < MAX_POINTER_BYTES:
        with file.open("rb") as source:
            if source.read(len(VERSION)) == VERSION:
                raise ValueError("working asset is still an LFS pointer; fetch and check out the asset")
    if b"\next-" not in blob and props.st_size != declared_size:
        raise ValueError(f"working asset is {props.st_size} bytes, staged pointer expects {declared_size}")


def validate(base, staged):
    root = Path(os.fsdecode(git("rev-parse", "--show-toplevel").rstrip(b"\r\n"))).resolve()
    os.chdir(root)
    if staged and git("ls-files", "-u", "-z"):
        raise ValueError("Unresolved merge conflicts remain.")
    entries = changed_entries(base, staged)
    paths = lfs_paths(entries, staged) if entries else {}
    documents = small_blobs({entries[path][1] for path in paths}) if paths else {}
    passed = True
    for path, attribute in paths.items():
        mode, oid = entries[path]
        try:
            if attribute != b"lfs":
                raise ValueError("Unreal package is missing the filter=lfs attribute")
            if mode not in (b"100644", b"100755") or oid not in documents:
                raise ValueError("expected a regular file stored as a Git LFS pointer")
            blob = documents[oid]
            size = pointer_size(blob)
            if staged:
                check_working_file(root, path, blob, size)
        except (ValueError, OSError) as error:
            print(f"{os.fsdecode(path)!r}: {error}", file=sys.stderr)
            passed = False
    if passed:
        print(f"Checked {len(paths)} changed LFS assets.")
    return 0 if passed else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--staged", action="store_true", help="Check the index against HEAD and verify working file sizes.")
    mode.add_argument("--base", help="Check committed changes between this base and HEAD.")
    args = parser.parse_args()
    try:
        return validate(args.base or "HEAD", args.staged)
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
