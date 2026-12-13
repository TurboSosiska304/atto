# FAT32

atto includes a small read-write FAT32 driver for block devices (disks and
partitions). It is selected by `fs_mount_auto()` and is mounted at `/mnt`
when a probed block device contains a valid FAT32 volume.

## On-disk structures

- FAT32 BIOS Parameter Block (BPB) at sector 0 of the volume.
- FAT32 only: volumes with a FAT12/16 cluster count are rejected with a clear
  log message.
- FSInfo sector is read when present and valid; free-cluster count and next
  free hint are updated on sync when FSInfo is available.
- Both FAT copies are updated on allocation/free (FAT mirroring).
- Cluster chains are followed through the FAT; end-of-chain is `>= 0x0FFFFFF8`.

## Validation

- Boot signature `0xAA55` is required.
- Bytes-per-sector must be 512/1024/2048/4096 and match the block device
  sector size when reported.
- Sectors-per-cluster must be a non-zero power of two and cluster size must
  be <= 64 KiB.
- Root entry count and FAT16 sectors-per-FAT must be zero (FAT32 layout).
- FAT count must be 1 or 2; reserved/FAT/total sector counts are sanity
  checked.
- Root cluster must be inside the data area.
- FAT[0]/FAT[1] media/EOC entries are validated.
- Cluster numbers are range-checked before use; invalid/out-of-range chain
  values return errors. Chain walks are bounded to prevent infinite loops.

## Operations

- Probe and mount through `struct fs_driver fat32_fs_driver`.
- Directory lookup, readdir (`getdents64`), stat.
- Create regular files and directories.
- Read and write files (cluster allocation on write).
- Truncate on overwrite is not a separate VFS operation; file size grows on
  write and directory entries are updated.
- Unlink regular files and remove empty directories.
- `.` and `..` entries are created for new directories (`..` points to the
  parent cluster, or 0 for the root).
- 8.3 short names are generated for all names; VFAT long name (LFN) entries
  are written when needed and are parsed on lookup/readdir.
- Timestamps (create/write/access date/time) are written from the RTC when
  available.
- `sync` updates the directory entry for the node and writes FSInfo.

## Locking and integration

- The driver uses the VFS lock for name operations as provided by the VFS
  layer (same model as ext2).
- Block I/O goes through `block_read_bytes()` / `block_write_bytes()`.
- The mounted volume is exposed as normal VFS nodes under `/mnt`.

## Not implemented

- FAT12/16, exFAT, NTFS.
- Long filename case-folding beyond ASCII.
- Permissions/ownership (FAT has no Unix mode bits; VFS reports defaults).
- Hard links, symlinks, rename, truncate syscall/op, fsck/repair.
- Bad-cluster remapping/defragmentation.
- Journaling or power-fail atomicity guarantees.
- Non-512-byte device sector sizes are untested beyond BPB validation.

## Test coverage

`tools/fat32-check.sh` builds a 64 MiB MBR disk image with a FAT32 partition
(`mkfs.fat`), seeds files with `mtools` (including a long filename), boots
atto in QEMU, runs `fat32test`, and checks:

- kernel markers: mount, `fat32 seed ok`, `fat32 write ok`, `fat32 dir ok`,
  `fat32 unlink ok`, `fat32test: all ok`, and clean halt;
- no `PANIC:` in the positive run;
- host-side `fsck.fat -n` has no bad/corrupt/error report;
- atto-written `HELLO.TXT` content is readable with `mtype`;
- pre-seeded long filename remains readable after atto writes.

Negative checks:

- corrupted BPB (invalid sectors-per-cluster) is rejected and does not panic;
- corrupted FAT entry pointing outside the volume does not panic;
- a FAT cluster loop does not panic.
