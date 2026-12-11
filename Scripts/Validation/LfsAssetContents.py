"""Bounded format checks for Unreal source packages and common binary assets."""

import json
import struct
from urllib.parse import urlsplit
from urllib.request import Request, urlopen


UNREAL_FORMATS = (b".uasset", b".umap")
CHECKED_FORMATS = (*UNREAL_FORMATS, b".png", b".wav", b".zip")
PACKAGE_TAG = 0x9E2A83C1
TRAILER_FOOTER_TAG = 0x29BFCA045138DE76
TRAILER_HEADER_TAG = 0xD1C43B2E80A5F697


def check_structure(suffix, size, read, split_package=False):
    if suffix in UNREAL_FORMATS:
        if size < 32:  # FPackageFileSummary's minimum on disk.
            raise ValueError("Unreal package is too short to contain a package summary")
        tag = struct.pack("<I", PACKAGE_TAG)
        prefix = read(0, 4)
        if prefix not in (tag, tag[::-1]):
            raise ValueError("Unreal package header tag is missing")
        if split_package:
            return
        tail_size = min(size, 76)
        tail = read(size - tail_size, tail_size)
        footer = tail[-20:]
        if footer[-4:] != prefix:
            raise ValueError("Unreal end-of-package tag is missing; the package may be truncated")
        byte_order = "<" if prefix == tag else ">"
        footer_tag, trailer_size, _ = struct.unpack(byte_order + "QQI", footer)
        if footer_tag == TRAILER_FOOTER_TAG:
            if not 48 <= trailer_size <= size - 32:
                raise ValueError("Unreal package trailer extends outside the file")
            header = tail[-trailer_size:][:28] if trailer_size <= tail_size else read(size - trailer_size, 28)
            header_tag, _, header_size, payload_size, _ = struct.unpack(byte_order + "QIIQI", header)
            if header_tag != TRAILER_HEADER_TAG or header_size < 28 or header_size + payload_size + 20 != trailer_size:
                raise ValueError("Unreal package trailer header and payload lengths disagree")
    elif suffix == b".png":
        if size < 45 or read(0, 16) != b"\x89PNG\r\n\x1a\n\0\0\0\rIHDR" or read(size - 12, 12) != b"\0\0\0\0IEND\xaeB`\x82":
            raise ValueError("PNG is missing its IHDR header or IEND terminator")
    elif suffix == b".wav":
        start = read(0, min(size, 12))
        if len(start) != 12 or start[8:] != b"WAVE" or start[:4] not in (b"RIFF", b"RIFX", b"RF64", b"BW64"):
            raise ValueError("WAV container header is missing")
        if start[:4] in (b"RIFF", b"RIFX"):
            order = "big" if start[:4] == b"RIFX" else "little"
            if int.from_bytes(start[4:8], order) + 8 > size:
                raise ValueError("WAV declaration extends beyond the end of the file")
    elif suffix == b".zip":
        # Maximum ZIP comment plus the fixed end-of-central-directory record.
        tail_length = min(size, 65535 + 22)
        tail = read(size - tail_length, tail_length)
        limit = len(tail)
        while (offset := tail.rfind(b"PK\x05\x06", 0, limit)) != -1:
            if offset + 22 <= len(tail) and offset + 22 + int.from_bytes(tail[offset + 20:offset + 22], "little") == len(tail):
                disk, directory_disk = struct.unpack_from("<HH", tail, offset + 4)
                directory_size, directory_start = struct.unpack_from("<II", tail, offset + 12)
                if not (disk or directory_disk) and 0xFFFFFFFF not in (directory_size, directory_start):
                    if directory_start + directory_size > size - tail_length + offset:
                        raise ValueError("ZIP central directory extends past its end record")
                return
            limit = offset
        raise ValueError("ZIP end-of-central-directory record is missing")


def local_reader(path):
    def read(offset, length):
        with path.open("rb") as file:
            file.seek(offset)
            result = file.read(length)
        if len(result) != length:
            raise ValueError("asset ended during a bounded read")
        return result
    return read


def https_url(url):
    parsed = urlsplit(url)
    return parsed.scheme == "https" and parsed.hostname and not parsed.username and not parsed.password


def lfs_download_actions(endpoint, objects):
    if not https_url(endpoint):
        raise ValueError("LFS validation needs an HTTPS Batch endpoint")
    mime = "application/vnd.git-lfs+json"
    unique = sorted({(obj.oid, obj.size) for obj in objects})
    actions = {}
    for start in range(0, len(unique), 100):
        payload = {"operation": "download", "transfers": ["basic"], "objects": [
            {"oid": oid, "size": size} for oid, size in unique[start:start + 100]
        ]}
        request = Request(endpoint, data=json.dumps(payload).encode(), headers={"Accept": mime, "Content-Type": mime})
        try:
            with urlopen(request, timeout=15) as response:
                for obj in json.load(response)["objects"]:
                    action = obj.get("actions", {}).get("download")
                    if action and https_url(action["href"]):
                        actions[(obj["oid"], obj["size"])] = action
        except OSError as error:
            raise ValueError("Could not obtain LFS download metadata from the configured endpoint") from error
    return actions


def remote_reader(actions, obj):
    action = actions.get((obj.oid, obj.size))
    if not action:
        return None

    def read(offset, length):
        end = offset + length - 1
        headers = action.get("header", {}) | {"Range": f"bytes={offset}-{end}", "Accept-Encoding": "identity"}
        try:
            with urlopen(Request(action["href"], headers=headers), timeout=15) as response:
                expected = f"bytes {offset}-{end}/{obj.size}"
                if response.status == 206 and response.headers.get("Content-Range") == expected:
                    result = response.read(length)
                elif response.status == 200 and offset == 0 and length == obj.size:
                    result = response.read(length)
                else:
                    raise ValueError("LFS server did not return the expected byte range")
        except OSError as error:
            # Signed URLs may include access credentials. Keep them out of logs.
            raise ValueError("LFS asset range could not be read") from error
        if len(result) != length:
            raise ValueError("LFS response ended before the requested range")
        return result
    return read
