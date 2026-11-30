#!/usr/bin/env python3
"""Check allocated NTFS inventory against files written into disposable volumes."""

import argparse
import hashlib
import os
import pathlib
import re
import shutil
import struct
import subprocess
import tempfile


def run(*args):
    return subprocess.run(
        args, check=True, capture_output=True, text=True, timeout=60,
        env={**os.environ, "LC_ALL": "C.UTF-8"},
    ).stdout


def digest(path):
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(chunk)
    return value.digest()


def write_volume(root, mkntfs, cluster_size, files):
    volume = root / "volume.ntfs"
    with volume.open("wb") as target:
        target.truncate(32 * 1024 * 1024)
    run(mkntfs, "--fast", "--force", "--quiet", "--cluster-size", str(cluster_size),
        "--label", "FileRelic", volume)
    expected = {}
    ntfscp = shutil.which("ntfscp") or str(pathlib.Path(mkntfs).with_name("ntfscp"))
    for name, content in files.items():
        source = root / "payload"
        source.write_bytes(content)
        run(ntfscp, volume, source, name)
        info = run("ntfsinfo", "-tF", name, volume)
        inode = re.search(r"^Dumping Inode (\d+)", info, re.MULTILINE)
        sequence = re.search(r"^MFT Record Seq\. Numb\.:\s*(\d+)", info, re.MULTILINE)
        assert inode and sequence, info
        expected[name] = (int(inode[1]), int(sequence[1]), len(content))
    if shutil.which("fls"):
        allocated = run("fls", "-upr", "-f", "ntfs", volume)
        for name, (inode, _, _) in expected.items():
            # fls prints an MFT address, optional attribute identifiers, then the path.
            pattern = rf"^\S+\s+{inode}(?:-\d+)*:\s+{re.escape(name.lstrip('/'))}$"
            assert re.search(pattern, allocated, re.MULTILINE), allocated
    return volume, expected


def wrap_partition(volume, image, start_sector):
    mbr = bytearray(512)
    struct.pack_into("<B3sB3sII", mbr, 446, 0, bytes(3), 7, bytes(3), start_sector,
                     volume.stat().st_size // 512)
    mbr[510:] = b"\x55\xaa"
    with image.open("wb") as disk, volume.open("rb") as data:
        disk.write(mbr)
        disk.seek(start_sector * 512)
        shutil.copyfileobj(data, disk)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("filerelic")
    parser.add_argument("mkntfs")
    parser.add_argument("--without-tsk", action="store_true",
                        help="exercise signature-only behavior on the same volumes")
    args = parser.parse_args()
    cases = [
        (1, 4096, {"/case notes.txt": b"a short note\n", "/empty": b""}),
        (2048, 1024, {"/$Extend/$Extend": b"x" * 8192, "/évidence.txt": b"123"}),
    ]
    for start_sector, cluster_size, files in cases:
        with tempfile.TemporaryDirectory(prefix="filerelic-ntfs-test-") as directory:
            root = pathlib.Path(directory)
            volume, expected = write_volume(root, args.mkntfs, cluster_size, files)
            image = root / "disk.raw"
            wrap_partition(volume, image, start_sector)
            before = digest(image)
            report = run(args.filerelic, "inspect", "--verbose", image)
            assert before == digest(image), "Inspection changed the source image"
            if args.without_tsk:
                assert "NTFS" in report and "does not include The Sleuth Kit" in report, report
                for path in expected:
                    assert path not in report, report
                continue
            assert "Allocated NTFS inventory" in report and "/$Extend/$ObjId" in report, report
            for path, (inode, sequence, size) in expected.items():
                display_size = f"{size} bytes" if size < 1024 else f"{size / 1024:.1f} KiB"
                row = rf"^  {re.escape(path)}:\s+file, {display_size}  \(inode {inode}, sequence {sequence}\)$"
                assert re.search(row, report, re.MULTILINE), f"Missing {path}:\n{report}"


if __name__ == "__main__":
    main()
