#!/usr/bin/env python3
"""Run a test with the manifest path of a fresh disposable NTFS fixture."""

from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="filerelic-ntfs-test-") as temporary:
    fixture = Path(temporary) / "fixture"
    subprocess.run([sys.executable, root / "tools/create_ntfs_fixture.py", fixture],
                   check=True, timeout=60)
    subprocess.run([*sys.argv[1:], fixture / "ntfs-fixture.json"], check=True, timeout=90)
