#!/usr/bin/env python3
"""Verify CLI SIGINT handling during extract leaves no finalized non-.partial file."""
import signal
import subprocess
import sys
import tempfile
from pathlib import Path


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: cli_sigint_test.py <filerelic> <image>", file=sys.stderr)
        return 2

    filerelic, image = sys.argv[1], sys.argv[2]
    with tempfile.TemporaryDirectory(prefix="filerelic-sigint-") as tmpdir:
        out_dir = Path(tmpdir)
        proc = subprocess.Popen(
            [filerelic, "extract", image, "/notes.txt", str(out_dir)],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        try:
            proc.send_signal(signal.SIGINT)
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            print("FAIL: filerelic did not exit after SIGINT", file=sys.stderr)
            return 1

        # Whether SIGINT landed before or after completion, there must be no crash/hang.
        # If it exited non-zero, no finalized non-.partial file may exist.
        final_file = out_dir / "notes.txt"
        if proc.returncode != 0 and final_file.exists():
            print("FAIL: finalized file exists after non-zero SIGINT exit", file=sys.stderr)
            return 1

    print("cli_sigint_test: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
