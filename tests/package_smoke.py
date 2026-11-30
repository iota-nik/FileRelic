"""Exercise the installed programs from a locally built FileRelic package."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time


def exercise(archive, work):
    install = work / "install"
    install.mkdir()
    if archive.suffix == ".deb":
        subprocess.run(["dpkg-deb", "-x", archive, install], check=True)
    else:
        subprocess.run(["cmake", "-E", "tar", "xf", archive], cwd=install, check=True)
    windows = os.name == "nt"
    cli, = install.rglob("bin/filerelic.exe" if windows else "bin/filerelic")
    gui, = install.rglob("filerelic-gui.exe" if windows else "filerelic-gui")
    fixture, = install.rglob("practice-fs-ext4.raw")
    helper, = install.rglob("export_case_report.py")
    env = os.environ.copy()
    # Packaging checks must not accidentally use plugins or DLLs from the build SDK.
    for key in ("QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "DYLD_FRAMEWORK_PATH",
                "DYLD_LIBRARY_PATH", "LD_LIBRARY_PATH"):
        env.pop(key, None)
    paths = env["PATH"].split(os.pathsep)
    qt_sdk = env.get("QT_ROOT_DIR")
    if qt_sdk:
        sdk = Path(qt_sdk).resolve()
        paths = [p for p in paths if Path(p).resolve() != sdk and sdk not in Path(p).resolve().parents]
    env["PATH"] = os.pathsep.join([str(cli.parent), *paths])
    if sys.platform.startswith("linux"):
        env["QT_QPA_PLATFORM"] = "offscreen"
    command = "filerelic" if not windows else str(cli)
    subprocess.run([command, "demo"], check=True, cwd=work, env=env, stdout=subprocess.DEVNULL)
    image = work / "package-smoke.raw"
    shutil.copyfile(fixture, image)
    reports = work / "Case Reports"
    gui_log = work / "installed-gui.log"
    with gui_log.open("wb") as log:
        process = subprocess.Popen([gui, "--output-folder", reports, image], cwd=work,
                                   env=env, stdout=log, stderr=subprocess.STDOUT)
    try:
        deadline = time.monotonic() + 45
        while time.monotonic() < deadline:
            if process.poll() is not None:
                raise RuntimeError(f"Installed GUI exited early with {process.returncode}")
            for path in reports.glob("package-smoke*.manifest.json"):
                try:
                    manifest = json.loads(path.read_text(encoding="utf-8"))
                except (OSError, json.JSONDecodeError):
                    continue
                if manifest["status"] != "success" or manifest["partition_count"] < 1:
                    raise RuntimeError(f"Unexpected GUI manifest: {manifest}")
                html = work / "case.html"
                subprocess.run([sys.executable, helper, path, html], check=True, stdout=subprocess.DEVNULL)
                if image.name not in html.read_text(encoding="utf-8"):
                    raise RuntimeError("Exported report does not identify the inspected image")
                print(f"Installed CLI demo and GUI inspection succeeded for {archive.name}")
                return
            time.sleep(.2)
        raise RuntimeError(f"Timed out waiting for the installed GUI's investigation manifest in {reports}")
    except RuntimeError:
        output = gui_log.read_text(encoding="utf-8", errors="replace").strip()
        if output:
            print(f"Installed GUI output:\n{output}", file=sys.stderr)
        raise
    finally:
        process.terminate()
        try:
            process.wait(timeout=8)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


if __name__ == "__main__":
    directory = Path(sys.argv[1]).resolve()
    archive, = [p for p in directory.iterdir() if p.is_file() and
                p.name.endswith((".deb", ".tar.gz", ".zip"))]
    with tempfile.TemporaryDirectory(prefix="filerelic-package-") as scratch:
        exercise(archive, Path(scratch))
