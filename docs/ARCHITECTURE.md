# FileRelic Architecture: Current Stage

```text
Command-line interface ─┐
                        ├─ InspectionReport ← inspect_image()
Desktop GUI ────────────┘                          │
                                      ┌────────────┴─────────────┐
                                      │  partition_scanner       │ MBR / EBR / GPT
                                      │  filesystem_probe        │ signatures + dispatch
                                      │  ext_reader              │ ext metadata/content
                                      │  ntfs_adapter            │ TSK allocated inventory and content
                                      └────────────┬─────────────┘
                                                   ▼
                                      ReadOnlySource (FileImageSource)
```

Dependencies point inward: the CLI and GUI know only `image_inspector.h`; the
scanners know `ReadOnlySource` and the report types; nothing reads a file path
except `FileImageSource`.

## Source files (`src/`)

| File | Responsibility |
| --- | --- |
| `image_source.*` | `ReadOnlySource` interface and `FileImageSource`. Every read is bounds- and overflow-checked, capped at 16 MiB, and there is no write method. |
| `byte_utils.h` | Little-endian readers and CRC-32. |
| `scan_context.h` | Internal: the source plus the report being filled, and `trace()`. |
| `partition_scanner.*` | MBR, extended MBR (EBR chain, logical partitions numbered from 5), GPT with CRC checks. |
| `filesystem_probe.*` | Signature detection for NTFS, APFS, XFS, ext-family, Btrfs. A signature is evidence, not support. |
| `ntfs_adapter.*` | Optional TSK backend that reads only through a bounded external-image callback and inventories allocated NTFS paths and streams unnamed file data in bounded chunks. Deleted NTFS recovery is unsupported. |
| `sha256.*` | Streaming SHA-256 (verified against hashlib/sha256sum on boundary sizes and a 5 MiB file). |
| `volume_access.*` | High-level `list_path`, `list_deleted_path`, `read_file`, `extract_file`, `extract_directory` and deleted-file recovery: pick the partition, open the ext or NTFS volume, stream/hash/extract. Supports `StopFlag` cancellation and `ProgressCallback`. |
| `volume_metadata.*` | Shared superblock/volume metadata helpers. |
| `ext_reader.*` | `ExtVolume`: ext2/3/4 reader. Superblock, 32/64-bit group descriptors, inodes in any group, ext4 extent trees, ext2/3 block maps (direct + indirect), directory scan, path lookup, file-content streaming (holes and unwritten extents read as zeros; hole total capped at 1 GiB; overlapping extents rejected). Supports inline regular files and fast symlinks stored directly in the inode (not inline-directory traversal or full symlink traversal). Also lists deleted directory names, scans orphan inodes, and recovers deleted regular files from inode mappings or read-only journal copies. Reused data blocks are zero-filled and reported PARTIAL; journal contents are searched, never replayed. External journals, encryption, fast-commit areas, and broader deleted directory/symlink recovery remain unsupported. |
| `report_format.*` | Plain-language wording helpers shared by every interface: human sizes ("1.0 MiB"), partition-type names, filesystem descriptions, file/folder wording. Change wording here, once. |
| `report_sections.*` | `build_sections()`: turns the typed results into `ReportSection`s (title, `Severity`, one-sentence summary, label/value `ReportRow`s, notes). |
| `report_text.cpp` | `render_report()`: draws the sections as terminal text. Technical rows, `(detail)` text and the step trace appear only with `-v`. |
| `image_inspector.*` | `inspect_image()` (scan, then `build_sections`) and `render_trace()`. |
| `cli_main.cpp` | CLI argument handling and `demo`. |
| `case_manifest.*` | Writes schema-versioned JSON from inspection results and GUI extraction action records. The GUI saves it automatically after inspection and updates it after each extraction. |

## Report model

**One wording, two renderers.** The core builds human-readable `ReportSection`s once.
The CLI prints them as text (`report_text.cpp`); the GUI draws each as a card
coloured by `Severity` (`gui/main_window.cpp`). Neither interface parses or
re-words anything. `ReportRow::technical` rows (sector numbers, volume IDs,
features) and `ReportRow::detail` are hidden by default: `-v` in the CLI, the
"Show technical details" checkbox in the GUI. `ls`/`cat`/`extract` use the same
size and file/folder wording (`ls -v` adds inode numbers).

`InspectionReport` holds typed partition records, `FileSystemInfo` (including
`limitations` and a `DirectoryListing` of `DirectoryEntryInfo` / `InodeInfo` / `ExtentInfo`),
warnings, diagnostics and presentation sections. Unknown values stay explicit
(`std::optional`, empty strings, `limitation` text) rather than becoming zero.

`report.trace` is a step log for `filerelic inspect --verbose` and the GUI
Advanced view. Results are never recovered from it.

The GUI's inspection, candidate listing, extraction, and manifest writing run on
worker threads. The workspace is a resizable two-pane layout. File extraction
reports determinate byte progress when size is known, and cooperative cancellation
is supported via `StopFlag` (`tests/cancellation_test.cpp`).

## Build

One root `CMakeLists.txt` builds `filerelic_core`, the `filerelic` CLI, and, when
Qt 6 is found, `gui/filerelic-gui`. TSK is optional and discovered through
pkg-config (version 4.11.1+); builds without it retain ext support but cannot
read NTFS files. See [../gui/README.md](../gui/README.md).

```bash
cmake -S . -B build && cmake --build build
./build/filerelic inspect testdata/practice-fs-ext4.raw
./build/filerelic inspect --verbose testdata/practice-fs-ext4.raw
```

## CLI conventions

Shape: `filerelic <command> [options] [arguments]`. `ls --deleted` (`-d`) lists deleted names in one directory; `cat`/`extract` accept `--deleted` (path = folder + deleted name) and `--inode N` to pick one of several same-named entries. Commands: `inspect`, `ls`, `cat`, `extract`,
`demo`, `version`, `help`. Every command accepts `-h/--help`. Results go to stdout;
usage errors and failed operations go to stderr. Exit codes: 0 success,
1 operation failed (e.g. unreadable image), 2 usage error. New commands should follow the same rules. `cat` writes file bytes to stdout and its Result/Size/SHA-256 lines to stderr. `inspect-image` is a
deprecated alias for `inspect`.

## Next boundary

Real-image validation: `tools/create_real_ext4_fixture.py` and `tools/verify_real_ext4.py` (compare with `debugfs`). Deleted-file cases: `tools/create_deleted_fixture.py` (journal-recovery and reused-block fixtures with known SHA-256 values).

File extraction writes into a private staging directory on the destination
filesystem. Publishing uses an atomic hard link so concurrent writers cannot
replace an existing file. Incomplete reads are published with a `.partial` suffix.

See [ADAPTER_CONTRACT.md](ADAPTER_CONTRACT.md) for the implemented TSK adapter
boundary and its current NTFS read limits.
