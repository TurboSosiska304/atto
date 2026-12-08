# .ao ABI specification

This document defines the `.ao` kernel-extension ABI for atto. It is the
contract that the 0.4.0 loader, linker, and signing tools will implement.
It is a design/specification document only: no loader code, no kernel code,
and no build changes ship with this document.

## Status and scope

- Status: **specification only** (0.3.0 deliverable).
- Target architecture: x86_64.
- Target kernel: atto `mainline` as of this document.
- Implementation: deferred to 0.4.0 and later milestones.

This document is normative for the on-disk `.ao` format and for loader
behavior. Where the current kernel does not provide a mechanism named here,
the text says "0.4.0 requirement" explicitly.

## Purpose

An `.ao` file is a kernel extension loaded into the atto kernel address
space. It is the atto-native module format. It is not a Linux `.ko`, does not
use Linux module vermagic, modversion, kbuild metadata, or the Linux module
loader ABI, and does not provide Linux binary compatibility.

Userland shared objects remain ELF `.so` files loaded by the userland
dynamic linker path (`Documentation/dynamic-base.md`). The `.ao` and `.so`
namespaces are separate: `.so` is a userland ELF shared object; `.ao` is a
kernel relocatable extension validated by the atto kernel loader.

## Explicitly deferred

The following are intentionally not delivered by this document and not
implemented in 0.3.0:

- The kernel `.ao` loader, relocation applier, or module subsystem.
- Kernel symbol export tables, symbol versioning infrastructure, or export
  registration macros.
- `atto-ld`, `atto-sign`, and inspection tooling.
- Build-system rules that produce `.ao` files.
- Runtime module loading/unloading syscalls or shell commands (`insmod`,
  `rmmod`, `modprobe` equivalents).
- Automatic dependency loading.
- Module parameters, live patching, hot reload, and per-module sandboxing.
- Signing or hash verification code (the on-disk policy is specified below;
  enforcement code is 0.4.0+).
- SMP-safe module concurrency policy beyond the locking requirements stated
  for the future loader.
- Architectures other than x86_64.

## Container format

An `.ao` file is a standard ELF64 relocatable object.

| Field | Required value | Notes |
| --- | --- | --- |
| `e_ident[EI_MAG0..EI_MAG3]` | `\x7fELF` | Standard ELF magic. |
| `e_ident[EI_CLASS]` | `ELFCLASS64` (2) | 64-bit objects only. |
| `e_ident[EI_DATA]` | `ELFDATA2LSB` (1) | Little-endian, x86_64. |
| `e_ident[EI_VERSION]` | `EV_CURRENT` (1) | |
| `e_ident[EI_OSABI]` | `ELFOSABI_NONE` (0) | No OSABI override; atto identity is in `.atto.modinfo`. |
| `e_ident[EI_ABIVERSION]` | 0 | |
| `e_type` | `ET_REL` (1) | Relocatable object. `ET_EXEC`/`ET_DYN` are rejected. |
| `e_machine` | `EM_X86_64` (62) | x86_64 only in this revision. |
| `e_version` | `EV_CURRENT` (1) | |
| `e_flags` | 0 | No x86_64 ELF flags required. |
| `e_ehsize` | 64 | `sizeof(Elf64_Ehdr)`. |
| `e_shentsize` | 64 | `sizeof(Elf64_Shdr)` when a section header table is present. |
| `e_phoff` / `e_phnum` | 0 | Program headers are not used by `.ao` v1 and must be absent. |
| `e_shoff` | non-zero | Section headers are required. |
| `e_shnum` | >= 4 | Null section, `.shstrtab`, `.strtab`, `.symtab`, `.atto.modinfo` at minimum. |
| `e_shstrndx` | valid index | Must reference a `SHT_STRTAB` section. |

The file extension `.ao` is a naming convention. The loader must validate
the ELF header, section table, metadata, ABI version, and relocations; it
must not accept a file based on name alone.

## Section model

Section names beginning with `.atto.` are reserved for atto metadata. Unknown
`.atto.*` sections are handled according to the metadata compatibility rules
below.

### Required sections

| Section | Type | Flags | Purpose |
| --- | --- | --- | --- |
| `.atto.modinfo` | `SHT_PROGBITS` (`0x1`) | `SHF_ALLOC` clear | Canonical atto module metadata. Exactly one required. |
| `.symtab` | `SHT_SYMTAB` (`0x2`) | | Symbol table used for relocation and export lookup. |
| `.strtab` | `SHT_STRTAB` (`0x3`) | | Symbol names for `.symtab`. |
| `.shstrtab` | `SHT_STRTAB` (`0x3`) | | Section names. |

### Standard sections accepted

| Section | Type | Flags | Purpose |
| --- | --- | --- | --- |
| `.text` / `.text.*` | `SHT_PROGBITS` | `SHF_ALLOC \| SHF_EXECINSTR` | Executable code. |
| `.rodata` / `.rodata.*` | `SHT_PROGBITS` | `SHF_ALLOC` | Read-only data. |
| `.rodata.str*` | `SHT_PROGBITS` | `SHF_ALLOC \| SHF_MERGE \| SHF_STRINGS` | Merged read-only strings. |
| `.data` / `.data.*` | `SHT_PROGBITS` | `SHF_ALLOC \| SHF_WRITE` | Writable initialized data. |
| `.bss` / `.bss.*` | `SHT_NOBITS` (`0x8`) | `SHF_ALLOC \| SHF_WRITE` | Zero-filled writable data. |
| `.rela.text*` / `.rela.rodata*` / `.rela.data*` / `.rela.bss*` | `SHT_RELA` (`0x4`) | `SHF_INFO_LINK` recommended | Relocations for the target section. |
| `.note.GNU-stack` | `SHT_PROGBITS` | | Stack permission note; loader ignores contents but must not treat as executable stack request. |
| `.comment` | `SHT_PROGBITS` | non-alloc | Build comment; ignored. |
| `.llvm_addrsig` | `SHT_LLVM_ADDRSIG` | non-alloc | Linker/address-significance metadata; ignored by loader. |

