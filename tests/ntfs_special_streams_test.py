#!/usr/bin/env python3
"""Exercise NTFS sparse reads and feature refusals on disposable volume copies."""

import json
from pathlib import Path
import re
import subprocess
import sys


def run(*args):
    return subprocess.run(args, check=True, capture_output=True, timeout=30).stdout


def refuse(cli, image, path, output, reason):
    result = subprocess.run([cli, "extract", "-p", "1", image, path, output],
                            capture_output=True, timeout=30)
    assert result.returncode == 1, result
    assert reason in result.stderr, result
    assert not list(output.iterdir()), result


cli, manifest = map(Path, sys.argv[1:])
root = manifest.parent
fixture = json.loads(manifest.read_text(encoding="utf-8"))
image = root / fixture["image"]
data = image.read_bytes()
offset = fixture["start_sector"] * 512
volume = root / "scratch.ntfs"
wrapped = root / "scratch.raw"
output = root / "output"
output.mkdir()
path = "/multi-cluster.bin"
record = fixture["files"][path]
source = (root / record["original"]).read_bytes()
listing = run("fls", "-f", "ntfs", "-o", str(fixture["start_sector"]), image)
match = re.search(rb" (\d+)-128-\d+:\s+multi-cluster\.bin$", listing, re.M)
assert match, listing
address = match[1].decode()

volume.write_bytes(data[offset:])
run("ntfstruncate", volume, address, "131072")
attributes = run("istat", volume, address)
assert b"Non-Resident, Sparse" in attributes, attributes
wrapped.write_bytes(data[:offset] + volume.read_bytes())
sparse = run("icat", volume, address)
assert sparse == source + bytes(131072 - len(source))
assert run(cli, "cat", "-p", "1", wrapped, path) == sparse
print("Sparse NTFS read matches icat, including zero-filled holes")

for flag, reason in (
    (0x04, b"NTFS reparse points"),
    (0x08, b"Compressed NTFS files"),
    (0x40, b"Encrypted NTFS files"),
):
    volume.write_bytes(data[offset:])
    # These copies set the on-disk $STANDARD_INFORMATION flags to exercise
    # refusal. They do not contain encoded, encrypted, or cloud-hosted data.
    info = bytearray(run("icat", volume, address + "-16-0"))
    assert len(info) >= 36
    info[33] |= flag
    attribute = root / "standard-information"
    attribute.write_bytes(info)
    run("ntfscp", "-a", "16", "-i", volume, attribute, address)
    wrapped.write_bytes(data[:offset] + volume.read_bytes())
    refuse(cli, wrapped, path, output, reason)
    print(f"Refused {reason.decode()} without leaving output")

refuse(cli, image, path + ":alternate", output, b"alternate data streams")
refuse(cli, image, "/deleted.txt", output, b"No allocated NTFS file")
print("Refused alternate stream and deleted file without leaving output")

run(cli, "extract", "-p", "1", image, path, output)
first = output / Path(path).name
first.write_bytes(b"keep this existing output")
run(cli, "extract", "-p", "1", image, path, output)
assert first.read_bytes() == b"keep this existing output"
assert (output / "multi-cluster (1).bin").read_bytes() == source
dangling = output / "resident.txt.partial"
dangling.symlink_to(output / "missing-target")
run(cli, "extract", "-p", "1", image, "/resident.txt", output)
assert dangling.is_symlink() and not (output / "missing-target").exists()
assert (output / "resident (1).txt").is_file()

commands = [[cli, "extract", "-p", "1", image, "/nested/deeper/large.bin", output]] * 2
jobs = [subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        for command in commands]
for job in jobs:
    _, error = job.communicate(timeout=30)
    assert job.returncode == 0, error
large = (root / "ntfs-fixture-originals/nested/deeper/large.bin").read_bytes()
assert (output / "large.bin").read_bytes() == large
assert (output / "large (1).bin").read_bytes() == large
assert image.read_bytes() == data
print("Existing output and source image were preserved")
