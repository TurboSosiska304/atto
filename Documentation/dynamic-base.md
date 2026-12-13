# Dynamic userland groundwork

This document describes the 0.3.0 groundwork for a future dynamic userland.
It does not implement a dynamic linker, shared libraries, or `dlopen`; those
belong to 0.4.0.

## File-backed mmap

`mmap` accepts anonymous and file-backed `MAP_PRIVATE` mappings.

- Flags: `MAP_PRIVATE` is required. `MAP_SHARED` is rejected with `-ENOSYS`.
  `MAP_FIXED` is rejected with `-EINVAL`.
- Anonymous mappings (`MAP_ANONYMOUS`) behave as before: zero-filled pages.
- File-backed mappings require a readable VFS or block file descriptor.
  `offset` must be page-aligned; a non-aligned offset returns `-EINVAL`.
- The mapped length is rounded up to whole pages. Pages are allocated as
  anonymous pages and populated from the file at map time. Bytes past EOF are
  zero-filled.
- Writes to a `MAP_PRIVATE` mapping modify the private copy only; the backing
  file is not changed.
- `mprotect` and `munmap` operate on the mapped pages. `munmap` releases a
  physical page only when its reference count reaches zero.
- No page cache or writeback exists. File-backed mappings are a snapshot copy.

## PIE and PT_INTERP loader plumbing

The ELF loader accepts `ET_EXEC` and `ET_DYN` images.

- `ET_EXEC` images load at their ELF virtual addresses (bias 0), as before.
- `ET_DYN` main executables are loaded at a fixed bias of `0x400000`. There is
  no ASLR.
- `PT_LOAD` segments are mapped at `bias + p_vaddr`.
- `PT_INTERP` is parsed. If present, the interpreter path is looked up in the
  VFS, the interpreter ELF is loaded, and control is transferred to the
  interpreter entry point.
- An `ET_DYN` interpreter is loaded at fixed base `0x7f00000000`. An `ET_EXEC`
  interpreter uses its own virtual addresses.
- `AT_PHDR` is computed from the `PT_LOAD` segment that covers the program
  header table.
- If the interpreter is missing or invalid, the loader prints a diagnostic and
  the exec fails.

Runtime validation: `tools/interp-check.sh` boots a tiny ET_DYN stub
interpreter (`/bin/interpstub`) via a PT_INTERP main executable
(`/bin/interpmain`). The stub reads auxv and verifies `AT_BASE`,
`AT_ENTRY`, `AT_PHDR`/`AT_PHENT`/`AT_PHNUM` before printing
`interp: AT_BASE ok AT_ENTRY ok AT_PHDR ok`. No dynamic linker, relocations,
shared libraries, or `dlopen` are involved.

## Auxiliary vector

The initial stack provides Linux-style auxv entries used by dynamic loaders:

- `AT_PHDR`: main program header address (`bias + min_vaddr + e_phoff`)
- `AT_PHENT`: program header entry size
- `AT_PHNUM`: program header count
- `AT_PAGESZ`: 4096
- `AT_BASE`: interpreter load base, or 0 when no interpreter is used
- `AT_ENTRY`: main executable entry point
- `AT_UID`/`AT_EUID`/`AT_GID`/`AT_EGID`, `AT_HWCAP`, `AT_CLKTCK`, `AT_SECURE`,
  `AT_RANDOM`, `AT_EXECFN`, `AT_NULL`

When `PT_INTERP` is present, the process starts at the interpreter entry and
`AT_ENTRY` still points to the main executable.

## Limits

- File-backed mappings are populated eagerly; there is no demand paging.
- `MAP_SHARED`, `MAP_FIXED`, and file-backed `mprotect` permission changes
  beyond anonymous-page semantics are not fully Linux-compatible.
- No relocation processing, symbol lookup, TLS module registration, or
  `dlopen` path exists in the kernel loader.
- The interpreter base is fixed and may conflict with future large mmaps.

## 0.4.0 work

- Ship musl `ld-musl-x86_64.so.1` and `libc.so` in the image.
- Implement dynamic relocation handling in the musl dynamic linker path.
- Add shared-library loading, `DT_NEEDED`, and `dlopen`.
- Add ASLR and RELRO hardening.

