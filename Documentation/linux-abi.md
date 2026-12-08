# Linux x86_64 syscall ABI (v0.2.0 work)

atto userland uses Linux x86_64 syscall numbers and Linux-compatible
argument/struct layouts for the implemented calls. The historical atto
numbering is removed; all user programs are rebuilt from source.

## Implemented syscall numbers

| Number | Name | Notes |
| --- | --- | --- |
| 0 | read | |
| 1 | write | |
| 2 | open | Linux flags (`O_CREAT`=0100 etc.) |
| 3 | close | |
| 4 | stat | Linux `struct stat` (x86_64) |
| 5 | fstat | |
| 6 | lstat | Same as stat (no symlinks) |
| 7 | poll | |
| 8 | lseek | SEEK_SET/CUR/END on VFS/block files |
| 9 | mmap | Anonymous `MAP_PRIVATE|MAP_ANONYMOUS` only; file-backed returns `-ENODEV` |
| 10 | mprotect | Page flag update for mapped pages |
| 11 | munmap | |
| 12 | brk | Simple user heap |
| 13 | rt_sigaction | Handler/flags/restorer/mask; kernel restorer fallback |
| 14 | rt_sigprocmask | SIG_BLOCK/SIG_UNBLOCK/SIG_SETMASK |
| 15 | rt_sigreturn | Restores rt_sigframe context/mask/FPU state |
| 16 | ioctl | `TCGETS`/`TCSETS*`/`TIOCGWINSZ` |
| 21 | access | Existence/permission check |
| 22 | pipe | |
| 23 | select | |
| 24 | sched_yield | |
| 32 | dup | |
| 33 | dup2 | |
| 35 | nanosleep | |
| 39 | getpid | |
| 41 | socket | |
| 42 | connect | |
| 43 | accept | |
| 44 | sendto | |
| 45 | recvfrom | |
| 48 | shutdown | Minimal |
| 49 | bind | |
| 50 | listen | |
| 51 | getsockname | |
| 52 | getpeername | |
| 54 | setsockopt | |
| 55 | getsockopt | |
| 56 | clone | Thread clone with `CLONE_THREAD`; without it, fork-like copy of the address space |
| 57 | fork | |
| 58 | vfork | Same fork-like path; no parent suspension |
| 59 | execve | |
| 60 | exit | |
| 61 | wait4 | `WNOHANG` supported |
| 62 | kill | |
| 63 | uname | |
| 72 | fcntl | `F_DUPFD`/`F_DUPFD_CLOEXEC`/`F_GETFD`/`F_SETFD`/`F_GETFL`/`F_SETFL` |
| 74 | fsync | No-op success |
| 78/217 | getdents/getdents64 | Linux `dirent64` over VFS directories |
| 79 | getcwd | |
| 80 | chdir | |
| 83 | mkdir | |
| 84 | rmdir | Mapped to unlink |
| 85 | creat | |
| 87 | unlink | |
| 96 | gettimeofday | |
| 102 | getuid | |
| 104 | getgid | |
| 105 | setuid | |
| 106 | setgid | Minimal |
| 107 | geteuid | |
| 108 | getegid | |
| 110 | getppid | |
| 158 | arch_prctl | `ARCH_SET_FS`/`ARCH_GET_FS` |
| 186 | gettid | |
| 202 | futex | `FUTEX_WAIT`/`FUTEX_WAKE` (private flag accepted) |
| 218 | set_tid_address | |
| 228 | clock_gettime | |
| 229 | clock_getres | |
| 230 | clock_nanosleep | |
| 231 | exit_group | |
| 234 | tgkill | Thread-targeted signal delivery |
| 257 | openat | `AT_FDCWD` and absolute paths |
| 258 | mkdirat | `AT_FDCWD` |
| 262 | newfstatat | `AT_FDCWD`/absolute paths |
| 263 | unlinkat | `AT_FDCWD` |
| 268 | fchmodat | No-op success |
| 269 | faccessat | |
| 270 | pselect6 | Minimal (delegates to select) |
| 271 | ppoll | Minimal |
| 273 | set_robust_list | No-op |
| 292 | dup3 | Delegates to dup2 |
| 293 | pipe2 | Delegates to pipe |
| 302 | prlimit64 | No-op |
| 318 | getrandom | Bounded deterministic fallback |
| 439 | faccessat2 | |

## atto private extensions

For existing atto network userland, DHCP/DNS helpers remain available as
private syscalls outside the Linux range:

| Number | Name |
| --- | --- |
| 500 | atto_dns_resolve |
| 501 | atto_dns_query |
| 502 | atto_dhcp |

## Structs

- `struct stat` uses Linux x86_64 layout (144 bytes).
- `timespec/timeval` use Linux layouts.
- `dirent64` uses Linux `getdents64` layout.
- `termios`/`winsize` are minimal Linux-compatible layouts for console ioctls.

## Limitations

- No file-backed mmap, no shared memory, no `mremap`.
- Signal delivery supports Linux x86_64 `rt_sigframe`/`rt_sigreturn` for
  handlers installed with `rt_sigaction` (see `Documentation/signals.md`).
  Delivery is checked on syscall return to user mode. `sigaltstack`,
  `SA_RESTART`, reliable queued signals, and full job-control stop/continue
  semantics are not implemented.
- No symlinks/hardlinks/rename (`readlink*`/`rename*`/`link*` return ENOSYS or EINVAL).
- `getrandom` is deterministic fallback, not a CSPRNG.
- `ppoll`/`pselect6` do not apply signal masks.
- `statx` returns `-ENOSYS`.
- Process credentials/job control are minimal stubs.
- pthreads use Linux clone/futex numbers and flags but the runtime remains the
  small atto pthread shim (not musl).

## Tests

`tools/abi-check.sh` boots the image and runs `/bin/abitest`, which checks
Linux syscall numbers and basic struct/layout behavior.
