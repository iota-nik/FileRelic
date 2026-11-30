#!/usr/bin/env python3
"""Check the NTFS fixture against fls, istat, icat, and FileRelic."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile


def run(*args):
    result = subprocess.run(args, capture_output=True, timeout=30,
                            env={**os.environ, "LC_ALL": "C.UTF-8"})
    if result.returncode:
        raise ValueError(f"{args[0]} {args[1]} exited {result.returncode}: "
                         f"{result.stderr.decode(errors='replace').strip()}")
    return result.stdout


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha256_file(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.digest()


def display_size(size):
    if size >= 1024 * 1024:
        return f"{size / (1024 * 1024):.1f} MiB"
    if size >= 1024:
        return f"{size / 1024:.1f} KiB"
    return f"{size} {'byte' if size == 1 else 'bytes'}"


def metadata(image, offset, path, record, body):
    suffix = "" if record["allocated"] else " (deleted)"
    rows = [row for row in body if row[1] == path + suffix and "-128-" in row[2]]
    require(len(rows) == 1, f"fls: expected one unnamed $DATA row for {path}")
    fields = rows[0]
    address, _, attr_id = fields[2].split("-")
    require(int(fields[6]) == record["size"], f"fls: size mismatch for {path}")
    info = run("istat", "-o", offset, image, address).decode()
    header = re.search(r"^Entry: (\d+)\s+Sequence: (\d+)$", info, re.M)
    require(header and header[1] == address, f"istat: wrong MFT address for {path}")
    allocation = "Allocated File" if record["allocated"] else "Not Allocated File"
    require(allocation in info.splitlines(), f"istat: wrong allocation state for {path}")
    data = re.search(rf"^Type: \$DATA \(128-{attr_id}\)\s+Name: N/A\s+"
                     r"(Resident|Non-Resident)\s+size: (\d+)", info, re.M)
    require(data and int(data[2]) == record["size"], f"istat: wrong $DATA size for {path}")
    expected_storage = "Resident" if record["size"] < 512 else "Non-Resident"
    require(data[1] == expected_storage, f"istat: wrong storage type for {path}")
    flags = () if record["allocated"] else ("-r",)
    return address, header[2], run("icat", *flags, "-o", offset, image, fields[2])


def check_content(cli, image, part, path, original, out, digest):
    stdout = run(cli, "extract", "-p", part, image, path, out).decode()
    saved = out / Path(path).name
    require(saved.is_file(), f"extract: missing {saved.name}")
    run("cmp", original, saved)
    measured = run("sha256sum", saved).decode().split()[0]
    require(measured == digest, f"sha256sum differs from source digest for {path}")
    require(re.search(r"^Result:\s+COMPLETE\b", stdout, re.M | re.I),
            f"extract: missing COMPLETE for {path}")
    require(re.search(rf"^SHA-256:\s+{measured}\b", stdout, re.M),
            f"extract: reported SHA-256 differs for {path}")
    content = run(cli, "cat", "-p", part, image, path)
    require(content == original.read_bytes(), f"cat bytes differ for {path}")


def verify(cli, manifest_path, inventory_only):
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    image = manifest_path.parent / manifest["image"]
    part, offset = str(manifest["partition"]), str(manifest["start_sector"])
    before = sha256_file(image)
    body = [line.split("|") for line in
            run("fls", "-r", "-m", "/", "-o", offset, image).decode().splitlines()]
    require(all(len(row) == 11 for row in body), "fls: invalid bodyfile row")
    report = run(cli, "inspect", "--verbose", image).decode()
    require("Allocated NTFS inventory" in report, "FileRelic: NTFS inventory unavailable")
    errors, preview_hidden = [], []
    folders = {}
    with tempfile.TemporaryDirectory(prefix="filerelic-verify-ntfs-") as directory:
        for path, record in manifest["files"].items():
            try:
                address, sequence, icat = metadata(image, offset, path, record, body)
                original = manifest_path.parent / record["original"]
                source = original.read_bytes()
                require(len(source) == record["size"] and
                        hashlib.sha256(source).hexdigest() == record["sha256"],
                        f"original disagrees with JSON for {path}")
                require(icat == source, f"icat bytes differ for {path}")
                print(f"Ground truth {path}: MFT {address}, {len(source)} bytes, "
                      f"{'allocated' if record['allocated'] else 'deleted'}, icat matches source")
                if not record["allocated"]:
                    require(not re.search(rf"^  {re.escape(path)}:", report, re.M),
                            f"deleted entry shown as allocated: {path}")
                    continue
                size = re.escape(display_size(record["size"]))
                if re.search(rf"^  {re.escape(path)}:", report, re.M):
                    require(re.search(rf"^  {re.escape(path)}:\s+file, {size}"
                                      rf"\s+\(inode {address}, sequence {sequence}\)$", report, re.M),
                            f"inspect: inventory mismatch for {path}")
                else:
                    preview_hidden.append(path)
                if not inventory_only:
                    out = Path(directory) / address
                    out.mkdir()
                    check_content(cli, image, part, path, original, out, record["sha256"])
                    parent = str(Path(path).parent)
                    if parent not in folders:
                        folders[parent] = run(cli, "ls", "-v", "-p", part, image, parent).decode()
                    name = re.escape(Path(path).name)
                    require(re.search(rf"^\s+file\s+{size}\s+{name}\s+"
                                      rf"\(inode {address}(?:, sequence {sequence})?\)$",
                                      folders[parent], re.M),
                            f"ls: name, size or MFT address differs for {path}")
            except (ValueError, OSError, subprocess.SubprocessError) as error:
                errors.append(str(error))
    if preview_hidden:
        truncated = re.search(r"\.\.\.and (\d+) more\.", report)
        if not truncated or len(preview_hidden) > int(truncated[1]):
            errors.append(f"FileRelic inventory is missing {', '.join(preview_hidden)}")
        elif inventory_only:
            print(f"SKIP: inspect preview omits {', '.join(preview_hidden)}; full check requires ls")
    require(sha256_file(image) == before, "image changed during verification")
    for error in errors:
        print(f"MISMATCH: {error}")
    print(f"{len(errors)} mismatches ({'inventory preview' if inventory_only else 'full verification'})")
    return bool(errors)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("filerelic", type=Path)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("--inventory-only", action="store_true", help="check ground truth and inspect preview only")
    args = parser.parse_args()
    try:
        return verify(args.filerelic.resolve(), args.manifest, args.inventory_only)
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    raise SystemExit(main())
