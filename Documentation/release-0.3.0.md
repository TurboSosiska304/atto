# atto 0.3.0 plan

Theme: **dynamic userland**.

0.3.0 follows the Linux x86_64 ABI and the static musl/dash milestone. It
adds file-backed mappings, a dynamic loader, shared libraries, and `dlopen`.

## Scope

- File-backed `mmap` for ELF segments and shared objects, with a small page
  cache and clean `munmap`/`mprotect` semantics.
- ELF interpreter support (`PT_INTERP`), PIE executables, and auxv entries
  (`AT_PHDR`, `AT_ENTRY`, `AT_BASE`, `AT_PHNUM`, `AT_PAGESZ`).
- musl dynamic build: `libc.so` plus the `ld-musl-x86_64.so.1` interpreter.
- `DT_NEEDED` loading, `R_X86_64_RELATIVE`, `GLOB_DAT`, and `JUMP_SLOT`
  relocations, symbol lookup, `DT_HASH`/`GNU_HASH`, `RPATH`/`RUNPATH`.
- Shared-library TLS modules.
- ELF `ET_DYN` shared objects with `.so` names, produced by musl. The `.so`
  suffix is a tooling convention; the format is standardized ELF, not a
  Linux-owned file format. glibc binary compatibility is not promised.
- `dlopen`, `dlsym`, `dlclose`, and `dlerror` for the common non-lazy case.
- ASLR for shared objects and PIE, NX/W^X, RELRO, and no text relocations.
- Tests: shared `hello`, two dependent libraries, `dlopen`, missing library,
  RPATH, multiple processes, and a static-vs-dynamic boot comparison.

## Deferred

- Lazy binding/PLT trampolines (eager binding is acceptable first).
- `LD_PRELOAD`, `LD_AUDIT`, `dladdr` beyond best effort.
- Full GNU symbol versioning and `ldconfig` caching.
- File-backed `MAP_SHARED` writes and mmap of block devices.
- Package manager and coreutils; these follow after the dynamic loader.
- Kernel extensions (`.ao`) loader, symbol exports, signing code, and
  tooling; a separate later milestone (the ABI document is done in 0.3.0).

## Method

1. Extend the Linux ABI memory calls with file-backed mappings.
2. Add the ELF shared-object loader and interpreter entry path.
3. Build musl as a shared library and place the loader in the initramfs.
4. Port a small dynamic program, then a two-library program, then `dlopen`.
5. Wire ASLR/RELRO checks and update the QEMU test matrix.

## Release gate

- Static musl + dash still pass all 0.2.0 checks.
- A PIE binary and a shared library run from the image.
- `dlopen`/`dlsym`/`dlclose` pass with correct error handling.
- Missing-library and bad-relocation paths fail cleanly, without panic.
- ASLR actually changes library load addresses between boots.
- Per-push CI builds dynamic musl; nightly runs the full matrix and L2.
- License notices for musl and dash are shipped with the image.

## Licensing

- musl is MIT; its dynamic loader stays in a separate userland directory with
  the upstream notice and license text.
- dash is BSD-style; preserve its notice.
- GNU coreutils are GPL and remain a separate, explicit decision for a later
  milestone.
- The syscall ABI is independently implemented; no Linux kernel code is copied.

## Status

- LAPIC timer calibration landed on x86_64: PIT channel 2 calibrates a real
  100 Hz scheduler tick at boot, BSP/AP timers use the calibrated count, and
  kernel time conversions use the shared `LAPIC_TIMER_HZ` rate. See
  `Documentation/timers.md`.
- Host-side unit tests cover pure helpers (string, page_ref, checksum) via
  CTest; CI and nightly run them without QEMU. See
  `Documentation/unit-tests.md`.
- Dynamic userland groundwork landed: `MAP_PRIVATE` file-backed `mmap`
  (eager page population, EOF zero-fill, page-aligned offset), refcount-aware
  `munmap`/`mprotect` on those mappings, and ELF `ET_DYN`/`PT_INTERP` loader
  plumbing with Linux-style auxv (`AT_BASE`/`AT_ENTRY`/`AT_PHDR`/`AT_PHNUM`).
  `tools/interp-check.sh` runtime-tests PT_INTERP handoff with a tiny ET_DYN
  stub interpreter (no relocations/libc). The real dynamic linker, shared
  libraries, `dlopen`, ASLR, and RELRO remain 0.4.0 work. See
  `Documentation/dynamic-base.md`.

- Signal frame delivery landed for x86_64: `rt_sigaction` stores
  handler/flags/restorer/mask, `rt_sigprocmask` manages blocked masks, signals
  are delivered on syscall return to user mode via a Linux `rt_sigframe`, and
  `rt_sigreturn` restores GPR/FPU state and mask. A kernel RX trampoline
  provides a default restorer when userspace omits `SA_RESTORER`. `sigaltstack`,
  `SA_RESTART`, and queued signal payloads are still limited. See
  `Documentation/signals.md`.
