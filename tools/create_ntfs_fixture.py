#!/usr/bin/env python3
"""Build a disposable NTFS disk fixture offline with ntfs-3g."""

import argparse
import ctypes as C
import ctypes.util
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
VOLUME_SIZE = 24 * 1024 * 1024
START_SECTOR = 2048


def run(*args):
    subprocess.run(args, check=True, timeout=60, env={**os.environ, "LC_ALL": "C.UTF-8"})


class OfflineVolume:
    """Use libntfs-3g's userspace volume API for mkdir and unlink only."""

    def __init__(self, path):
        library = ctypes.util.find_library("ntfs-3g")
        if not library:
            raise RuntimeError("libntfs-3g is required (provided by ntfs-3g)")
        lib = C.CDLL(library, use_errno=True)
        pointer, string = C.c_void_p, C.c_char_p
        signatures = {
            "ntfs_mount": (pointer, [string, C.c_ulong]),
            "ntfs_umount": (C.c_int, [pointer, C.c_int]),
            "ntfs_pathname_to_inode": (pointer, [pointer, pointer, string]),
            "ntfs_inode_close": (C.c_int, [pointer]),
            "ntfs_create": (pointer, [pointer, C.c_uint32, pointer, C.c_uint8, C.c_uint]),
            "ntfs_delete": (C.c_int, [pointer, string, pointer, pointer, pointer, C.c_uint8]),
        }
        for name, (result, arguments) in signatures.items():
            function = getattr(lib, name)
            function.restype, function.argtypes = result, arguments
        self.lib = lib
        self.path = path

    def __enter__(self):
        self.volume = self.checked("ntfs_mount", os.fsencode(self.path), 0)
        return self

    def __exit__(self, *_):
        self.checked("ntfs_umount", self.volume, 0)

    def checked(self, name, *args):
        result = getattr(self.lib, name)(*args)
        failed = result == -1 if name in {"ntfs_umount", "ntfs_inode_close", "ntfs_delete"} else not result
        if failed:
            raise OSError(f"{name}: {os.strerror(C.get_errno())}")
        return result

    def inode(self, path):
        return self.checked("ntfs_pathname_to_inode", self.volume, None, path.encode())

    def mkdir(self, path):
        parent, name = path.rsplit("/", 1)
        name = name.encode("utf-16-le")
        directory = self.inode(parent or "/")
        try:
            child = self.checked("ntfs_create", directory, 0, C.create_string_buffer(name),
                                 len(name) // 2, stat.S_IFDIR)
            self.checked("ntfs_inode_close", child)
        finally:
            self.checked("ntfs_inode_close", directory)

    def unlink_root_file(self, path):
        name = path.removeprefix("/").encode("utf-16-le")
        directory = self.inode("/")
        try:
            child = self.inode(path)
        except OSError:
            self.checked("ntfs_inode_close", directory)
            raise
        # ntfs_delete consumes both inode handles, including on failure.
        self.checked("ntfs_delete", self.volume, path.encode(), child, directory,
                     C.create_string_buffer(name), len(name) // 2)


def build(output):
    originals = output / "ntfs-fixture-originals"
    originals.mkdir()
    payloads = {
        "resident.txt": b"FileRelic NTFS resident file\n",
        "multi-cluster.bin": hashlib.shake_256(b"multi-cluster").digest(24 * 1024),
        "nested/deeper/large.bin": hashlib.shake_256(b"large").digest(2 * 1024 * 1024),
        "nested/café notes.txt": "Café fixture\n".encode(),
        "empty.bin": b"",
        "deleted.txt": b"Deleted from the generated fixture\n",
    }
    records = {}
    with tempfile.TemporaryDirectory(dir=output) as directory:
        volume = Path(directory) / "volume.ntfs"
        with volume.open("wb") as stream:
            stream.truncate(VOLUME_SIZE)
        run("mkntfs", "--fast", "--force", "--quiet", "--cluster-size", "4096",
            "--label", "FileRelic NTFS", volume)
        with OfflineVolume(volume) as offline:
            offline.mkdir("/nested")
            offline.mkdir("/nested/deeper")
        for path, content in payloads.items():
            source = originals / path
            source.parent.mkdir(parents=True, exist_ok=True)
            source.write_bytes(content)
            run("ntfscp", volume, source, "/" + path)
            records["/" + path] = {
                "original": str(source.relative_to(output)),
                "size": len(content),
                "sha256": hashlib.sha256(content).hexdigest(),
                "allocated": path != "deleted.txt",
            }
        with OfflineVolume(volume) as offline:
            offline.unlink_root_file("/deleted.txt")
        image = output / "ntfs-fixture.raw"
        mbr = bytearray(512)
        struct.pack_into("<B3sB3sII", mbr, 446, 0, bytes(3), 7, bytes(3),
                         START_SECTOR, VOLUME_SIZE // 512)
        mbr[510:] = b"\x55\xaa"
        with image.open("xb") as disk, volume.open("rb") as filesystem:
            disk.write(mbr)
            disk.seek(START_SECTOR * 512)
            shutil.copyfileobj(filesystem, disk)
    manifest = output / "ntfs-fixture.json"
    manifest.write_text(json.dumps({
        "image": image.name, "partition": 1, "start_sector": START_SECTOR, "files": records,
    }, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {image} ({image.stat().st_size} bytes)")
    print(f"Wrote {manifest} ({len(records)} source hashes)")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", nargs="?", type=Path, default=ROOT / "testdata" / "ntfs-generated",
                        help="new output directory (must not already exist)")
    args = parser.parse_args()
    try:
        args.output.mkdir()
        build(args.output)
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