`.rel.*` (`SHT_REL`) sections are rejected. x86_64 `.ao` relocations use
`SHT_RELA` only.

### Forbidden or rejected sections

The loader must reject the module with `-ENOEXEC` when any of the following
is present:

| Section / condition | Reason |
| --- | --- |
| `SHT_DYNAMIC`, `SHT_DYNSYM`, `.dynamic`, `.dynstr`, `.got`, `.plt` as dynamic linking inputs | `.ao` is a kernel relocatable object, not a userland shared object. |
| `SHT_SYMTAB_SHNDX` without full support | Unsupported extended section index path in v1. |
| `.eh_frame`, `.eh_frame_hdr`, `SHT_GCC_EXCEPT_TABLE` | No unwinder/exception ABI in v1 kernel modules. |
| `SHT_HASH`, `SHT_GNU_HASH` | Dynamic symbol hash tables are not used. |
| Any `SHF_ALLOC` section with `SHF_WRITE \| SHF_EXECINSTR` both set | Violates W^X. |
| `SHT_NOBITS` outside `.bss*` | Ambiguous zero-filled allocation. |
| Sections with `sh_addr != 0` | `ET_REL` objects must not carry load addresses. |
| Overlapping section file ranges for allocated sections | Malformed object. |
| Section file range outside the file | Malformed object. |
| Unknown `SHF_*` allocator-relevant flags that affect permissions/layout | Loader must fail closed. |

Non-allocated debug sections (`.debug_*`) may be present but are not
required to be loaded. A loader may ignore them. They must not affect module
identity or relocation.

### Section alignment rules

- `sh_addralign` must be 0 or a power of two.
- Allocated sections must have `sh_addralign <= 4096`.
- `.text*` alignment must be >= 16.
- `.rodata*`, `.data*`, `.bss*` alignment must be >= alignof the contained
  objects; 1, 8, 16, 32, 64 are common. The loader rounds up to the requested
  alignment when placing the section.
- The loader places sections into page-aligned kernel allocations; section
  alignment is satisfied inside those allocations.
- A section with `sh_addralign == 0` is treated as alignment 1.

## Symbol and string table requirements

The module must contain one `SHT_SYMTAB` section and its associated
`SHT_STRTAB` (normally `.symtab` and `.strtab`).

Symbol rules:

| Rule | Requirement |
| --- | --- |
| `st_name` | Must reference a valid offset inside the linked string table. |
| `st_shndx` | May be `SHN_UNDEF`, `SHN_ABS`, or a valid section index. `SHN_COMMON` is rejected (`-ENOEXEC`). |
| `STB_LOCAL` | Allowed. May be used for relocation resolution inside the module. |
| `STB_GLOBAL` | Allowed. Required for exported symbols and for kernel imports. |
| `STB_WEAK` | Allowed for undefined imports only in v1. A weak undefined import resolves to address 0 when no kernel export matches. Weak defined symbols are rejected in v1 (`-ENOSYS`). |
| `STT_FUNC` | Code symbol. |
| `STT_OBJECT` | Data symbol. |
| `STT_NOTYPE` | Allowed for undefined imports; defined `STT_NOTYPE` exports are rejected. |
| `STT_SECTION` | Allowed. |
| `STT_FILE` | Ignored. |
| Other types (`STT_TLS`, `STT_GNU_IFUNC`, ...) | Rejected in v1 (`-ENOSYS` / `-ENOEXEC` as appropriate). |
| Visibility | `STV_DEFAULT` and `STV_HIDDEN` accepted. Hidden symbols must not be exported. Other visibilities rejected in v1. |
| Symbol names | NUL-terminated ASCII, max 127 bytes excluding NUL. Characters: `[A-Za-z0-9_.]`; must start with a letter or underscore. |
| Duplicate defined globals | Rejected (`-EEXIST`). |

String table rules:

- The section must begin and end with a NUL byte.
- Every referenced name must be NUL-terminated within section bounds.
- Names longer than 127 bytes are rejected (`-ENAMETOOLONG`).

## Metadata section: `.atto.modinfo`

`.atto.modinfo` is the canonical metadata section. It is a little-endian
binary structure with a fixed header followed by fixed-size records and a
string table. All offsets are relative to the start of the `.atto.modinfo`
section.

### Header layout

```c
#define ATTO_MODINFO_MAGIC 0x4f4d5441u /* 'ATMO' little-endian */
#define ATTO_MODINFO_VERSION 1u

struct atto_modinfo_header {
  uint32_t magic;           /* ATTO_MODINFO_MAGIC */
  uint16_t header_version;  /* 1 */
  uint16_t header_size;     /* sizeof(struct atto_modinfo_header) */
  uint32_t abi_version;     /* atto module ABI version, must be 1 */
  uint32_t module_version_major;
  uint32_t module_version_minor;
  uint32_t module_version_patch;
  uint32_t flags;           /* see below */
  uint32_t name_off;        /* module name string */
  uint32_t version_off;     /* version string, e.g. "1.2.3" */
  uint32_t license_off;     /* SPDX-like license string */
  uint32_t author_off;      /* author string, may be 0 */
  uint32_t description_off; /* description string, may be 0 */
  uint32_t build_id_off;    /* build ID string, may be 0 */
  uint32_t dep_count;
  uint32_t dep_off;         /* array of dep records */
  uint32_t export_count;
  uint32_t export_off;      /* array of export records */
  uint32_t init_symbol_off; /* init function symbol name, 0 if none */
  uint32_t exit_symbol_off; /* exit function symbol name, 0 if none */
  uint32_t strtab_off;      /* metadata string table */
  uint32_t strtab_size;     /* metadata string table size */
  uint32_t section_size;    /* total .atto.modinfo size */
  uint32_t crc32;           /* CRC32 of section with this field set to 0 */
};
```

