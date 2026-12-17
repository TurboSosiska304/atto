# atto syscall ABI (authoritative)

This document is the authoritative ABI contract for atto on x86_64. It lists
the syscall numbers implemented by this branch, the argument/struct layouts,
error conventions, known deviations, and the versioning/freeze policy.

`include/atto/syscall_abi.h` is the source of truth for numbers and struct
definitions; this document is the human-readable contract that tests and
release gates reference.

Status: integration branch `dev_contribute`, which contains the 0.5.0
release state plus the merged 0.6.0 prep branches (TLS/apkg/HTTPS,
multiplexing, namespaces/cgroups, debug tooling, ABI/compat suite and the
soak workflow). Items marked **pending** are still absent from this tree.

## ABI versioning and freeze policy

atto uses Linux x86_64 syscall numbers and Linux-compatible layouts for the
implemented subset. The ABI is frozen by policy for 1.0:

- **Syscall numbers**: once documented as implemented, a number keeps its
  meaning. A number is never reused for a different syscall.
- **Arguments and return values**: register/argument order follows Linux
  x86_64 (`rdi,rsi,rdx,r10,r8,r9`; `rax` return). Successful returns are
  non-negative; errors are `-errno` (Linux errno values).
- **Struct layouts**: `struct stat` (144 bytes), `struct timespec` (16),
  `struct timeval` (16), `struct timezone` (8), `struct dirent64` (19-byte
  header + name), `struct pollfd` (8), `struct utsname` (390),
  `struct rusage` (144), `struct winsize` (8), `struct termios` (36),
  and `struct linux_sigaction` (32) keep their Linux x86_64 layouts.
  Adding fields requires a new struct/versioned syscall, never a silent
  layout change.
- **Errno**: kernel returns Linux errno numbers as negative values.
  Unimplemented or intentionally unsupported syscalls/operations return
  `-ENOSYS`. Invalid arguments return `-EINVAL`; bad user pointers return
  `-EFAULT`; missing objects return `-ENOENT`; permission failures return
  `-EACCES`/`-EPERM` as appropriate.
- **Behavior changes**: tightening a previously permissive behavior is allowed
  only when the old behavior was undocumented/unsafe. New features must not
  break documented behavior. Any breaking ABI change before 1.0 requires an
  explicit release note and an ABI version bump note in this document.
- **atto extensions**: private syscalls use the reserved `500+` range and may
  evolve until individually documented as frozen. They must not collide with
  Linux numbers.

### `.ao` (kernel module ABI) versioning

The `.ao` kernel-extension ABI is versioned separately. v1 is specified in
`Documentation/ao-abi.md` (magic `ATMO`, `header_version`/`abi_version`).
Rules:

- A loader rejects unknown `abi_version` with `-EPROTONOSUPPORT` and unknown
  v1 flags/records with `-EINVAL` (fail closed).
- `abi_version` bumps only for incompatible loader/ABI contract changes
  (relocations, symbol resolution, validation rules, entry-point signatures,
  required metadata).
- Module semantic version (`MAJOR.MINOR.PATCH`) follows SemVer; MAJOR bumps
  on incompatible module interface/behavior changes.
- The `.ao` loader is implemented (see `modules.md` and `ao-abi.md`); the
  format is versioned as ABI v1.

### `.apkg` (package format) versioning

The `.apkg` package format is implemented in this integration branch
(`0.6/apkg` + `0.6/pkg-https`; see `apkg.md`). Its ABI/versioning contract,
as fixed by `Documentation/release-0.6.0.md`:

- Format: tar payload + manifest (name, version, dependencies, files, hashes)
  + Ed25519 signature + repository index.
- Manifest format version is explicit; unknown manifest versions are rejected.
- Package/version identity follows SemVer (`name`, `MAJOR.MINOR.PATCH`).
- Signature verification is mandatory unless an explicit development override
  is set; tampered packages/indexes are rejected.
- A format change that breaks old readers requires a manifest/format version
  bump; additive optional fields may be added only when old readers can safely
  ignore them.

