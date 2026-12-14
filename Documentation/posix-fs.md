# POSIX filesystem operations

This document describes the 0.5.0 POSIX filesystem work on the Toybox branch:
`rename`/`renameat` for ext2 and FAT32, and `truncate`/`ftruncate` for ext2,
FAT32 and ramfs.

## VFS

- `struct vfs_ops` gained `rename(old_dir, old_name, new_dir, new_name)` and
  `truncate(node, size)`.
- `vfs_rename()` resolves both paths, rejects mount roots and the VFS root,
  rejects cross-filesystem renames with `-EXDEV`, and dispatches to the owning
  filesystem.
- `vfs_truncate()` rejects directories (`-EISDIR`), non-regular nodes, read-only
  nodes and filesystems without a truncate operation.
- Syscalls: `rename`/`renameat` are wired to `vfs_rename()` (only `AT_FDCWD` is
  accepted for `renameat`). `truncate`/`ftruncate` validate negative lengths as
  `-EINVAL` and dispatch to `vfs_truncate()`.
- libc wrappers: `rename()`, `truncate()`, `ftruncate()`.

## ext2

- Rename supports same-directory rename and moves between directories on the
  same mounted ext2 filesystem.
- Replacing an existing regular-file target removes the target entry and frees
  its blocks/inode when the link count reaches zero.
- Replacing an existing directory target is allowed only when the target is
  empty; a non-empty directory target returns `-ENOTEMPTY`.
- Replacing a directory with a non-directory returns `-ENOTDIR`; replacing a
  non-directory with a directory returns `-EISDIR`.
- When a directory is moved across parents, the moved directory's `..` entry is
  updated and the old/new parent link counts are adjusted.
- `.` and `..` cannot be renamed.
- Truncate shrinks by zeroing the tail of the kept block, freeing removed data
  blocks, clearing block pointers and freeing now-empty indirect blocks. It
  grows by zero-filling the new range (including holes) and updating the inode
  size/mtime/ctime.
- Limits: no cross-directory cycle check beyond the VFS mount/root guards, no
  journaling/crash atomicity, and the implementation is intended for the small
  QEMU test images.

## FAT32

- Rename supports same-directory rename and moves between directories on the
  same mounted FAT32 volume.
- VFAT long-name entries are removed for the old name and regenerated for the
  new name; the short alias is regenerated for the destination directory.
- The renamed entry preserves first cluster, size, attributes and DOS
  create/write/access timestamps.
- Replacing an existing regular-file target removes its directory entries and
  frees its cluster chain. Replacing a directory target is allowed only when
  the target directory is empty.
- When a directory is moved across parents, the moved directory's `..` entry is
  updated to the new parent cluster (or 0 for the volume root).
- Truncate shrinks by trimming the FAT cluster chain, updating the last kept
  cluster to EOC, and zeroing the tail bytes in the kept cluster. It grows by
  allocating/extending clusters and zero-filling the new range. The directory
  entry size/cluster/write metadata is synced.
- Limits: no case-folding beyond the existing FAT name comparison, no
  fsck/repair, no journaling/power-fail atomicity, and FAT12/16/exFAT remain out
  of scope.

## ramfs

- ramfs already supported rename; it now also supports truncate for
  completeness in the VFS layer.

## Tests

- `user/posixfs.c` + `tools/posix-fs-check.sh` exercise ext2 and FAT32:
  create, rename within a directory, move across directories, replace a file,
  truncate smaller and larger, verify content and sizes. Host checks run
  `e2fsck -fn`/`debugfs` for ext2 and `fsck.fat -n`/`mtools` for FAT32.
- Negative cases: cross-device rename (`EXDEV`), rename over a non-empty
  directory, truncate on a directory (`EISDIR`), and rename a directory over a
  non-directory.

## Remaining gaps

- No symlink/readlink.
- No hard links.
- No cross-filesystem move/copy fallback in the kernel (VFS returns `EXDEV`).
- No directory cycle detection for ext2 rename.
- No crash-consistent rename/truncate journaling.
- `renameat` only supports `AT_FDCWD` for both directory fds.