All integer fields are unsigned little-endian. The structure is packed by
field order; there is no implicit padding in this revision because all
fields are 32-bit or 16-bit in naturally aligned order. Future revisions may
append fields; `header_size` gates parsing.

### Flags

| Bit | Name | Meaning |
| --- | --- | --- |
| 0 | `ATTO_MODINFO_F_REQUIRED` | Reserved; must be 0 in v1. |
| 1 | `ATTO_MODINFO_F_HAS_SIGNATURE` | A `.atto.sig` section is present. |
| 2 | `ATTO_MODINFO_F_TAINTS_KERNEL` | Informational: module may taint kernel licensing/provenance policy. |
| 31:3 | reserved | Must be 0 in v1. |

Unknown flag bits in `flags` are rejected in header version 1 (`-EINVAL`).
Forward-compatible readers in later ABI versions may ignore unknown bits only
when the header version explicitly permits it.

### Dependency record

```c
struct atto_modinfo_dep {
  uint32_t name_off;      /* dependency module name */
  uint32_t version_major; /* minimum required major */
  uint32_t version_minor; /* minimum required minor */
  uint32_t version_patch; /* minimum required patch */
  uint32_t flags;         /* 0 in v1 */
};
```

Dependencies name atto modules, not kernel symbols. Kernel symbol imports are
resolved from the kernel export table at load time and are not listed as
dependency records.

### Export record

```c
struct atto_modinfo_export {
  uint32_t name_off;     /* exported symbol name */
  uint32_t abi_tag_off;  /* ABI tag string, e.g. "atto-1" */
  uint32_t flags;        /* 0 in v1 */
  uint32_t reserved;
};
```

Each exported symbol must also exist as a defined global symbol in `.symtab`.
The export record makes the export intentional and attaches an ABI tag. The
loader must not export symbols that are absent from `.atto.modinfo` records
in v1.

### String table

The metadata string table is a byte range inside `.atto.modinfo` referenced
by `strtab_off`/`strtab_size`. It:

- starts at `strtab_off` and is `strtab_size` bytes long;
- contains NUL-terminated UTF-8/ASCII strings;
- must begin with a NUL byte at offset 0 (so offset 0 means "no string");
- must end with a NUL byte;
- must not contain out-of-range references.

### Field validation rules

- `magic` must equal `ATTO_MODINFO_MAGIC`.
- `header_version` must be 1. A loader that supports only v1 rejects other
  values with `-EINVAL`.
- `header_size` must be >= `sizeof(struct atto_modinfo_header)` for v1
  readers; readers use `header_size` to locate appended fields.
- `abi_version` must equal the kernel-supported atto module ABI version.
  The only defined value is 1. Mismatch is rejected with `-EPROTONOSUPPORT`.
- `name_off`, `version_off`, and `license_off` are required (non-zero).
- `module_version_major/minor/patch` must match the parsed `version_off`
  semantic version.
- `section_size` must equal the `.atto.modinfo` section size.
- `crc32` is CRC32/ISO-HDLC (polynomial `0x04C11DB7`, reflected, init
  `0xFFFFFFFF`, final xor `0xFFFFFFFF`), computed over the whole section with
  the `crc32` field treated as zero.
- Counts/offsets must not overflow and must place every record fully inside
  the section.

### Module name and version rules

- Module name: `[a-z][a-z0-9_-]{0,31}`.
- Version string: SemVer 2.0.0 `MAJOR.MINOR.PATCH` with no build metadata in
  v1.
- License string: an SPDX expression or `Proprietary`/`Unknown` for
  out-of-tree modules; in-tree modules follow project licensing policy.
- Build ID: opaque ASCII identifier, recommended to match the kernel build
  ID format when available.

## Forward compatibility

The metadata format is designed to fail closed for unknown semantics:

- Unknown `header_version`: reject (`-EINVAL`).
- Known `header_version` with larger `header_size`: a v1 reader ignores
  trailing unknown bytes only if the major ABI version is supported and all
  required v1 fields validate.
- Unknown `abi_version`: reject (`-EPROTONOSUPPORT`).
- Unknown flags in v1: reject (`-EINVAL`).
- Unknown `.atto.*` section names:
  - sections whose names start with `.atto.` and whose first byte after the
    prefix is lowercase ASCII may be ignored if non-allocated and not
    required by flags;
  - unknown allocated `.atto.*` sections are rejected (`-ENOEXEC`).
- Unknown dependency/export record flags in v1: reject (`-EINVAL`).
- Unknown relocation types: reject (`-ENOEXEC`), never silently skip.

The ABI version gates the kernel/module interface contract: symbol export
ABI, metadata layout major, relocation acceptance, loader validation rules,
and entry-point signatures. A module built for ABI version N does not load on
a kernel that supports only ABI version M when N != M, unless a future
explicit compatibility table says otherwise. No such compatibility table
exists for v1.