## Implemented syscall numbers (this branch)

| Number | Name | Notes |
| --- | --- | --- |
| 0 | `read` | fd-backed read; files, pipes, sockets, devices as implemented. |
| 1 | `write` | fd-backed write. |
| 2 | `open` | Linux flags (`O_CREAT`=0100, `O_TRUNC`=01000, etc.). |
| 3 | `close` | |
| 4 | `stat` | Linux `struct stat` (x86_64, 144 bytes). |
| 5 | `fstat` | |
| 6 | `lstat` | Does not follow the final symlink (`vfs_lstat`). |
| 7 | `poll` | `struct pollfd` list; timeout in ms. |
| 8 | `lseek` | `SEEK_SET/CUR/END` on VFS/block files. |
| 9 | `mmap` | Anonymous private eager; file-backed VFS/block private demand-paged; shared file-backed `-ENOSYS`; `MAP_FIXED` rejected; GPU shared mapping supported for device files. |
| 10 | `mprotect` | Updates page flags / VMA protection for mapped pages. |
| 11 | `munmap` | |
| 12 | `brk` | Simple user heap. |
| 13 | `rt_sigaction` | Handler/flags/restorer/mask; kernel restorer fallback. |
| 14 | `rt_sigprocmask` | `SIG_BLOCK`/`SIG_UNBLOCK`/`SIG_SETMASK`. |
| 15 | `rt_sigreturn` | Restores saved context/mask/FPU state. |
| 16 | `ioctl` | `TCGETS`/`TCSETS*`/`TIOCGPGRP`/`TIOCSPGRP`/`TIOCGWINSZ`/`TIOCSWINSZ` (minimal tty). |
| 19 | `readv` | Scatter read. |
| 20 | `writev` | Gather write. |
| 21 | `access` | Mode check. |
| 22 | `pipe` | |
| 23 | `select` | |
| 24 | `sched_yield` | |
| 26 | `msync` | Validates mapping/range; returns success (no dirty shared file-backed mmap pages in this branch). |
| 32 | `dup` | |
| 33 | `dup2` | |
| 35 | `nanosleep` | |
| 39 | `getpid` | |
| 41 | `socket` | |
| 42 | `connect` | |
| 43 | `accept` | |
| 44 | `sendto` | |
| 45 | `recvfrom` | |
| 46 | `sendmsg` | |
| 47 | `recvmsg` | |
| 48 | `shutdown` | Minimal socket shutdown. |
| 49 | `bind` | |
| 50 | `listen` | |
| 51 | `getsockname` | |
| 52 | `getpeername` | |
| 54 | `setsockopt` | |
| 55 | `getsockopt` | |
| 56 | `clone` | `CLONE_THREAD` thread clone; without it fork-like copy of the address space. |
| 57 | `fork` | |
| 58 | `vfork` | Fork-like path (no parent suspension). |
| 59 | `execve` | |
| 60 | `exit` | |
| 61 | `wait4` | `WNOHANG` supported; `rusage` optional. |
| 62 | `kill` | |
| 63 | `uname` | Linux `struct utsname`. |
| 72 | `fcntl` | `F_DUPFD`/`F_DUPFD_CLOEXEC`/`F_GETFD`/`F_SETFD`/`F_GETFL`/`F_SETFL`. |
| 74 | `fsync` | Calls `vfs_sync()` (writeback path); no per-fd durability contract beyond VFS sync. |
| 76 | `truncate` | |
| 77 | `ftruncate` | |
| 78 | `getdents` | Linux `dirent64` layout over VFS directories. |
| 79 | `getcwd` | |
| 80 | `chdir` | |
| 82 | `rename` | VFS rename; filesystem support depends on backend (ramfs/ext2 as implemented). |
| 83 | `mkdir` | |
| 84 | `rmdir` | Mapped to unlink/remove semantics. |
| 85 | `creat` | |
| 86 | `link` | Hard links (filesystem-dependent). |
| 87 | `unlink` | |
| 88 | `symlink` | |
| 89 | `readlink` | |
| 90 | `chmod` | Mode/permission metadata op (no-op success where not backed). |
| 91 | `fchmod` | Same. |
| 92 | `chown` | Same. |
| 93 | `fchown` | Same. |
| 95 | `umask` | Returns fixed mask (022). |
| 96 | `gettimeofday` | |
| 97 | `getrlimit` | |
| 102 | `getuid` | |
| 104 | `getgid` | |
| 105 | `setuid` | |
| 106 | `setgid` | |
| 107 | `geteuid` | |
| 108 | `getegid` | |
| 109 | `setpgid` | |
| 110 | `getppid` | |
| 111 | `getpgrp` | |
| 112 | `setsid` | |
| 118 | `getresuid` | |
| 120 | `getresgid` | |
| 121 | `getpgid` | |
| 124 | `getsid` | |
| 127 | `rt_sigpending` | |
| 158 | `arch_prctl` | `ARCH_SET_FS`/`ARCH_GET_FS`. |
| 160 | `setrlimit` | |
| 186 | `gettid` | |
| 202 | `futex` | `FUTEX_WAIT`/`FUTEX_WAKE` (private flag accepted). |
| 217 | `getdents64` | Linux `dirent64` layout. |
| 218 | `set_tid_address` | |
| 228 | `clock_gettime` | `CLOCK_REALTIME`/`CLOCK_MONOTONIC`. |
| 229 | `clock_getres` | |
| 230 | `clock_nanosleep` | |
| 231 | `exit_group` | |
| 234 | `tgkill` | Thread-targeted signal delivery. |
| 257 | `openat` | `AT_FDCWD` and absolute paths. |
| 258 | `mkdirat` | |
| 262 | `newfstatat` | `AT_FDCWD`/absolute paths; `AT_SYMLINK_NOFOLLOW`. |
| 263 | `unlinkat` | |
| 264 | `renameat` | |
| 265 | `linkat` | |
| 266 | `symlinkat` | |
| 267 | `readlinkat` | |
| 268 | `fchmodat` | Metadata op (no-op success where not backed). |
| 269 | `faccessat` | |
| 270 | `pselect6` | Delegates to select semantics (signal mask not applied). |
| 271 | `ppoll` | Delegates to poll semantics (signal mask not applied). |
| 273 | `set_robust_list` | Accepted/no-op. |
| 274 | `get_robust_list` | Minimal stub. |
| 292 | `dup3` | |
| 293 | `pipe2` | |
| 302 | `prlimit64` | |
| 318 | `getrandom` | Hardware entropy (`RDSEED`/`RDRAND`); fails closed with `-EIO` when unavailable. |
| 332 | `statx` | Returns `-ENOSYS`. |
| 439 | `faccessat2` | |