- POSIX job control landed in minimal form: process groups and sessions
  (`setpgid`/`getpgid`/`setsid`/`getsid`), console foreground process group
  (`TIOCGPGRP`/`TIOCSPGRP`), stop/continue default actions, `wait4` with
  `WUNTRACED`/`WCONTINUED`, Ctrl-Z/SIGTSTP for the foreground group, and atto
  shell `jobs`/`fg`/`bg`/`&`. Real X1 validation is still pending. See
  `Documentation/job-control.md`.
- The `.ao` kernel-extension ABI document is done (0.3.0 scope: documentation
  only). It defines the `ET_REL` container, `.atto.modinfo` metadata,
  relocations, validation, and signing policy as the contract for the 0.4.0
  loader. No loader/signing code ships in 0.3.0. See
  `Documentation/ao-abi.md`.

- Wi-Fi (Intel 8265) hardware bring-up landed but is not complete. The whole
  OpenBSD `iwm` driver (v1.419, ISC), register header (v1.70) and var header
  are vendored verbatim under `drivers/third_party/openbsd-iwm/`. The
  pre-alive path is reference-derived: PCI/MSI, TLV parsing, APM
  (`iwm_apm_init`/`iwm_apm_config` copied verbatim), `nic_config`, legacy RX,
  TX init, MAC shadow, host-ready (`NIC_READY` + `OS_ALIVE`), INIT image in
  per-image section lists (CPU1/CPU2 with their own separators), and the
  bounded alive wait. On the X1 the device accepts and secure-boot verifies
  the INIT image (`FH_UCODE_LOAD_STATUS=0xffffffff`, `verf=completed`), but
  the ALIVE notification is never delivered, so scan, association, WPA2,
  DHCP and reconnection are **not** implemented. The firmware image does not
  expose error/event-log TLVs, so the ucode cannot be queried that way.
  Post-load verification shows every INIT section present in SRAM
  (`srcload ... match=yes`), yet the secure-boot CPU statuses read `0x0`
  (verification never completes) and the CPU never starts. The same machine
  runs this exact firmware (`8265-36.ucode`, build `c8e8e144`) successfully
  under Linux `iwlwifi`, so the hardware and the image are fine and the
  difference is in our load/start sequence. This is the documented 0.3.x
  blocker for Wi-Fi. Intel firmware is not redistributed; the driver only
  runs when a local firmware file is provided at build time.
- A Rust leaf for 802.11 is present: `rust/net80211/` builds for
  `x86_64-unknown-none` with no third-party crates and links into the kernel
  behind `ATTO_RUST_NET80211` (off by default). It provides frame parse/build,
  IE iteration, beacon parsing, a C-driven STA state machine, EAPOL/WPA2
  handshake state and CCMP header helpers, with crypto and key installation
  delegated to C callbacks. It does not drive a radio yet.
- `ATTO_ACPI_AML_WALK` (on by default) allows building fast test images
  without the DSDT/SSDT walk.
- I2C touchpad groundwork: LPSS DesignWare I2C controller driver, HID-over-I2C
  helpers, a host-tested HID report-descriptor parser and a non-fatal
  initialisation path. ACPI `_CRS` resolution, HIDI2C probing and the input
  mapping (multitouch, click, two-finger scroll) are still in progress; the
  PS/2 mouse remains the working pointer and is never disabled.
- USB NIC drivers for RTL8153 and AX88179 are present as code: shared xHCI
  bulk glue, netdev registration, RX/TX and hotplug teardown, with vendored
  register headers from OpenBSD (`ure`, `axen`) under `drivers/third_party/`.
  They are **hardware-unverified**; QEMU models neither chip, so no DHCP/TCP
  result is claimed.
- Power management is partially landed: FADT parsing, power-device
  diagnostics, an ACPI EC driver with bounded transactions, SCI/GPE dispatch
  with ACPI mode enable, and S3 save/restore hook scaffolding. Battery/AC
  values are only static `_STA` presence plus raw EC bytes (vendor-specific,
  not interpreted); lid state remains unknown without `_LID`/GPE/GPIO data.
  S3 entry is refused until `\_S3` `SLP_TYP` can be evaluated.
- Per-push CI and nightly run the build matrix, four L2 variants, host unit
  tests, static analysis and a long SMP check. Static analysis found a real
  out-of-bounds write in the signal table (`NSIG` 64 versus 32 handler slots);
  it is fixed by rejecting signal numbers `>= ATTO_NSIG` until the table and
  its allocator sizing can grow together. CI also exposed a real PT_INTERP
  portability bug: `interpmain` was built as PIE on default-PIE toolchains and
  the kernel double-biased ET_DYN images whose PT_LOAD vaddrs were not zero
  based; both the build flag and the load-bias computation are fixed.

### Known limitations

- Wi-Fi stops at the firmware ALIVE handshake; nothing above the driver is
  wired yet.
- Real-time signals 32..63 are rejected with `-EINVAL`.
- The I2C touchpad and the USB NICs are hardware-unverified.
- Suspend/resume is not implemented; S3 entry is refused.
- USB port 15 on the X1 still fails reset during enumeration.

## Release gate

- Per-push CI and the manual nightly both completed successfully on the same
  revision (`d0d4dfa`): build matrix, clang-format, static analysis, host unit
  tests, QEMU checks, four L2 variants and the long SMP stress.
- Tag: `v0.3.0`.
