# FileRelic GUI

The Qt desktop application and the CLI link the same `filerelic_core` library.
The GUI calls `filerelic::inspect_image()` directly on a worker thread; it does
not start the CLI. Result cards are drawn from the `ReportSection`s that
the core builds in `InspectionReport::sections` (the same ones the CLI prints). The optional Advanced view shows the scanner's step trace, which is
a log only: no card reads it.

## What it does

- Lets the user choose a disk image (`.raw`, `.img`, `.dd`, `.dmg`, or any file).
- Inspects the image through the shared read-only core API.
- Draws the core's plain-language `ReportSection`s as cards (green = good, amber = warning, red = problem) with label/value rows.
- "Show technical details" re-renders the same report with sector numbers, IDs and features.
- `filerelic-gui <image>` opens and inspects an image immediately. Pass
  `--output-folder <directory>` to choose the destination before inspection.
- Automatically saves a versioned JSON investigation manifest after inspection, including failed inspections and their diagnostics.
- Browses and extracts allocated files and folders on ext2/3/4 and TSK-enabled NTFS. Deleted-name listing and recovery are ext-only. NTFS compressed, encrypted, reparse-point, and alternate-stream reads are refused with an explanation.
- Lists every non-container partition in the selector, including unsupported ones; the user can choose them and sees why browsing is unavailable. Only valid ext2/3/4 and TSK-readable NTFS partitions are browsable.
- Uses the same readable foreground colors for field labels (including “Partition”) instead of allowing the desktop theme's default black text.
- Records each extraction's status, output path, byte count, SHA-256, and notes in the same manifest.
- Uses a dark theme and stacks output-folder, case-report, and PDF actions so their labels fit at 800×600.
- Shows determinate byte progress during file extraction when size is known, and supports cooperative cancellation via `StopFlag` and the Cancel button.
- Still offers manual manifest export as a separate copy.
- Loads folder/deleted-name results asynchronously so large images do not freeze the window while browsing.
- Uses a resizable two-pane workspace, scrollable controls/results, clear success/warning/error colors, keyboard focus states, and Ctrl+O/F5 shortcuts.
- Styles all candidate-list states explicitly (normal, alternating, selected, and informational/disabled rows) so system-default white rows do not break dark-theme readability; the list expands to use the available panel space.
- Runs inspection, extraction, manifest writing, and candidate reads off the UI thread so the window stays responsive.

The GUI writes reports and recovered files only to the selected output directory, never
to the image. Deleted-name entries are candidates, not promises of successful recovery.

## Build

The GUI is part of the single root build. If Qt 6 (Widgets + Concurrent) is
installed, it is built automatically; otherwise only the CLI is built.

```bash
cmake -S . -B build
cmake --build build
./build/filerelic --help
./build/gui/filerelic-gui
```

Ubuntu 22.04/24.04 needs: `sudo apt install qt6-base-dev`.
Skip the GUI explicitly with `cmake -S . -B build -DFILERELIC_BUILD_GUI=OFF`.

The NTFS offscreen test uses a disposable fixture and output folder. It checks
the extracted bytes, the automatically saved manifest, and the PDF text.
