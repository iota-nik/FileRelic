# Filesystem adapter boundary

Status: **implemented for allocated NTFS inventory.** TSK remains private to
`src/ntfs_adapter.cpp`; public result models and UI code use FileRelic types.

## What exists today

`ReadOnlySource` (`src/image_source.h`) is the one way to read image bytes. The
ext reader already takes a source plus a partition start offset, which is the
shape every adapter needs. It also already implements `list_allocated`,
`read_file_content` and `list_deleted_metadata` for ext2/3/4 (`ExtVolume::list_deleted`,
statuses in `DeletedStatus`) and a deleted-content read (`recover_deleted_content`: bitmap-checked,
zero-fills reused blocks, PARTIAL status, journal fallback). That is a working reference for what an
adapter must report for deleted entries: name evidence plus an honest status, and a recovery result
that separates "bytes read" from "proven original".

## Implemented NTFS capability

`inventory_ntfs(ReadOnlySource&, start, length, DirectoryListing&, error)` opens
TSK through its external-image callback. The callback translates partition-relative
TSK offsets to bounded `ReadOnlySource` reads; TSK never opens the image path.
Allocated entries are recursively collected up to 100,000 records. Each record
retains its full 64-bit MFT address, NTFS sequence number, path, type, and size.

The core adapter can also read an allocated file's unnamed data in bounded
chunks by path or by MFT address and sequence. It reports progress, honors the
stop flag, and refuses compressed, encrypted, and reparse-point entries and
explicit alternate stream requests.

## Rules

1. Adapters read only through `ReadOnlySource` (TSK needs a custom `TSK_IMG_INFO`
   backed by it, so it never opens the path itself).
2. TSK headers and types stay inside `src/ntfs_adapter.cpp`.
3. Each adapter maps into FileRelic structs; unknown stays unknown.
4. NTFS operations require allocated metadata. Deleted metadata and recovery
   are outside the current adapter contract.
5. Warnings and limitations go into the report, never silently dropped.

## Deferred work

- Does the ext reader become a "builtin" adapter, or stay a teaching fixture reader?
- Callback vs. vector for large directory listings?
- NTFS path browsing and file-content access require additional adapter APIs and fixtures.

The adapter was validated against TSK 4.11.1. CMake discovers TSK through pkg-config
and requires 4.11.1 or newer. See `docs/TSK_FINDINGS.md` for dependency and license
considerations.