## Relocations

`.ao` v1 uses ELF64 `SHT_RELA` relocations for x86_64. `SHT_REL` is
rejected.

### Accepted relocation types

| Type | Value | Typical use | Validation |
| --- | ---: | --- | --- |
| `R_X86_64_NONE` | 0 | Placeholder | Ignored. |
| `R_X86_64_64` | 1 | Absolute 64-bit data/code reference | `S + A` must fit in unsigned/signed 64-bit as used by ELF; overflow is an error. |
| `R_X86_64_PC32` | 2 | PC-relative 32-bit reference | `S + A - P` must fit in signed 32-bit. |
| `R_X86_64_PLT32` | 4 | PC-relative call/jump (GCC/Clang may emit for external calls in ET_REL) | Same range check as `PC32`: `S + A - P` in signed 32-bit. |
| `R_X86_64_32` | 10 | Absolute 32-bit zero-extended | `S + A` must fit in unsigned 32-bit. |
| `R_X86_64_32S` | 11 | Absolute 32-bit sign-extended | `S + A` must fit in signed 32-bit. |

`S` is the resolved symbol value. `A` is `r_addend`. `P` is the address of
the relocation location being patched.

### Rejected relocation types

All relocation types not listed as accepted are rejected. This includes, but
is not limited to:

- `R_X86_64_GOT32`, `R_X86_64_GOTPCREL*`, `R_X86_64_GOTTPOFF`,
  `R_X86_64_PLTOFF64`: GOT/PLT dynamic-layout relocations.
- `R_X86_64_COPY`, `R_X86_64_GLOB_DAT`, `R_X86_64_JUMP_SLOT`,
  `R_X86_64_RELATIVE`: dynamic-loader relocations (userland `.so` path).
- `R_X86_64_TLS*`, `R_X86_64_TPOFF*`, `R_X86_64_DTPMOD*`: TLS relocations.
- `R_X86_64_IRELATIVE`: ifunc/resolver relocation.
- Any future type not explicitly added to this table.

Rejection error: `-ENOEXEC` for malformed/unsupported relocation records;
`-ERANGE` for overflow/range failures.

### Symbol resolution

Relocation symbol resolution is:

1. If `st_shndx` is a defined section in the module, `S` is the loaded
   address of that section plus `st_value`.
2. If `st_shndx` is `SHN_ABS`, `S` is `st_value`.
3. If `st_shndx` is `SHN_UNDEF` and the symbol name is non-empty, the loader
   resolves it against the kernel export table for the module ABI version.
4. If `st_shndx` is `SHN_UNDEF`, the symbol is `STB_WEAK`, and no kernel
   export matches, `S` is 0.
5. Otherwise the symbol is unresolved.

Unresolved undefined symbols are a hard error: the loader must refuse the
module with `-ENOENT` and report the missing symbol name to the kernel log.

### Kernel export table

0.4.0 requirement: the kernel must provide an explicit export table keyed by
symbol name and ABI version/tag. The current tree has no such table or
registration mechanism. The loader must not synthesize exports by scanning
arbitrary kernel symbols.

Rules for the future export table:

- Only explicitly exported kernel symbols are visible to modules.
- Exports carry an ABI tag matching `.atto.modinfo` export/import policy.
- Export names follow the same naming rules as module symbols.
- The table is read-only after boot initialization (or protected by a lock
  defined by the loader/subsystem design).

### Overflow and range checks

- The loader must check every relocation for arithmetic overflow while
  computing `S + A` and `S + A - P`.
- Out-of-range relocation values are rejected; the loader must not truncate.
- The relocation location must lie within the target section's loaded bounds.
- The target section must be writable during relocation application and must
  not be executable at that moment (W^X).

### TLS policy

TLS is not supported in `.ao` v1. Modules containing `STT_TLS` symbols,
`SHF_TLS` sections, or TLS relocation types are rejected with `-ENOSYS`.
The kernel has no per-module TLS registration interface; adding one is a
post-v1 ABI extension.

## Linkage and addressing model

- **Object type**: `ET_REL` only. The kernel loader performs final placement
  and relocation.
- **Code model**: small code model for kernel virtual addresses. All accepted
  relocations must resolve within range; modules that require large/medium
  code models are not supported in v1.
- **PIE**: not applicable. `ET_DYN` is rejected for `.ao`.
- **Placement**: the loader allocates memory for loadable sections, copies or
  zeros them, applies relocations, then sets final page protections.
- **Section placement order**: implementation-defined, but the loader must
  preserve section alignment and separation required by permissions.
- **Permissions**:
  - `.text*`: readable, executable, not writable after relocation.
  - `.rodata*`: readable, not writable, not executable.
  - `.data*`, `.bss*`: readable, writable, not executable.
  - Metadata/debug/non-allocated sections need not be mapped into executable
    kernel memory after load.
- **W^X**: writable and executable permissions must not be simultaneously
  active on the same loaded module page at any point after load completes.
  During relocation, pages containing relocation targets may be temporarily
  writable but must not be executable.
- **Stack**: module code uses the normal kernel stack of the calling context.
  No alternate stack is provided by v1. Module code must not assume
  unbounded stack depth.
- **BSS**: `SHT_NOBITS` sections are zero-filled by the loader.
- **No libc assumptions**: modules are freestanding kernel code. They must
  not reference userland libc symbols, userland headers, or syscall wrappers.
  They may call only symbols exported by the kernel export table for ABI v1.
