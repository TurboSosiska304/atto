# Toybox (third-party proof, 0.5.0)

Toybox is vendored as a 0BSD third-party userland program to prove that atto
can build and run a mostly unmodified POSIX/Linux command-line toolbox against
its musl libc/sysroot.

Upstream: <https://github.com/landley/toybox> (0.8.12,
`7eaddbdb9c1712801ddf131ed79ead0c981ffcb1`). The source is imported under
`userland/toybox/` and keeps its original 0BSD license (`userland/toybox/LICENSE`,
`LICENSES/0BSD.txt`).

## Build

Toybox is built as a static x86_64 Linux multicall binary against the atto
musl sysroot:

```sh
./tools/build-musl.sh userland/musl build/musl-build build/musl-sysroot
./tools/build-toybox.sh userland/toybox build/toybox-build build/musl-sysroot clang
```

`tools/build-toybox.sh` copies the vendored source into the build directory
(Toybox's make build is in-tree), installs the committed `atto.config` as
`.config`, and compiles with `-DATTO_TEST_MODE`.

Toybox's Kconfig implementation is derived from Linux and is GPL-2.0, so it is
not vendored: `userland/toybox/kconfig/` keeps only inert Makefile/documentation
and the configured applet set lives in `userland/toybox/atto.config`. Changing
the applet set means regenerating that file with upstream Kconfig outside this
repository and committing the result.

The build links through a small generated compiler wrapper that adds
`-nostdlib` with the musl sysroot's `crt1.o`, `crti.o`, `libc.a` and `crtn.o`.
This keeps the binary on atto's ABI and avoids depending on the host GCC
runtime (`crtbeginT.o`, `-lgcc`), which minimal CI images do not provide.

The CMake build produces `build/<preset>/toybox-build/toybox.elf` and installs
it into the initramfs as `/bin/toybox`.

## Applet selection

The minimal config enables the multicall Toybox binary and these applets:

`basename cat chmod cp cut dirname echo env false find grep head ls mkdir mv
printf pwd rm rmdir seq sh sleep sort tail tee test touch true tr uniq wc
xargs yes`

The QEMU smoke check (`tools/toybox-check.sh`) exercises the required 0.5.0
subset: `echo`, `cat`, `ls`, `mkdir`, `rm`, `cp`, `mv`, `wc`, `head`, `tail`,
`sleep`, `true`/`false`, and Toybox `sh -c`. It runs them on an ext2 disk and
verifies the written result on the host with `e2fsck`/`debugfs`.

Applets outside that exercised subset are built but not runtime-certified on
atto. They may hit missing syscalls or missing Linux `/proc`/`/sys` semantics;
such cases are gaps to report, not silent success.

## Test mode

Toybox is built with `-DATTO_TEST_MODE` and supports a runtime switch:

```sh
ATTO_TEST=1 toybox ...
```

When `ATTO_TEST` is set to a non-zero value, the small local shim in
`lib/xwrap.c`/`lib/portability.c` relaxes Linux-specific assumptions that are
not appropriate for atto's minimal environment:

- missing `/dev/tty` can fall back to stdio for simple open cases;
- missing `/proc` and `/sys` paths are tolerated in `xopen_stdio`/`xaccess`
  instead of being treated as fatal Linux-environment requirements.

This is a documented test aid for running a selected subset of mostly
unmodified third-party programs. It is **not** a promise of Linux
compatibility, not a general `/proc`/`/sys` emulation layer, and not a claim
that arbitrary Toybox applets work on atto.

## Local source changes

Upstream Toybox sources are kept unchanged except for the narrow test-mode shim
listed in `userland/toybox/README.atto`. No GPL code is imported.

## Known defect found during bring-up

The first version of the test captured every applet output with shell command
substitution (`x=$(toybox head ...)`). After several such commands, dash (the
static musl shell) faulted in `listvars` while reading a variable whose page
lived at `0x10000000a8`, an mmap-backed heap page. The page was gone even
though the applet had succeeded, so this is not a Toybox crash.

The check now writes applet output to files and uses pipelines for comparison,
which exercises the same applets without the fragile shell-variable path and
passes. A small standalone `mmap + fork + child munmap/exec` experiment did not
reproduce the page loss, so the root cause is still open: dash/musl allocator
lifetime, or a kernel fork/exec/mmap interaction. It is tracked as a POSIX
defect for 0.6.0/0.7.0, not hidden as a Toybox gap.

## Deviations / gaps

- The exercised subset is intentionally small. Many Toybox applets need Linux
  features atto does not provide (complete `/proc`, `/sys`, `tty`/job control
  details, `xattr`, `inotify`, namespaces, advanced sockets, etc.).
- Toybox `sh` is built and the basic `sh -c` case is checked, but it is not the
  system shell; atto keeps dash as `/bin/sh`.
- `ps`, `top`, `mount`, `dmesg`, `id`, and similar Linux-system applets are not
  enabled/claimed because they depend on missing kernel interfaces.
- File mode/owner semantics are limited by atto's current VFS/ext2 behavior.
- `cp` now works: Linux `struct stat` receives real `st_dev`/`st_ino` values
  from the VFS and filesystems instead of zeros.
- `mv` now works on ramfs: `rename`/`renameat` are implemented at the VFS
  level and ramfs provides the operation. ext2 and FAT32 still return
  `-ENOSYS` for `rename`, so cross-directory moves on those filesystems remain
  a 0.6.0 POSIX item; the Toybox check exercises the ramfs path and keeps the
  ext2 write check separate.
- No `/dev/tty`, `/proc`, or `/sys` compatibility is provided by the kernel;
  the Toybox test mode only softens a few userspace failure paths.

If an applet needs a kernel syscall or Linux behaviour atto lacks, the correct
outcome is to skip/record the gap. The check script fails on missing markers or
QEMU panic.
