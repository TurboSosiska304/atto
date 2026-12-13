# Security notes

## Process capabilities

atto tracks 64-bit effective, permitted and inheritable capability sets per
process (`struct atto_cap_set` in kernel, `include/atto/capability.h`).

- Root (`uid 0`) starts with the full capability set (`ATTO_CAP_ALL`).
- `setuid` to a non-root uid requires `CAP_SETUID` and clears effective,
  permitted and inheritable sets. This is the documented compatibility path
  for the existing root-to-user shell drop.
- `setgid` to a non-root gid while non-root requires `CAP_SETGID` and clears
  the capability sets.
- `kill`/`tgkill` require the same uid or `CAP_KILL`.
- VFS permission bypass uses `CAP_DAC_OVERRIDE` (and `CAP_DAC_READ_SEARCH` for
  read/search). Root compatibility is preserved because root starts with the
  full set.
- Debug network syscalls (`atto_net_inject_ra`, `atto_wifi`) require
  `CAP_NET_ADMIN`.

atto exposes private syscalls for tests: `atto_capget`/`atto_capset` and
`atto_setfcap`.

## File capabilities

atto VFS has no extended attributes. File capabilities are stored in a small
in-memory side table keyed by absolute path and installed with
`SYS_atto_setfcap` (requires `CAP_SYS_ADMIN`). The table is not persistent on
disk and is not an xattr implementation.

On `execve`, the kernel computes:

- `P' = (F_permitted & bounding) | (P_inheritable & F_inheritable)`
- `I' = P_inheritable`
- `E' = P'` when the file capability effective bit is set, else `0`

If no file capability entry exists, the process permitted/inheritable sets are
preserved (bounding-masked) and effective becomes the new permitted set. This
keeps existing root behavior unchanged.

## rlimits

Supported: `RLIMIT_CPU`, `RLIMIT_AS`, `RLIMIT_NOFILE`, `RLIMIT_NPROC`.
`getrlimit`, `setrlimit` and `prlimit64` are implemented (pid 0/current only).

Defaults:

- `RLIMIT_NOFILE`: soft=hard=`TASK_MAX_FDS` (16)
- `RLIMIT_NPROC`: soft=64, hard=128
- `RLIMIT_AS`: infinity
- `RLIMIT_CPU`: infinity

Enforcement:

- `RLIMIT_NOFILE`: checked in fd allocation and dup.
- `RLIMIT_NPROC`: checked before fork/clone that creates a new process.
- `RLIMIT_AS`: checked on brk growth and mmap reservations (approximate).
- `RLIMIT_CPU`: scheduler tick accounting; SIGKILL is queued when the limit is
  exceeded.

Raising a hard limit requires `CAP_SYS_RESOURCE`.

## Hardening

- Kernel is built with `-fstack-protector-strong`; `__stack_chk_fail` panics.
- Kernel stack guard pages are not implemented (kernel stacks are HHDM-backed
  contiguous allocations). This is a known gap.
- W^X: the atto paging helpers do not currently set an explicit NX bit on
  kernel mappings (`PAGING_NO_EXECUTE` is used for user mappings). Initial
  kernel mapping protections come from Limine; tightening kernel map helpers is
  a follow-up gap.
- User-copy audit: syscall argument copies use `valid_user_pointer` /
  `copy_user_string` / `copy_from_user` / `copy_to_user`. Fixed gaps: clone
  child/parent tid pointer range-end checks and clear_child_tid range-end check
  in thread exit. Remaining gap: some kernel-side user memory accesses (notably
  futex word reads and tid writes) are bounds-checked but not page-fault-safe
  against unmapped user pages.