- **No floating point/SIMD by default**: module code must not use FPU/SSE/AVX
  unless the kernel module ABI is extended to define FPU ownership/save
  rules. v1 does not define such rules.
- **Preemption/interrupt context**: module entry points run in process
  context unless a future export states otherwise. They must follow kernel
  locking and sleep rules (0.4.0 requirement to document per-export rules).

## ABI rules

### Calling convention

- Calling convention: System V AMD64 ABI (as used by the existing atto
  x86_64 kernel toolchain).
- Integer/pointer arguments: `rdi`, `rsi`, `rdx`, `rcx`, `r8`, `r9`, then
  stack.
- Return: `rax` (`rdx:rax` for 128-bit integer returns where applicable).
- Callee-saved: `rbx`, `rbp`, `r12`-`r15`.
- Caller-saved: `rax`, `rcx`, `rdx`, `rsi`, `rdi`, `r8`-`r11`.
- Direction flag must be clear on entry and return.
- Stack alignment: 16-byte aligned at call boundary (i.e. `%rsp + 8` is
  16-byte aligned on function entry), matching SysV AMD64.

### Struct and data rules

- C structure layout follows the x86_64 SysV ABI layout used by the atto
  kernel compiler (`clang`, LP64).
- Module-facing structs exported by the kernel must have explicit fixed-size
  integer fields (`uint32_t`, `uint64_t`, etc.), not ABI-sensitive
  typedef-only layouts unless the typedef is frozen by the ABI.
- Packed structs are permitted only when explicitly specified; prefer
  naturally aligned fields.
- Endianness: little-endian only.
- Pointer size: 8 bytes.
- `bool` is `_Bool` (1 byte) as in C11 on this ABI.

### Entry points

Entry points are symbol names recorded in `.atto.modinfo` and resolved in
the module symbol table.

```c
/* 0.4.0 requirement: declared in a kernel header. */
int atto_module_init(void);
void atto_module_exit(void);
```

- `init_symbol_off` may be 0 for modules with no init function. Such a module
  is loadable only as a symbol container; v1 loaders may reject it with
  `-EINVAL` until a use case exists.
- `exit_symbol_off` may be 0 if the module is not unloadable.
- `atto_module_init` returns 0 on success or a negative atto errno on
  failure. On failure the loader must roll back mappings and report the
  error.
- `atto_module_exit` returns no value and must not fail.

### Symbol versioning and compatibility

- The ABI version in `.atto.modinfo` is the coarse compatibility gate.
- Exported kernel symbols may additionally carry an ABI tag string
  (e.g. `atto-1`) in future metadata; v1 requires the tag to be present and
  equal to `atto-<abi_version>`.
- Module semantic version (`module_version_*`) follows SemVer 2.0.0:
  - MAJOR: incompatible module interface/behavior change.
  - MINOR: backward-compatible feature addition.
  - PATCH: backward-compatible fix.
- Kernel module ABI version (`abi_version`) is independent:
  - increment only for incompatible loader/ABI contract changes;
  - adding a new optional metadata field without changing meaning of existing
    fields does not require an ABI version bump;
  - changing relocation acceptance, entry-point signature, symbol resolution,
    validation rules, or required metadata requires a bump.

### Deprecation policy

- An ABI feature marked deprecated in release N must continue to be accepted
  in release N and N+1 unless a security defect requires removal.
- Deprecations must be documented in this file and in the release notes.
- The loader must log a warning for deprecated features when running in
  `warn` or `enforce` policy modes (once enforcement exists).

## Loading policy

This section defines the required 0.4.0 loader behavior. No loader exists in
0.3.0.

### Validation steps (order)

The loader must validate in this order and stop at the first fatal error:

1. **Read object**: read the full file through the VFS into kernel memory
   (or stream with bounds checks). Error mapping: I/O failure -> `-EIO`,
   too large -> `-E2BIG`/`-ENOMEM` as specified by limits.
2. **ELF header**: validate magic, class, data, version, OSABI/ABIVERSION,
   type `ET_REL`, machine `EM_X86_64`, header sizes, section header table
   presence. Reject with `-ENOEXEC`.
3. **Section table bounds**: validate `e_shoff`, `e_shnum`, `e_shentsize`,
   `e_shstrndx`, and that all section headers lie within the file. Reject
   with `-ENOEXEC`.
4. **Section content bounds**: validate each section's file range,
   `sh_addralign` power-of-two rule, and no out-of-file references. Reject
   with `-ENOEXEC`.
5. **Section policy**: reject forbidden section types/flags/names per this
   spec (`W^X` violations, dynamic sections, TLS, `SHN_COMMON`, etc.).
   Reject with `-ENOEXEC` or `-ENOSYS` as noted.
6. **Metadata lookup**: locate exactly one `.atto.modinfo` section. Missing
   or duplicate -> `-ENOEXEC`.
7. **Metadata parse**: validate header magic/version/size/ABI version/flags,
   record bounds, string table, CRC32, required fields, and name/version
   formats. Reject with `-EINVAL`, `-EPROTONOSUPPORT`, or `-ENOEXEC`.
8. **Symbol table validation**: validate `.symtab`/`.strtab`, symbol bounds,
   names, types, bindings, visibility, duplicate globals. Reject with
   `-ENOEXEC`/`-EINVAL`/`-EEXIST`.
9. **Export/entry consistency**: every export record must name a defined
   global symbol in `.symtab`; `init`/`exit` symbol names must exist and
   have `STT_FUNC` when present. Reject with `-ENOENT`/`-EINVAL`.
