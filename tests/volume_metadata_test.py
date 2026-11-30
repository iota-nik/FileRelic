#!/usr/bin/env python3
"""Exercise primary superblock inspection through the normal CLI."""

import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import uuid

ID = uuid.UUID("d4ccb308-5941-437d-9c7f-b82036d17564")
LENGTH = 1024 * 1024


def crc32c(payload):
    # Byte-at-a-time reference implementation with a generated lookup table.
    table = []
    for value in range(256):
        for _ in range(8):
            value = (value >> 1) ^ (0x82f63b78 if value & 1 else 0)
        table.append(value)
    crc = 0xffffffff
    for byte in payload:
        crc = table[(crc ^ byte) & 255] ^ (crc >> 8)
    return crc ^ 0xffffffff


def apfs():
    header = bytearray(4096)
    struct.pack_into("<QQII4sIQ", header, 8, 1, 1, 0x80000001, 0, b"NXSB", 4096, LENGTH // 4096)
    header[72:88] = ID.bytes
    modulus = 2**32 - 1
    words = struct.unpack_from("<1022I", header, 8)
    total = sum(words)
    running = sum(weight * value for weight, value in zip(range(len(words), 0, -1), words))
    low = modulus - (total + running) % modulus
    high = modulus - (total + low) % modulus
    struct.pack_into("<II", header, 0, low, high)
    return header


def xfs(version):
    header = bytearray(512)
    struct.pack_into(">4sIQ", header, 0, b"XFSB", 4096, LENGTH // 4096)
    header[32:48] = ID.bytes
    struct.pack_into(">II", header, 84, 128, 2)
    struct.pack_into(">HHHH", header, 100, version, 512, 512, 8)
    header[108:112] = b"case"
    if version == 5:
        struct.pack_into("<I", header, 224, crc32c(header))
    return header


def btrfs():
    header = bytearray(4096)
    header[32:48] = ID.bytes
    struct.pack_into("<Q", header, 48, 65536)
    header[64:72] = b"_BHRfS_M"
    struct.pack_into("<Q", header, 112, LENGTH)
    struct.pack_into("<QII", header, 136, 1, 4096, 16384)
    struct.pack_into("<Q", header, 209, LENGTH)
    header[299:303] = b"case"
    struct.pack_into("<I", header, 0, crc32c(header[32:]))
    return header


def inspect(cli, image, offset, header, partition_size=LENGTH):
    mbr = bytearray(512)
    struct.pack_into("<B3sB3sII", mbr, 446, 0, bytes(3), 0x83, bytes(3), 1, partition_size // 512)
    mbr[510:] = b"\x55\xaa"
    with image.open("wb") as disk:
        disk.write(mbr)
        disk.seek(512 + offset)
        disk.write(header)
        disk.truncate(512 + LENGTH)
    before = hashlib.sha256(image.read_bytes()).digest()
    result = subprocess.run([cli, "inspect", "--verbose", image], check=True,
                            text=True, capture_output=True, timeout=15).stdout
    assert hashlib.sha256(image.read_bytes()).digest() == before
    return result


def native_format(cli, root, command, label, options):
    # Copy the primary sector range from a volume produced by an independent formatter.
    # The surrounding sparse image keeps the original volume geometry intact.
    program = shutil.which(command)
    if program is None:
        return
    volume = root / "native"
    size = 512 * 1024 * 1024
    with volume.open("wb") as disk:
        disk.truncate(size)
    formatted = subprocess.run([program, "-L", label, *options, str(volume)],
                               text=True, errors="replace", capture_output=True, timeout=90)
    if formatted.returncode:
        raise RuntimeError(f"{command} exited {formatted.returncode}:\n"
                           f"{formatted.stdout}{formatted.stderr}")
    image = root / "native.raw"
    mbr = bytearray(512)
    struct.pack_into("<B3sB3sII", mbr, 446, 0, bytes(3), 0x83, bytes(3), 1, size // 512)
    mbr[510:] = b"\x55\xaa"
    with volume.open("rb") as source, image.open("wb") as disk:
        disk.write(mbr)
        disk.write(source.read(131072))
        disk.truncate(size + 512)
    output = subprocess.run([cli, "inspect", "--verbose", image], check=True, text=True,
                            capture_output=True, timeout=15).stdout
    assert str(ID) in output and label in output, output


def main():
    cli = sys.argv[1]
    with tempfile.TemporaryDirectory(prefix="filerelic-headers-") as folder:
        root = Path(folder)
        image = root / "test.raw"
        for offset, header in [(0, apfs()), (0, xfs(4)), (0, xfs(5)), (65536, btrfs())]:
            output = inspect(cli, image, offset, header)
            assert str(ID) in output and "4.0 KiB" in output and "primary superblock only" in output, output
            if header[:4] == b"XFSB" and header[101] == 4:
                struct.pack_into(">Q", header, 8, LENGTH)  # claims too many blocks
            else:
                header[300] ^= 1  # damage a covered byte without touching the signature
            output = inspect(cli, image, offset, header)
            assert str(ID) not in output and ("checksum mismatch" in output or "geometry" in output), output

        # The backing image still has the bytes beyond this partition.
        output = inspect(cli, image, 65536, btrfs(), 65536 + 512)
        assert str(ID) not in output and "beyond the partition" in output, output
        # XFS accepts at most 12 bytes in its volume label.
        native_format(cli, root, "mkfs.xfs", "FileRelicXFS", ["-f", "-m", f"uuid={ID}"])
        native_format(cli, root, "mkfs.btrfs", "FileRelicTest", ["-f", "-U", str(ID)])


if __name__ == "__main__":
    main()