## atto private extensions (non-Linux)

Private syscalls are outside the Linux range and are not part of the frozen
Linux ABI contract:

| Number | Name | Notes |
| --- | --- | --- |
| 500 | `atto_dns_resolve` | DNS helper. |
| 501 | `atto_dns_query` | DNS helper. |
| 502 | `atto_dhcp` | DHCP helper. |
| 503 | `atto_wifi` | Wi-Fi control (requires capability). |
| 504 | `atto_dns_resolve6` | DNS AAAA helper. |
| 505 | `atto_dns_query6` | DNS AAAA helper. |
| 506 | `atto_net_inject_ra` | Test/dev RA injection (requires capability). |
| 507 | `atto_capget` | Capability get. |
| 508 | `atto_capset` | Capability set. |
| 509 | `atto_setfcap` | File capability set (requires capability). |

## Struct layouts (Linux x86_64 compatible)

| Struct | Size | Notes |
| --- | ---: | --- |
| `struct linux_stat` | 144 | Linux x86_64 stat layout. |
| `struct linux_timespec` | 16 | `tv_sec` + `tv_nsec` (`int64_t`). |
| `struct linux_timeval` | 16 | `tv_sec` + `tv_usec` (`int64_t`). |
| `struct linux_timezone` | 8 | |
| `struct linux_dirent64` | 19+ | Header 19 bytes; `d_name[]` follows. |
| `struct linux_pollfd` | 8 | |
| `struct linux_utsname` | 390 | Six 65-byte fields. |
| `struct linux_rusage` | 144 | |
| `struct linux_winsize` | 8 | |
| `struct linux_termios` | 36 | Minimal Linux-compatible layout. |
| `struct linux_sigaction` | 32 | `handler/flags/restorer/mask`. |

