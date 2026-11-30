# FileRelic professor demo

Run from the repository root on Linux with CMake, a C++17 compiler, Qt 6
development packages, Python 3, e2fsprogs, and `sha256sum`. Start with a fresh
`build/` directory. Keep the first terminal open and use a second terminal
in the same repository for the hash check.

| Step | Run or click | What appears | Say |
| --- | --- | --- | --- |
| 1 | `cmake -S . -B build -DFILERELIC_REQUIRE_GUI=ON` then `cmake --build build -j4` | CMake builds the core, CLI, and GUI. | “The CLI and GUI use the same C++ inspection and recovery code.” |
| 2 | `python3 tools/create_deleted_fixture.py 1024` then `mktemp -d /tmp/filerelic-demo.XXXXXX` | The generator prints fixture hashes and the second command prints a fresh output path. | “This is a controlled fixture with known data and deliberately reused blocks.” |
| 3 | `./build/gui/filerelic-gui testdata/deleted-fixture-1024.raw` | The image is inspected automatically and the summary identifies an ext4 partition. | “FileRelic opens the image read-only.” |
| 4 | Click **Choose output folder**, enter the path printed by `mktemp`, and confirm. In **Files and recovery candidates**, use the ext4 partition and enter `/deleted-demo` in the path box, then click **Go**. Scroll the left pane if needed. | The folder lists live entries, including `keep.txt`. | “This view shows the live directory entries before we search for deleted names.” |
| 5 | Tick **Include deleted names**. | Deleted candidates include `intact.bin` and `overwritten.bin`. | “A deleted name is a candidate and tells us little by itself about the remaining bytes.” |
| 6 | Select `intact.bin`, click **Extract selected**, and wait for the result. Repeat for `overwritten.bin`. | The result cards show **COMPLETE** and **PARTIAL**, respectively, with a SHA-256 for each output. | “The partial recovery zero-fills reused blocks, and the complete status describes the bytes read from the recorded free blocks.” |
| 7 | In the second terminal, run `read -r demo_out` and paste the path from step 2. Run `sha256sum "$demo_out/intact.bin" "$demo_out/overwritten.bin.partial"`. | Both hashes match the corresponding result cards. The intact hash matches the fixture generator, and the partial hash differs from its source hash. | “These hashes identify the files written in this run.” |
| 8 | Click **Export PDF report**, save as `demo-case.pdf` in the chosen output folder, then acknowledge the confirmation. Open the saved PDF and find the two recovery actions. | The PDF records the image, both recovery statuses, and output hashes. | “The report records what was read and gives the reviewer hashes to check.” |

## Optional NTFS step

With TSK 4.11.1+ and ntfs-3g installed, run
`python3 tools/create_ntfs_fixture.py` from the repository root, then
`./build/gui/filerelic-gui testdata/ntfs-generated/ntfs-fixture.raw`.
Open the NTFS partition, browse to `/nested`, choose a fresh output folder, and
extract `café notes.txt`. The result is COMPLETE with a SHA-256. Say “This reads
the unnamed data of an allocated NTFS file through the same read-only image
interface.” The generator requires that `testdata/ntfs-generated` is absent.

## Not supported yet

- NTFS deleted entries, compressed files, EFS, reparse points, and alternate data
  streams are unsupported. Without TSK, FileRelic detects the NTFS signature.
- APFS, XFS, and Btrfs are signature detection only.
- The GUI is dark-theme only. Extraction shows byte progress when the size is
  known and supports cooperative cancellation.