10. **Dependency and duplicate checks**: ensure module name is not already
    loaded; verify dependencies are loaded and meet minimum versions.
    Duplicate -> `-EEXIST`; missing dependency -> `-ENOENT`; version too old
    -> `-EINVAL`.
11. **Relocation preflight**: validate relocation sections target allocated
    sections, use `SHT_RELA`, reference valid symbols, and use accepted
    relocation types. Reject with `-ENOEXEC`.
12. **Allocate/load**: allocate page-aligned memory for loadable sections,
    zero BSS, copy section contents. Out of memory -> `-ENOMEM`.
13. **Apply relocations**: resolve symbols and patch relocation locations
    with range checks. Missing symbol -> `-ENOENT`; range overflow ->
    `-ERANGE`; other relocation error -> `-ENOEXEC`.
14. **Protect**: set final page permissions (text RX, rodata R, data/bss RW,
    all NX except text). Failure -> `-ENOMEM`/`-EINVAL`.
15. **Register**: publish module in the loaded-module list under a loader
    lock before calling init. Failure -> `-ENOMEM`.
16. **Call init**: run `atto_module_init` in process context. Non-zero
    return -> propagate the returned negative errno after rollback.

On any failure after step 12, the loader must roll back: unregister if
registered, call no exit unless init succeeded, unmap/free all allocations,
and leave no partially loaded module visible.

### Loader error codes

| Condition | Error |
| --- | --- |
| Bad ELF/malformed file/section bounds | `-ENOEXEC` |
| Bad metadata field/CRC/version string mismatch | `-EINVAL` |
| Unsupported ABI version | `-EPROTONOSUPPORT` |
| Unsupported feature (TLS, weak defined, etc.) | `-ENOSYS` |
| Missing file/symbol/dependency | `-ENOENT` |
| Duplicate module or duplicate global symbol | `-EEXIST` |
| Name too long | `-ENAMETOOLONG` |
| Out of memory / resource limit | `-ENOMEM` |
| Module/image too large | `-E2BIG` |
| I/O error reading module | `-EIO` |
| Relocation overflow | `-ERANGE` |
| Busy/unload refused | `-EBUSY` |
| Permission/signature policy denial | `-EPERM` or `-EACCES` (see signing policy) |
| Unsupported machine/type | `-ENOEXEC` |

### Resource limits

v1 loader limits (tunable constants in the future loader implementation):

| Limit | Value | Error |
| --- | ---: | --- |
| Maximum `.ao` file size | 8 MiB | `-E2BIG` |
| Maximum loadable memory (text+rodata+data+bss) | 4 MiB | `-ENOMEM` |
| Maximum section count | 128 | `-EINVAL` |
| Maximum symbol count | 4096 | `-EINVAL` |
| Maximum relocation count | 16384 | `-EINVAL` |
| Maximum dependency count | 16 | `-EINVAL` |
| Maximum export count | 256 | `-EINVAL` |
| Maximum module name length | 32 bytes including NUL | `-ENAMETOOLONG` |
| Maximum symbol name length | 128 bytes including NUL | `-ENAMETOOLONG` |
| Maximum metadata string table | 16 KiB | `-EINVAL` |
| Maximum concurrent loaded modules | 64 | `-ENOMEM` |

The loader must enforce limits before allocating unbounded memory.

### Duplicate module handling

- A module whose name matches an already loaded module is rejected with
  `-EEXIST`.
- A different file with the same module name but different build ID is still
  a duplicate name and is rejected.
- Reload requires explicit unload first (when unload exists).

### Unload and reference counting

0.4.0 requirement; no unload code exists in 0.3.0.

- Every loaded module has a reference count.
- The module's own reference is held while its init has returned success and
  it is registered.