## Error and errno conventions

- Return value is `0` or a positive value on success, `-errno` on failure.
- Bad user pointers: `-EFAULT`.
- Invalid arguments/flags: `-EINVAL`.
- Missing path/object: `-ENOENT`.
- Unsupported operation/syscall: `-ENOSYS`.
- Permission/capability failure: `-EACCES` or `-EPERM`.
- The kernel must not crash on an unknown syscall number; it returns `-ENOSYS`.

## Known deviations / limits (this branch)

- `signalfd` is not implemented; `epoll`/`eventfd`/`timerfd` are present on
  this integration branch (level-triggered epoll; `EPOLLET`/`EPOLLONESHOT`
  return `-EINVAL`; poll wakeups are tick-based).
- PID/mount/UTS/IPC namespaces and cgroup-like limits are present on this
  integration branch with the simplified semantics in `namespaces.md`
  (no user/network namespaces, proc-only mount).
- User stacks are 128 KiB on this integration branch (`USER_STACK_PAGES=32`,
  raised from 16 KiB because BearSSL/apkg HTTPS paths overflowed the old
  stack); the stack stays inside the ASLR stack window and below the mmap
  region.
- `mmap`: no `MAP_FIXED`; shared file-backed mappings return `-ENOSYS`;
  anonymous shared returns `-ENOSYS`; file-backed private mappings are
  demand-paged.
- `msync`: range/mapping validation only; no dirty shared file-cache flush.
- `fsync`: calls VFS sync globally; not a per-file durability guarantee.
- `ppoll`/`pselect6`: do not apply signal masks.
- `getrandom`: uses RDSEED/RDRAND hardware entropy on this branch and fails
  closed with `-EIO` when unavailable (no deterministic fallback).
- `statx`: returns `-ENOSYS`.
- `chmod/chown` family: metadata success stubs where not fully backed.
- `umask`: fixed 022.
- `rmdir` is mapped to unlink/remove semantics.
- `link`/`linkat`: filesystem-dependent; may return `-ENOSYS` on backends
  without hard-link support.
- Process credentials/job control are minimal but present.
- `vfork` is fork-like (no parent suspension).
- Signal delivery is syscall-return based (see `Documentation/signals.md`).
- No shared memory, no `mremap`.

## 0.6.0 additions merged on this integration branch

The following 0.6.0 features are present on `dev_contribute` (their branch
tests are in CI; see each subsystem doc for limits):

- `epoll_create1/ctl/wait`, `eventfd`, `timerfd`, poll/select fixes, and
  non-blocking `accept`/`shutdown`/`EAGAIN` semantics (`multiplexing.md`).
- PID, mount, UTS, IPC namespaces (`clone`/`unshare`/`setns`), `/proc`
  namespace visibility, and cgroup-like CPU/memory/process-count limits
  (`SYS_atto_cgroup`; `namespaces.md`).
- TLS (BearSSL), `getrandom` hardware entropy, `.apkg` format/tool, and
  HTTPS repository transport (`tls.md`, `apkg.md`).
- Debug image (KASAN-like, lockdep-like, tracepoints, fault injection;
  `debugging.md`) and the long-run soak workflow (`soak.md`).

## Conformance

- `tools/abi-check.sh` boots the image and runs `/bin/abitest`, which checks
  Linux syscall numbers, struct/layout sizes, representative syscall behavior,
  negative `-errno` returns, and `-ENOSYS` for unimplemented syscalls.
- `tools/compat-check.sh` runs the documented Toybox applet subset and BSD
  utilities (dash, fsck_msdosfs) and prints a PASS/FAIL table.
