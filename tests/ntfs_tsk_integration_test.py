#!/usr/bin/env python3

import pathlib
import struct
import subprocess
import sys
import tempfile


def main():
    filerelic, mkntfs = sys.argv[1:3]
    disk_size = 32 * 1024 * 1024
    volume_size = disk_size - 512

    with tempfile.TemporaryDirectory(prefix="filerelic-ntfs-test-") as directory:
        root = pathlib.Path(directory)
        volume = root / "volume.ntfs"
        image = root / "disk.raw"
        volume.write_bytes(bytes(volume_size))
        subprocess.run(
            [mkntfs, "--fast", "--force", "--quiet", "--label", "FileRelic", str(volume)],
            check=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            timeout=60,
        )

        mbr = bytearray(512)
        mbr[446:462] = struct.pack("<B3sB3sII", 0, bytes(3), 0x07, bytes(3), 1, volume_size // 512)
        mbr[510:512] = b"\x55\xaa"
        with image.open("wb") as disk:
            disk.write(mbr)
            disk.write(volume.read_bytes())

        result = subprocess.run(
            [filerelic, "inspect", "--verbose", str(image)],
            check=False,
            capture_output=True,
            text=True,
            timeout=60,
        )
        output = result.stdout + result.stderr
        if result.returncode != 0:
            raise AssertionError(f"FileRelic inspection failed:\n{output}")
        if ("Allocated NTFS inventory" not in output or "/$MFT" not in output
                or "/$Extend/$ObjId" not in output):
            raise AssertionError(f"TSK did not produce the expected allocated inventory:\n{output}")
        if "sequence " not in output:
            raise AssertionError(f"NTFS metadata sequence numbers were not preserved:\n{output}")


if __name__ == "__main__":
    main()
