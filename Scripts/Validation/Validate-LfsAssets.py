"""Check changed LFS pointers and inspect bounded ranges of available assets."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from hashlib import sha256
from io import BytesIO
import os
from pathlib import Path
import re
import stat
import subprocess
import sys

from LfsAssetContents import CHECKED_FORMATS, check_structure, lfs_download_actions, local_reader, remote_reader


PACKAGE_SUFFIXES = (b".uasset", b".umap", b".uexp", b".ubulk", b".uptnl")
VERSION = b"version https://git-lfs.github.com/spec/v1\n"
IDENTITY = re.compile(rb"oid sha256:([0-9a-f]{64})\nsize (0|[1-9][0-9]{0,18})\n\Z")
EMPTY_OID = b"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
MAX_POINTER_BYTES = 1024  # Git LFS v1 pointers are smaller than this.


@dataclass(frozen=True)
class Pointer:
    oid: str
    size: int
    extended: bool


def git(*args, data=None):
    return subprocess.check_output(["git", "--no-optional-locks", "-c", "core.fsmonitor=false", *args], input=data)


def changed_entries(base, staged):
    target = ("--cached", base) if staged else (base, "HEAD")
    entries = git("diff", "--raw", "-z", "--no-abbrev", "--no-renames", "--no-relative", "--no-ext-diff",
                  "--diff-filter=AMTD", *target, "--").split(b"\0")
    result = {}
    for header, path in zip(entries[::2], entries[1::2]):
        _, mode, before_oid, oid, _ = header.split()
        result[path] = (mode, before_oid, oid)
    return result


def filters(paths, source):
    if not paths:
        return {}
    names = b"\0".join(paths) + b"\0"
    result = git("check-attr", source, "-z", "--stdin", "filter", data=names).split(b"\0")
    return {path: value for path, _, value in zip(result[::3], result[1::3], result[2::3])}


def untracked_by_lfs(base, staged, source):
    # Attribute-only edits can affect unchanged assets. Read pathnames and attributes only.
    command = ("ls-files", "--cached", "-z") if staged else ("ls-tree", "-r", "--name-only", "-z", "HEAD")
    paths = git(*command).split(b"\0")[:-1]
    previous = [path for path, value in filters(paths, f"--source={base}").items() if value == b"lfs"]
    return [path for path, value in filters(previous, source).items() if value != b"lfs"]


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


def read_pointer(blob, *, canonical=True):
    if not blob:
        raise ValueError("0-byte Git blob")
    fields = IDENTITY.search(blob)
    if not fields or not blob.startswith(VERSION):
        raise ValueError("malformed Git LFS pointer")
    extended = fields.start() != len(VERSION)
    if extended and canonical:
        # Extension pointers use Git LFS's canonical parser.
        result = subprocess.run(["git", "lfs", "pointer", "--check", "--strict", "--stdin"], input=blob, capture_output=True)
        if result.returncode:
            raise ValueError("malformed or non-canonical Git LFS pointer")
    oid, size = fields[1], int(fields[2])
    if not size or oid == EMPTY_OID:
        raise ValueError("pointer refers to a 0-byte payload")
    if size > 2**63 - 1:
        raise ValueError("invalid Git LFS size")
    return Pointer(oid.decode("ascii"), size, extended)


def check_working_file(root, path, pointer):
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
    if not pointer.extended and props.st_size != pointer.size:
        raise ValueError(f"working asset is {props.st_size} bytes, staged pointer expects {pointer.size}")
    return file, props.st_size


def shrinking_pointer(pointer, previous_blob):
    if previous_blob and not pointer.extended:
        try:
            previous = read_pointer(previous_blob, canonical=False)
        except ValueError:
            return None
        if not previous.extended and previous.size > pointer.size:
            return previous
    return None


def truncation_warning(pointer, read, previous_read):
    if not previous_read:
        return "smaller than before; prior LFS bytes were unavailable for a truncation comparison"
    if pointer.size <= 4096:
        if sha256(previous_read(0, pointer.size)).hexdigest() == pointer.oid:
            return "shorter payload exactly matches a prefix of the previous file; verify the reduction"
    else:
        end = pointer.size - 256
        if read(0, 256) == previous_read(0, 256) and read(end, 256) == previous_read(end, 256):
            return "shorter payload matches the previous file at both sampled offsets; verify possible truncation"
    return None


def report(label, message, warning=False):
    prefix = "warning: " if warning else ""
    text = f"{os.fsdecode(label)!r}: {message}"
    print(prefix + text, file=sys.stderr)
    if warning and os.environ.get("GITHUB_ACTIONS") == "true":
        safe_text = text.replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")
        print(f"::warning::{safe_text}")


def validate(base, staged, endpoint=None):
    root = Path(os.fsdecode(git("rev-parse", "--show-toplevel").rstrip(b"\r\n"))).resolve()
    os.chdir(root)
    if staged and git("ls-files", "-u", "-z"):
        raise ValueError("Unresolved merge conflicts remain.")
    base = git("rev-parse", "--verify", "--end-of-options", f"{base}^{{commit}}").strip().decode("ascii")
    entries = changed_entries(base, staged)
    attribute_source = "--cached" if staged else "--source=HEAD"
    removed_filters = []
    if any(path.rsplit(b"/", 1)[-1] == b".gitattributes" for path in entries):
        removed_filters = untracked_by_lfs(base, staged, attribute_source)
        for path in removed_filters:
            report(path, "attribute change removes filter=lfs from a path in the result")
    live_paths = [path for path, (mode, _, _) in entries.items() if mode != b"000000"]
    paths = {path: value for path, value in filters(live_paths, attribute_source).items()
             if value == b"lfs" or path.lower().endswith(PACKAGE_SUFFIXES)}
    objects = {oid for path in paths for oid in entries[path][1:] if oid.strip(b"0")}
    documents = small_blobs(objects) if objects else {}
    passed = not removed_filters
    inspected = []
    for path, attribute in paths.items():
        mode, old_oid, oid = entries[path]
        try:
            if attribute != b"lfs":
                raise ValueError("Unreal package is missing the filter=lfs attribute")
            if mode not in (b"100644", b"100755") or oid not in documents:
                raise ValueError("expected a regular file stored as a Git LFS pointer")
            pointer = read_pointer(documents[oid])
            file, size = check_working_file(root, path, pointer) if staged else (None, pointer.size)
            suffix = os.path.splitext(path.lower())[1]
            previous = shrinking_pointer(pointer, documents.get(old_oid))
            if (staged or endpoint) and (previous or suffix in CHECKED_FORMATS):
                inspected.append((path, suffix, pointer, previous, file, size))
        except (ValueError, OSError) as error:
            report(path, error)
            passed = False

    remote_objects = set()
    media = None
    if endpoint:
        for _, _, pointer, previous, _, _ in inspected:
            if not pointer.extended:
                remote_objects.add(pointer)
                if previous:
                    remote_objects.add(previous)
    elif any(asset[3] for asset in inspected):
        media = next((Path(os.fsdecode(line.removeprefix(b"LocalMediaDir=")))
                      for line in git("lfs", "env").splitlines() if line.startswith(b"LocalMediaDir=")), None)
    actions = lfs_download_actions(endpoint, remote_objects) if remote_objects else {}
    split_paths = set(git("ls-files", "-z", "--", ":(icase,glob)**/*.uexp").lower().split(b"\0")) if inspected else set()

    def inspect(asset):
        path, suffix, pointer, previous, file, size = asset
        if file:
            read = local_reader(file)
        elif pointer.extended:
            return False, None, "LFS extension transforms the payload; use the staged check on a materialized file"
        else:
            read = remote_reader(actions, pointer)
        if not read:
            return False, "changed LFS payload is unavailable for validation", None
        try:
            split = os.path.splitext(path.lower())[0] + b".uexp" in split_paths
            check_structure(suffix, size, read, split)
        except (ValueError, OSError) as error:
            return False, error, None
        if not previous:
            return True, None, None
        try:
            if endpoint:
                previous_read = remote_reader(actions, previous)
            else:
                cached = media / previous.oid[:2] / previous.oid[2:4] / previous.oid if media else None
                previous_read = local_reader(cached) if cached and cached.is_file() and cached.stat().st_size == previous.size else None
            return True, None, truncation_warning(pointer, read, previous_read)
        except (ValueError, OSError):
            return True, None, "smaller than before; the truncation comparison could not be completed"

    checked = 0
    if inspected:
        with ThreadPoolExecutor(max_workers=8 if endpoint else 1) as pool:
            for asset, (ok, error, warning) in zip(inspected, pool.map(inspect, inspected)):
                checked += ok
                if error:
                    report(asset[0], error)
                    passed = False
                if warning:
                    report(asset[0], warning, warning=True)
    if passed:
        print(f"Checked {len(paths)} changed LFS assets.")
        if inspected:
            print(f"Inspected bounded bytes for {checked}/{len(inspected)} candidate assets.")
    return 0 if passed else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--staged", action="store_true", help="Check the index against HEAD and verify working file sizes.")
    mode.add_argument("--base", help="Check committed changes between this base and HEAD.")
    parser.add_argument("--lfs-endpoint", help="HTTPS LFS Batch URL for bounded reads of committed assets.")
    args = parser.parse_args()
    if args.staged and args.lfs_endpoint:
        parser.error("--lfs-endpoint requires --base")
    try:
        return validate(args.base or "HEAD", args.staged, args.lfs_endpoint)
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