## Stage 1 (0.4.0 track)

- musl is built with `--enable-shared` so the sysroot provides both `libc.a`
  and `libc.so` (musl's shared libc is also its dynamic loader).
- `ld-atto.so` (`user/ldso.c`, `user/ldso_start.S`, `user/ldso.ld`) is a small
  userland ET_EXEC interpreter loaded by the kernel PT_INTERP path. It maps
  DT_NEEDED DSOs, applies eager x86_64 relocations (RELATIVE, GLOB_DAT,
  JUMP_SLOT, 64, DTPMOD64, DTPOFF64, TPOFF64), sets up a minimal static TLS
  block for the main executable, and jumps to `AT_ENTRY`. Lazy binding and
  symbol versioning are not implemented.
- For musl-linked dynamic binaries the PT_INTERP is musl's own
  `ld-musl-x86_64.so.1` (installed as a copy of `libc.so`), which handles musl
  TLS/runtime requirements. The native `ld-atto.so` is validated by
  `dyntest` + `libdyn.so` (`tools/dyn-userland-check.sh`).
- The initramfs ships `/lib/ld-atto.so`, `/lib/libdyn.so`, `/lib/libc.so`,
  `/lib/ld-musl-x86_64.so.1`, and dynamically linked `muslhello-dyn`,
  `echo-dyn`, and `dash-dyn`.

## dlopen/dlsym/dlclose (ld-atto path)

`libdl.so` provides minimal `dlopen`/`dlsym`/`dlclose` for programs loaded by
`ld-atto.so` (ET_DYN, PT_INTERP `/lib/ld-atto.so`, DT_NEEDED `libdl.so`).
It loads an ET_DYN plugin, applies RELATIVE/GLOB_DAT/JUMP_SLOT/64 relocations,
and resolves symbols from the plugin's dynsym. `dlclose` is refcount-only and
does not unmap; constructors/destructors in `.init_array`/`.fini_array` are not
run; no TLS, no dependency loading, no symbol versioning, no thread safety.

Musl-linked programs use musl's own `ld-musl-x86_64.so.1`/`libc.so` loader path;
`libdl.so` is not the musl dl implementation.

## ASLR (stage 2)

When `ATTO_ASLR` is enabled (default ON), the kernel randomizes ET_DYN main
executable base, the user mmap base (used by ld-atto for DSO/library mappings),
and the initial user stack top. Bases are page-aligned and kept within the
user half with non-overlapping ranges; on invalid/overlapping layout selection
the loader falls back to the fixed layout and logs `aslr: fallback ...`.

Entropy/seed: a kernel PRNG (`lib/aslr.c`, xorshift64*) is seeded from `RDTSC`
mixed with the previous seed and a stack-address value. This is **not
cryptographic entropy**; it is a boot-varying seed intended for layout
randomization in QEMU and may be predictable. No dedicated hardware RNG source
is used.

Per-process marker (one line on successful exec load): `aslr: exe=0x... lib=0x... stack=0x...`.
When disabled (`-DATTO_ASLR=OFF`): `aslr: disabled`.

## RELRO / BIND_NOW (stage 2)

- `ld-atto` applies eager relocations (all JUMP_SLOT resolved before jump) and
  prints `bindnow: eager`. It then applies `PT_GNU_RELRO`: the RELRO range is
  page-aligned and `mprotect`ed read-only after relocations (`relro: protected`
  marker per RELRO segment).
- `libdl.so` applies the same RELRO protection for runtime-loaded plugins after
  relocations.
- Test: `relrotest` (ld-atto-loaded, linked with `-z relro -z now`) writes to a
  RELRO-covered symbol in a child process; parent reports `relro: write faulted`
  when the child is killed by SIGSEGV. A silent successful write is a failure.

Limits: no lazy PLT resolver (eager by design), no partial/full RELRO
distinction reported, no GNU hash lookup beyond symbol-count, no per-symbol
bind-now reporting beyond the eager marker, RELRO fault marker comes from the
test process (wait status), not a kernel log string.
