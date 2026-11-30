#!/usr/bin/env python3
"""Verify that a console interrupt during extraction leaves no finalized file on error."""
from contextlib import contextmanager
import signal
import subprocess
import sys
import tempfile
from pathlib import Path


@contextmanager
def interrupt_config():
    if sys.platform != "win32":
        yield signal.SIGINT, 0
        return

    import ctypes

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    # Hosted runners can launch Python without a console. The sender and child
    # need to share a console for a targeted Ctrl+Break event.
    needs_console = not kernel32.GetConsoleCP()
    if needs_console and not kernel32.AllocConsole():
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        yield signal.CTRL_BREAK_EVENT, subprocess.CREATE_NEW_PROCESS_GROUP
    finally:
        if needs_console:
            kernel32.FreeConsole()


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: cli_sigint_test.py <filerelic> <image>", file=sys.stderr)
        return 2

    filerelic, image = sys.argv[1], sys.argv[2]
    with tempfile.TemporaryDirectory(prefix="filerelic-sigint-") as tmpdir, interrupt_config() as config:
        event, creationflags = config
        out_dir = Path(tmpdir)
        with subprocess.Popen(
            [filerelic, "extract", image, "/notes.txt", str(out_dir)],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            creationflags=creationflags,
        ) as proc:
            try:
                proc.send_signal(event)
            except OSError:
                # Windows can report that the process group disappeared if
                # the small extraction finished just before the interrupt.
                if sys.platform != "win32" or proc.poll() is None:
                    proc.kill()
                    proc.communicate()
                    raise
            try:
                stdout, stderr = proc.communicate(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.communicate()
                print("FAIL: filerelic did not exit after the interrupt", file=sys.stderr)
                return 1

        # A short extraction may finish before the interrupt. If it reports an
        # error, it must not publish a finalized file.
        final_file = out_dir / "notes.txt"
        if proc.returncode != 0 and final_file.exists():
            print("FAIL: finalized file exists after non-zero interrupt exit", file=sys.stderr)
            print((stdout + stderr).decode(errors="replace"), file=sys.stderr)
            return 1

    print("cli_sigint_test: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