- Dependencies increment the dependency module's reference count.
- Explicit unload is permitted only when the module reference count is 1
  (only the loader's own reference) and no other module depends on it.
- Unload order: mark unloading, call `atto_module_exit`, remove exports,
  release dependency references, unmap/free memory, remove module record.
- Forced unload is not part of v1.
- Modules with no `exit` symbol are non-unloadable unless the loader
  explicitly supports "permanent" modules; v1 should mark them non-unloadable
  and return `-EBUSY` on unload attempts.
- The loader must serialize load/unload operations with a global module lock.

## Signing and integrity policy

This section defines the on-disk format and policy. No signature verification
code ships in 0.3.0.

### Signature section

When present, signatures are stored in an allocated-no section named
`.atto.sig` with type `SHT_PROGBITS` and no `SHF_ALLOC` flag.

```c
#define ATTO_MODSIG_MAGIC 0x534f4d41u /* 'AMOS' little-endian */
#define ATTO_MODSIG_VERSION 1u

struct atto_modsig_header {
  uint32_t magic;          /* ATTO_MODSIG_MAGIC */
  uint16_t header_version; /* 1 */
  uint16_t header_size;    /* sizeof(struct atto_modsig_header) */
  uint32_t hash_algo;      /* 1 = SHA-256 */
  uint32_t sig_algo;       /* 1 = Ed25519 */
  uint32_t key_id_len;
  uint32_t key_id_off;     /* offset to key identifier bytes */
  uint32_t sig_len;
  uint32_t sig_off;        /* offset to signature bytes */
  uint32_t payload_hash_len;
  uint32_t payload_hash_off; /* offset to raw hash bytes */
  uint32_t section_size;
};
```

### Hash and signature algorithms

| `hash_algo` | Value | Meaning |
| --- | ---: | --- |
| SHA-256 | 1 | SHA-256 over the signed payload. |

| `sig_algo` | Value | Meaning |
| --- | ---: | --- |
| Ed25519 | 1 | Ed25519 signature over the SHA-256 digest bytes. |

Other values are reserved and rejected by verifiers that do not support
them.

### Signed payload

The signed payload hash is computed over:

1. The ELF file bytes with the entire `.atto.sig` section contents replaced
   by zero bytes.
2. The `.atto.modinfo` `crc32` field treated as its normal value (it is part
   of the module identity).

This binds the signature to the module contents while allowing the signature
section to exist in the file. The exact canonicalization is part of the v1
tooling contract.

### Key identifiers and trust store

- `key_id` is an opaque byte string (recommended: SHA-256 fingerprint of the
  public key, 32 bytes).
- Trust store location concept (0.4.0 requirement): `/etc/atto/keys/modules/`
  in the root filesystem image, or a kernel-embedded key list compiled in for
  early boot modules. The kernel must not trust keys from writable
  untrusted paths without an explicit policy decision.
- Revocation: a revocation list file `/etc/atto/keys/modules/revoked` (0.4.0
  requirement) contains revoked key IDs, one hex fingerprint per line. A
  signature made by a revoked key is treated as invalid.

### Enforcement levels

| Level | Name | Behavior |
| --- | --- | --- |
| 0 | `off` | No signature check. Unsigned modules may load. Signed modules are not verified. |
| 1 | `warn` | Verify when a signature is present; log failures; load unsigned modules with a warning. |
| 2 | `enforce` | Require a valid signature by a trusted, non-revoked key. Unsigned or invalid modules are rejected. |

Default: `warn` for development builds, `enforce` for release builds once
signing tooling exists. For 0.3.0 there is no verification code, so the
effective behavior is "not implemented"; this policy becomes active when the
0.4.0 loader lands.

### Policy outcomes

| Condition | `off` | `warn` | `enforce` |
| --- | --- | --- | --- |
| Unsigned module | load | load + warning | reject `-EACCES` |
| Valid signature, trusted key | load | load | load |
| Valid signature, unknown key | load | load + warning | reject `-EACCES` |
| Invalid signature | load | reject `-EPERM` + log | reject `-EPERM` |
| Revoked key | load | reject `-EACCES` + log | reject `-EACCES` |
| Malformed `.atto.sig` | load | reject `-EINVAL` + log | reject `-EINVAL` |

## Versioning table

| Component | Version | Notes |
| --- | ---: | --- |
| This document | 1 | First `.ao` ABI specification. |
| `.atto.modinfo` header version | 1 | `struct atto_modinfo_header`. |
| Module ABI version | 1 | `abi_version` field; only supported value. |
| `.atto.sig` header version | 1 | Defined here, not implemented. |
| Relocation profile | x86_64-v1 | The six accepted relocation types listed above. |
| Entry point ABI | 1 | `atto_module_init` / `atto_module_exit`. |

Compatibility summary:

| Loader ABI support | Module `abi_version` | Result |
| --- | ---: | --- |
| 1 | 1 | Load (subject to other checks). |
| 1 | any other | Reject with `-EPROTONOSUPPORT`. |

## Example annotated `.ao`

This example describes a hypothetical module named `hello` (version
`1.0.0`) that imports `printk` from the kernel and exports `hello_ping`.

### Section table (illustrative)

| Index | Name | Type | Flags | Size | Notes |
| ---: | --- | --- | --- | ---: | --- |
| 0 | `` | `NULL` | 0 | 0 | ELF null section. |
| 1 | `.text` | `PROGBITS` | `ALLOC\|EXECINSTR` | 0x2a | `atto_module_init` and `hello_ping`. |
| 2 | `.rela.text` | `RELA` | `INFO_LINK` | 0x30 | Two relocations for `printk` refs. |
| 3 | `.rodata.str1.1` | `PROGBITS` | `ALLOC\|MERGE\|STRINGS` | 0x0e | `"hello: init\n\0"`. |
| 4 | `.atto.modinfo` | `PROGBITS` | 0 | 0xa8 | Metadata header + records + strings. |
| 5 | `.symtab` | `SYMTAB` | 0 | 0xa8 | Local/undef/global symbols. |
| 6 | `.strtab` | `STRTAB` | 0 | 0x3a | Symbol names. |
| 7 | `.shstrtab` | `STRTAB` | 0 | 0x4f | Section names. |

### Symbol table (illustrative)

| Name | Bind | Type | Shndx | Value | Meaning |
| --- | --- | --- | --- | ---: | --- |
| `` | LOCAL | NOTYPE | UNDEF | 0 | Null symbol. |
| `.text` | LOCAL | SECTION | 1 | 0 | Section symbol. |
| `printk` | GLOBAL | NOTYPE | UNDEF | 0 | Kernel import. |
| `atto_module_init` | GLOBAL | FUNC | 1 | 0x00 | Init entry point. |
| `hello_ping` | GLOBAL | FUNC | 1 | 0x20 | Exported function. |

### `.atto.modinfo` hex illustration

Offsets are relative to the start of `.atto.modinfo`. Values are little-endian.

```text
0000: 41 54 4d 4f 01 00 58 00  01 00 00 00 01 00 00 00  ATMO..X.........
0010: 00 00 00 00 00 00 00 00  00 00 00 00 01 00 00 00  ................
0020: 18 00 00 00 1e 00 00 00  00 00 00 00 00 00 00 00  ................
0030: 00 00 00 00 00 00 00 00  00 00 00 00 01 00 00 00  ................
0040: 70 00 00 00 24 00 00 00  2e 00 00 00 80 00 00 00  p...$...........
0050: 28 00 00 00 a8 00 00 00  78 56 34 12              (.......xV4.

0058: 00 68 65 6c 6c 6f 00 31  2e 30 2e 30 00 4d 50 4c  .hello.1.0.0.MPL
0068: 2d 32 2e 30 00 61 74 74  6f 5f 6d 6f 64 75 6c 65  -2.0.atto_module
0078: 5f 69 6e 69 74 00 68 65  6c 6c 6f 5f 70 69 6e 67  _init.hello_ping
0088: 00 61 74 74 6f 2d 31 00  00 00 00 00 00 00 00 00  .atto-1.........
0098: 7e 00 00 00 8a 00 00 00  00 00 00 00 00 00 00 00  ~...............
```

Annotated fields (illustrative values):

| Offset | Field | Value | Meaning |
| ---: | --- | --- | --- |
| 0x00 | `magic` | `0x4f4d5441` | `ATMO`. |
| 0x04 | `header_version` | 1 | v1 header. |
| 0x06 | `header_size` | 0x58 | 88 bytes. |
| 0x08 | `abi_version` | 1 | atto module ABI v1. |
| 0x0c | `module_version_major` | 1 | SemVer major. |
| 0x10 | `module_version_minor` | 0 | SemVer minor. |
| 0x14 | `module_version_patch` | 0 | SemVer patch. |
| 0x18 | `flags` | 0 | no signature. |
| 0x1c | `name_off` | 0x01 | `"hello"`. |
| 0x20 | `version_off` | 0x07 | `"1.0.0"`. |
| 0x24 | `license_off` | 0x0d | `"MPL-2.0"`. |
| 0x40 | `export_count` | 1 | one export record. |
| 0x44 | `export_off` | 0x70 | export record array. |
| 0x48 | `init_symbol_off` | 0x15 | `"atto_module_init"`. |
| 0x4c | `exit_symbol_off` | 0x00 | no exit. |
| 0x50 | `strtab_off` | 0x58 | metadata string table. |
| 0x54 | `strtab_size` | 0x28 | 40 bytes. |
| 0x58 | `section_size` | 0xa8 | 168 bytes. |
| 0x5c | `crc32` | `0x12345678` | example only; real CRC required. |

The export record at `0x70` points to `name_off="hello_ping"` and
`abi_tag_off="atto-1"`. The example is illustrative; a real file must have
correct record layout, offsets, and CRC32.

### Expected loader behavior for the example

1. Validate ELF64 `ET_REL` x86_64.
2. Parse `.atto.modinfo`, confirm ABI version 1.
3. Resolve undefined `printk` against kernel exports.
4. Apply two `R_X86_64_PC32`/`PLT32` relocations in `.text`.
5. Map `.text` RX and `.rodata` R.
6. Call `atto_module_init()`.
7. Register export `hello_ping`.

## Tooling checklist (0.4.0+)

The following tools are required for a complete `.ao` workflow. None exist in
0.3.0.

- [ ] `atto-ld` / link recipe: produce `ET_REL` `.ao` objects, emit
  `.atto.modinfo`, reject unsupported sections/relocations.
- [ ] Metadata generator: build `.atto.modinfo` from a manifest (name,
  version, license, deps, exports, entry points), compute CRC32.
- [ ] `atto-sign`: canonicalize payload, compute SHA-256, sign with Ed25519,
  write `.atto.sig`.
- [ ] `atto-inspect` / `atto-modinfo`: print ELF summary, metadata, exports,
  deps, relocations, and signature status.
- [ ] `atto-verify`: verify `.atto.sig` against a trust store.
- [ ] Kernel loader: implement the validation/load/unload path in this spec.
- [ ] Kernel export table: explicit exported-symbol registry with ABI tags.
- [ ] Build integration: CMake rule to compile a freestanding module and emit
  `.ao`.
- [ ] QEMU tests: valid load, missing symbol, bad ABI, bad relocation,
  duplicate module, unload/refcount, unsigned/enforced signature cases.
- [ ] Documentation: update this spec when the loader implementation fixes
  open questions.

## Open questions for 0.4.0

- **Kernel export mechanism**: how exports are declared in kernel code
  (macro, linker section, generated table) and how ABI tags are attached.
  No export mechanism exists in the current tree.
- **Module memory ownership**: whether loadable sections are allocated from
  the existing PMM/heap or a dedicated module arena; how virtual address
  range is reserved in the higher half.
- **Relocation scratch mapping**: how the loader temporarily makes text
  writable for relocations without violating W^X invariants globally.
- **Module lifecycle API**: whether load/unload is exposed via syscall,
  devnode, kernel command, or boot-time-only mechanism.
- **Dependency graph format**: whether version ranges beyond minimum
  major/minor/patch are needed.
- **In-tree module build**: how out-of-tree and in-tree modules are compiled
  against a kernel ABI header set.
- **Symbol namespace**: whether kernel exports are flat or prefixed
  (`atto_`, subsystem prefixes).
- **Unwind/debug info**: whether `.eh_frame` is ever needed for kernel stack
  traces; v1 rejects it.
- **SMP safety**: module init/exit concurrency, per-module state locking, and
  RCU/quiescence for unload.
- **Signing trust bootstrap**: where trusted keys live for boot-critical
  modules before a writable filesystem is available.
- **Compression/container**: whether `.ao` may be compressed in images; v1
  specifies uncompressed ELF only.
- **Audit/logging**: required kernel log messages for load, deny, and
  signature failures.
- **Compatibility with future Rust leaf modules**: confirm that Rust-produced
  `ET_REL` objects can satisfy this ABI without extra relocations.
