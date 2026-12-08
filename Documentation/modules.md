# Kernel extensions (.ao)

atto kernel extensions use the **`.ao`** suffix. They are not Linux `.ko`
modules and do not implement the Linux module ABI. Userland shared libraries
remain ELF `.so` files; the two namespaces are deliberately separate.

The normative format contract is [ao-abi.md](ao-abi.md). This file is a short
overview.

## Format

An `.ao` is an ELF64 relocatable object (`ET_REL`) with atto-specific
metadata:

- `.atto.modinfo`: canonical metadata section (ABI version, module name,
  version, license, author/description, dependencies, export records, and
  init/exit entry point names). See [ao-abi.md](ao-abi.md) for the binary
  layout.
- Standard ELF sections (`.text`, `.rodata`, `.data`, `.bss`, symbol/string
  tables, and `SHT_RELA` relocations).
- A build ID and the atto kernel ABI version; a mismatch is rejected.

The file extension is a convention; the kernel loader validates the ELF type,
metadata, ABI version, and symbol references. ELF is an open standardized
format, not Linux-owned.

## Loader

1. Read the `.ao` through the VFS into kernel memory.
2. Validate ELF64 `ET_REL`, section bounds, metadata, ABI version, and
   dependencies.
3. Allocate executable/data sections with W^X mappings.
4. Resolve symbols against the kernel's exported symbol table only.
5. Apply the supported x86_64 relocations (`R_X86_64_64`, `PC32`, `PLT32`,
   and any additional types required by the module ABI).
6. Protect text/rodata, mark data NX, then call the init entry.
7. Track refcounts and dependencies; unload only when unused.

Modules are original code. No Linux module metadata, vermagic, symbol
versioning, or `.ko` compatibility is promised.

## Milestone

Basic `.ao` loading is a separate milestone after the 0.3.0 dynamic-userland
work. It covers the loader, build target, metadata, init/exit, symbol
whitelist, relocation support, and unload/refcount tests. Signing, module
parameters, live dependency graphs, and automatic loading via `modprobe` are
later.

Basic `.ao` loading is not part of 0.2.0 or 0.3.0. 0.3.0 only documents the
ABI; the loader itself is later. The extension is fixed now so build and
documentation do not drift toward `.ko`.

## Licensing

The loader and metadata format are original atto code under MPL-2.0. Third-
party modules keep their own licenses; GPL kernel code is still not allowed
inside the kernel, and a module does not become a loophole for it.
