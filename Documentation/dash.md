# dash (v0.2.0 userland port)

atto vendors dash as a static musl-linked Linux x86_64 shell. It is installed
as `/bin/dash` and does not replace `/bin/sh` (the atto shell remains the
default and is used by existing tests).

## Vendored version

- Upstream: dash 0.5.12
- Source: http://gondor.apana.org.au/~herbert/dash/files/dash-0.5.12.tar.gz
- SHA256: `6a474ac46e8b0b32916c4c60df694c82058d3297d8b385b74508030ca4a8f28a`
- License: BSD-3-Clause (`userland/dash/COPYING`, `LICENSES/BSD-3-Clause.txt`)
- Provenance/modifications: `userland/dash/README.atto`

Vendored source is unmodified except removal of `src/mksignames.c` (GNU
GPLv2+, not linked into dash). atto generates `signames.c` at build time with
`tools/dash-signames.sh` (original). No Linux/GPL code is vendored.

## Build

Normal out-of-tree CMake/Ninja build configures/builds musl, then builds dash
against the musl sysroot (no network access during the build):

```sh
cmake -S . -B /tmp/opencode/atto-dash-build -G Ninja -DCMAKE_C_COMPILER=clang
cmake --build /tmp/opencode/atto-dash-build
```

Build outputs:

- dash build dir: `<build>/dash-build/`
- dash binary: `<build>/dash-build/dash.elf` (installed as `/bin/dash`)

`tools/build-dash.sh` generates a minimal `config.h`, generates dash's
builtins/nodes/syntax/init/signames sources, and links dash statically with the
musl sysroot (`crt1.o`, `libc.a`, `crtn.o`).

## Boot check

```sh
tools/dash-check.sh /tmp/opencode/atto-dash-build/atto.iso
```

The check boots QEMU, runs `dash /bin/dashtest.sh` from the atto shell, and
expects markers for `dash -c`, variable expansion/quoting, pipeline/redirection,
`for`/`if`/`case`, and a script executed from `/bin`, then a clean halt.

## Tested features

`tools/dash-check.sh` passes and exercises:

- `dash -c '...'` command execution
- variable expansion and quoting
- pipelines and redirections
- `for` / `if` / `case`
- running a shell script from `/bin`

## Kernel ABI gaps filled for dash

- `clone` without `CLONE_THREAD` treated as fork-like clone (musl fork path)
- `vfork` syscall alias (fork semantics)
- `fcntl`: `F_DUPFD`, `F_DUPFD_CLOEXEC`, `F_GETFD`, `F_SETFD`
- `ioctl`: `TIOCGPGRP` / `TIOCSPGRP` stubs (job control not implemented)
- user exception handling kills user tasks for non-page-fault exceptions
- fixed user stack auxv overflow in ELF loader (`auxv` buffer sized for entries)

Two real kernel bugs surfaced while bringing dash up:

- `enter_user_context` reused `%rdx` for the user stack pointer, so a forked
  child lost the return address musl `vfork` keeps in `%rdx`. `struct
  user_context` now carries `rdi/rsi/rdx/r8/r9/r10` and `fork`/`clone` fill
  them from the syscall frame.
- `brk` and anonymous `mmap` mapped pages without an initial page reference.
  A COW child then freed pages still mapped by its parent on exit or on a COW
  fault, corrupting the heap. Both paths now call `page_ref_set(phys, 1)`.

## Limitations / deferred

- No full job control / terminal process groups (`setpgid/setsid/tcsetpgrp` are
  stubs; interactive tty job control is not validated).
- No real signal delivery frames (`rt_sigreturn` stub); `rt_sigaction` stores
  handlers minimally. Complex signal-driven scripts may not work.
- `readlink`/`readlinkat` return errors; scripts depending on /proc symlinks fail.
- No symlinks, rename, chmod/chown semantics beyond stubs.
- No dynamic linking/shared objects.
- atto VFS has no standalone coreutils; dash built-ins work, but external
  commands like `cat`/`mkdir` are only available as atto shell built-ins.
- `dash-check.sh` is non-interactive (serial pipe). Interactive terminal behavior
  is not tested.

## Status

`dash-check` passes. `musl-check`, `sse-check`, `shell-check`, `abi-check`,
`posix-check`, `smoke`, `pthread-check` (1 and 4 CPUs), `smp-check 4`, and the
IPv4/IPv6 network checks also pass on the same image.

## `/bin/sh` policy

`/bin/sh` intentionally remains the atto shell. It owns the startup path and
the builtins used by the atto checks (`net`, `dhcp`, `nslookup`, `stat`, ...);
switching the boot shell to dash is not planned for 0.2.0. dash stays
available as `/bin/dash` for scripts and as a Linux-ABI userland test.
Removing this policy requires all of the following:

- a configurable startup shell, selected like a Linux login shell (for
  example an `/etc` policy file or a kernel command-line option) rather than
  a hardcoded init path;
- a fallback to the known-good atto shell when the configured shell is
  missing, cannot be executed, or fails immediately at startup;
- an interactive dash check covering the console, job control, and signal
  delivery.

Only then may dash become the configured primary shell. A real `bash` port is
a separate licensing and userland decision; the fallback target here is the
atto shell.
