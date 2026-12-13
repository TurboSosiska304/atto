# fsck_msdosfs

atto ships a port of FreeBSD's `fsck_msdosfs` as a static musl userland binary.
The upstream source is vendored under `userland/fsck_msdosfs/` with its
BSD-2-Clause notices preserved; see `userland/fsck_msdosfs/README.atto` for
provenance and the small local modifications.

## What it is

`fsck_msdosfs` checks and optionally repairs FAT12/16/32 filesystems. The atto
port is built against the atto musl sysroot and runs as a normal Linux-ABI
userland program on atto. It operates on a filesystem image passed as a file or
block device.

## Invocation

```sh
fsck_msdosfs [-p] [-f] [-n] [-y] [-M] filesystem ...
```

Supported options (upstream meaning preserved):

- `-n`: check only / assume "no" to repairs. The filesystem is opened read-only.
- `-y`: assume "yes" to repairs.
- `-p`: preen mode (non-interactive; only safe fixes).
- `-f`: force check even if the filesystem is marked clean.
- `-M`: disable `mmap()` and use plain reads.

atto test usage examples:

```sh
fsck_msdosfs -n /dev/sda
fsck_msdosfs -n /mnt/image.fat
fsck_msdosfs -y /dev/sdb
```

## Exit codes

The port keeps the upstream exit behavior:

- `0`: filesystem is clean or was repaired successfully (no fatal/unrecovered
  error remains).
- `8`: check failed, filesystem could not be opened/read, or unrecovered errors
  remain (including check-only mode when a problem is found).

## Supported checks/repairs

The upstream FreeBSD logic is used unchanged for the actual checks. In practice
this covers:

- boot sector / BPB validation and FSInfo checks;
- FAT consistency checks (invalid/out-of-range clusters, cross links, truncation
  on bad chains);
- directory structure checks (dot entries, sizes, invalid cluster references,
  long/short name records);
- lost cluster chain detection and reconnect/clear handling;
- FAT/FSInfo updates when repairs are applied.

`-n` reports problems and exits non-zero when an unrepaired problem remains.
`-y` applies the offered repair.

## Limitations / deliberate omissions

- Only the functionality present in FreeBSD `fsck_msdosfs` is available; atto
  does not add new repair policies.
- The binary is built as a static musl program; no dynamic loader is required.
- atto currently caps read/write syscalls at 4096 bytes per call; the port
  includes a small userland compat wrapper that loops reads/writes so large
  fsck buffers work. This is documented in
  `userland/fsck_msdosfs/README.atto`.
- atto does not implement `pread`/`pwrite`; the upstream `cleardirty()` path was
  changed to `lseek()`+`read()`/`write()`.
- `mmap()` is attempted by upstream code but may be unavailable on atto; the
  tool falls back to normal reads.
- Not provided: automatic boot-time fsck, journaled recovery, exFAT, or a
  write-capable filesystem repair framework beyond this tool.
- The port is validated with the atto FAT32 images used by tests; it is not a
  full replacement for host `fsck.fat`/`dosfsck` feature parity.
