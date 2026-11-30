# Build and install FileRelic

Run the commands below at the root of a source checkout. A release build needs a C++17 compiler, CMake, and Qt 6 Widgets and Concurrent. Windows and macOS desktop packages use Qt 6.5 or later. On Ubuntu, install `qt6-base-dev`, `qt6-qpa-plugins`, `build-essential`, `cmake`, and `dpkg-dev`. For optional NTFS inventory and allocated content extraction, add `libtsk-dev`, `pkg-config`, `ntfs-3g`, and `sleuthkit`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DFILERELIC_REQUIRE_GUI=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cpack --config build/CPackConfig.cmake -C Release -B dist
```

With the official Qt SDK, put its installation prefix in `CMAKE_PREFIX_PATH` or pass `-DQt6_DIR=/path/to/Qt/lib/cmake/Qt6` when configuring. On Windows, use the x64 MSVC kit and a Visual Studio developer shell. Set `-DFILERELIC_BUILD_GUI=OFF` and omit `FILERELIC_REQUIRE_GUI` for a CLI-only build. Set `-DFILERELIC_REQUIRE_TSK=ON` to stop the build if the NTFS dependency cannot be found.

| Package | Install and run |
| --- | --- |
| Ubuntu/Debian | Run `sudo apt install ./dist/<package>.deb`. Open FileRelic from the application menu or run `filerelic-gui`. The Debian package declares the runtime libraries used by that build. Use a compatible distribution and architecture. |
| Windows x64 | Extract the entire ZIP into a folder. Launch `bin/filerelic-gui.exe` or run `bin/filerelic.exe demo` in PowerShell. Keep the included Qt DLLs and plugins with the installation. |
| macOS | Extract the tar.gz into a folder. Launch `filerelic-gui.app` or use `bin/filerelic demo`. The app bundle contains its Qt frameworks and platform plugins. CI builds for its runner's native architecture. |
| Other Linux distributions | Install system Qt 6 runtime libraries and plugins, then use a native source build. The default CPack artifact outside Debian-family systems is a tar.gz. |

An installed copy of the practice images is included under `share/filerelic/testdata`. The CLI can find them when launched from another directory. Use Python 3 to run the installed `share/filerelic/tools/export_case_report.py` helper on a JSON investigation manifest. See the [report guide](CASE_REPORT.md).

## Release checks

The GUI test suite uses Poppler's `pdftotext` to verify text in exported PDFs.
Install `poppler-utils` on Ubuntu/Debian, `brew install poppler` on macOS, or
`choco install poppler` on Windows. Run `pdftotext -v` to check that it is on
your PATH before running CTest. Linux CI also installs `xfsprogs` and
`btrfs-progs` to exercise native superblock fixtures. The CLI cancellation test sends
SIGINT on Unix and a targeted Ctrl+Break console event on Windows.
The ext GUI test writes `gui-ext4-qt-test.log` to the build directory as well
as logging to stdout. A failed Windows CI job prints this file and CTest's
`LastTest.log` when available.

The native GitHub Actions workflow builds the CLI and GUI, runs CTest, creates a package, extracts it into a temporary directory, and exercises the installed demo and GUI inspection. The smoke test passes `--output-folder` so the installed GUI stores its manifest in the test directory on every platform. A successful GUI check requires the application to open the shipped ext fixture and produce a readable investigation manifest. Download the packages from the workflow run's artifacts. The workflow runs on pushes, pull requests, and manual dispatch. Check the results for the commit you plan to distribute.

Linux CI enables TSK-backed NTFS inventory and extraction explicitly. Windows and macOS CI exercise the build with TSK disabled, which supports ext recovery and NTFS signature detection. Those archives are unsigned development packages. Signing and notarization require the distributor's credentials.

Windows/macOS runtime bundling uses the [Qt deployment script](https://doc.qt.io/qt-6/qt-generate-deploy-app-script.html). The Debian package discovers linked library dependencies with [CPack's DEB generator](https://cmake.org/cmake/help/latest/cpack_gen/deb.html).
