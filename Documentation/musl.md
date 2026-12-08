# musl libc (v0.2.0 userland port)

atto vendors musl as the static libc for Linux x86_64 ABI user programs.
The kernel keeps the existing atto libc, shell, and tests; musl is an
additional userland path, not a replacement.

## Vendored version

- Upstream: musl libc 1.2.5
- Source: https://musl.libc.org/releases/musl-1.2.5.tar.gz
- SHA256: `a9a118bbe84d8764da0ea0d28b3ab3fae8477fc7e4085d90102b8596fc7c75e4`
- License: MIT (`userland/musl/COPYRIGHT`, `LICENSES/MIT.txt`)
- Provenance/modifications: `userland/musl/README.atto`

The vendored source is unmodified. No Linux kernel or glibc source was copied.

## Build

The normal out-of-tree CMake/Ninja build configures and builds musl from the
vendored source (no network download) and installs a static sysroot in the
build directory:

```sh
cmake -S . -B /tmp/opencode/atto-musl-build -G Ninja -DCMAKE_C_COMPILER=clang
cmake --build /tmp/opencode/atto-musl-build
```

Build outputs:

- musl build tree: `<build>/musl-build/`
- static sysroot: `<build>/musl-sysroot/` (`include/`, `lib/libc.a`,
  `lib/crt1.o`, ...)
- musl test program: `<build>/muslhello.elf` (installed into initramfs as
  `/bin/muslhello`)

The musl build is driven by `tools/build-musl.sh`:

```sh
tools/build-musl.sh userland/musl <build-dir> <sysroot-dir>
```

## Boot check

```sh
tools/musl-check.sh /tmp/opencode/atto-musl-build/atto.iso
```

The check boots QEMU, runs `muslhello`, and expects:

- `musl hello ok`
- `atto: halting`

## Startup / auxv requirements

musl's static startup reads the Linux process stack layout:

- `argc`, `argv[]`, `NULL`, `envp[]`, `NULL`, auxv pairs, then string data.

The atto ELF loader (`arch/x86_64/kernel/user.c`) provides this layout and the
auxv entries musl needs for static startup:

- `AT_PHDR`, `AT_PHENT`, `AT_PHNUM` (program headers for TLS/reloc metadata)
- `AT_PAGESZ`
- `AT_BASE` (0 for static executables)
- `AT_ENTRY`, `AT_FLAGS`
- `AT_UID/EUID/GID/EGID`
- `AT_HWCAP`, `AT_CLKTCK`, `AT_SECURE`
- `AT_RANDOM` (16-byte seed on the initial stack)
- `AT_EXECFN`
- `AT_NULL`

The loader accepts `ET_EXEC` and `ET_DYN` x86_64 ELF images and maps PT_LOAD
segments into a fresh user address space.

## Implemented ABI (musl-relevant)

Existing Linux x86_64 syscall ABI pieces used by musl:

- Process/startup: `execve`, `exit`, `exit_group`, `set_tid_address`,
  `arch_prctl(ARCH_SET_FS/ARCH_GET_FS)`, `brk`, `mmap`/`munmap`/`mprotect`
  (anonymous private mappings), `getpid/gettid/getuid/getgid/...`.
- I/O: `read`, `write`, `readv`, `writev`, `open/openat`, `close`,
  `lseek`, `fstat/newfstatat/stat/lstat`, `ioctl` (`TCGETS`/`TCSETS*`).
- Time/random: `clock_gettime`, `clock_getres`, `nanosleep`,
  `clock_nanosleep`, `getrandom` (bounded deterministic fallback).
- Signals/threads: minimal `rt_sigaction`/`rt_sigprocmask`/`rt_sigreturn`
  (stub), `clone` (Linux thread clone flags), `futex` (`WAIT`/`WAKE`).
- Process control: `wait4`, `pipe2`, `dup`/`dup2`/`dup3`.
- Misc: `uname`, `getcwd/chdir`, `fcntl`, directory `getdents64`.

The kernel enables x86_64 FPU/SSE (`CR0.EM` clear, `CR0.MP` set,
`CR4.OSFXSR/OSXMMEXCPT` set) so gcc/musl-compiled userland can execute SSE2
instructions. The scheduler saves/restores per-task 512-byte FXSAVE state on
context switch (including fork/clone children), with a deterministic default
FPU image for new tasks.

## Deferred / limitations

- No dynamic linker / shared objects (`ldd`/PT_INTERP runtime loading).
- `mmap` is anonymous private only; file-backed/shared mappings return
  `-ENODEV`/`-EINVAL` as appropriate.
- No full signal delivery frames; `rt_sigreturn` is a stub.
- No AVX/XSAVE/XRSTOR support yet; musl/userland must stay on the x86_64
  SSE2 baseline (no AVX). Kernel is compiled with `-mno-sse`.
- `getrandom` is deterministic fallback, not a CSPRNG.
- `ppoll`/`pselect6` are minimal (signal mask not applied).
- No `statx`, no robust list userspace semantics beyond stubs, no rseq.
- Filesystem/process ABI remains limited compared to Linux (no symlink/rename,
  limited permissions/job control).

## Using the sysroot for a later dash port

dash should be built as a static x86_64 Linux binary against the atto musl
sysroot, not against the atto in-tree libc:

1. Build musl: `tools/build-musl.sh userland/musl <build> <sysroot>`.
2. Compile/link dash with the sysroot:
   `clang --target=x86_64-unknown-linux-gnu -static -no-pie -nostdlib \
     -isystem <sysroot>/include <sysroot>/lib/crt1.o <sysroot>/lib/crti.o \
     <dash objects> <sysroot>/lib/libc.a <sysroot>/lib/crtn.o -o dash.elf`
3. Place the resulting ELF in the initramfs as `/bin/dash` (or a test name)
   and boot with the existing QEMU scripts.

Before replacing `/bin/sh`, dash will need the currently implemented ABI plus
careful verification of fork/exec/wait, pipes/dup, `getdents64`, signal
handling, `ioctl` terminal behavior, and filesystem syscalls used by its
built-ins. This commit does not port dash and does not replace `/bin/sh`.
