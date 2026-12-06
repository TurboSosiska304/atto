# atto design

This document records the architectural decisions made before the first code
landed. It is a working agreement, not a specification frozen forever.

## Status

The first boot milestone, GDT/TSS, kernel page-table mapping, the LAPIC
timer, a buddy physical page allocator, a slab allocator, a preemptive
round-robin scheduler with kernel threads, a small VFS, a cpio initramfs, and a
first user-mode init are implemented. The init runs in its own PML4 and uses
`syscall`/`sysret` for write and exit. User code is read-only and executable,
user stacks and MMIO are NX, SMEP/SMAP are enabled when CPUID reports them, and
the kernel is a relocatable PIE with KASLR. A user-space libc, init, and a
minimal `/bin/sh` now run on top of an ELF loader and `execve`. The shell can
`fork`, `exec`, and `wait` for external programs, use file descriptors through
`open`/`read`/`close`, and drop from root to a regular uid. Pipes, `dup`/`dup2`,
directory operations (`mkdir`, `unlink`, `stat`, `chdir`, `getcwd`), `argc`/
`argv`/`envp` passing, minimal signals, copy-on-write `fork`, and freed user
address spaces are implemented too. PCI enumeration, uncached MMIO mappings,
contiguous DMA buffers, a block layer, AHCI and NVMe block drivers, and an
xHCI USB mass storage driver are implemented. The storage drivers poll their
hardware and expose block devices under `/dev`. Next are partition tables,
on-disk filesystems, interrupt-driven I/O, networking, and more POSIX
syscalls.

## Platform

- **First target:** x86_64.
- **Bootloader:** Limine, pinned and verified by checksum.
- **Fallback:** a small UEFI loader, after the first kernel milestones.
- **Primary test environment:** QEMU `q35`.
- **Other architectures:** x86_64 only for now. Portability boundaries are kept
  clean so aarch64 or riscv64 can be added later.

## Kernel model

- Monolithic, Linux-like kernel: core subsystems share one privileged address
  space and call each other through internal interfaces.
- Higher-half kernel with the Limine Higher Half Direct Map (HHDM).
- 4-level paging initially.
- The kernel is linked as a static PIE (`ET_DYN`) at a low virtual base.
  Limine applies the relocation slide, processes `R_X86_64_RELATIVE`
  relocations, and randomizes the kernel virtual base with `kaslr: yes`. The
  runtime base comes from the Limine Executable Address feature.
- POSIX subset with atto's own syscall numbers and structures. Linux binary
  compatibility is not a goal for the first milestones.
- The user/kernel ABI is kept clean so a Linux-compatible syscall shim can be
  added later for musl.
- Own libc and init first; musl is a later compatibility target.
- User programs are static `ET_EXEC` ELF64 binaries linked at `0x400000`, with
  a stack at `0x800000`. The kernel loads their `PT_LOAD` segments and starts
  them in a fresh address space.
- The shell is a user-space `/bin/sh`; there is no kernel shell.
- Processes have a pid, parent, exit status, a copied address space on `fork`,
  and a small per-process file-descriptor table. `wait` reaps zombie children.
- File-descriptor entries point to refcounted `struct file` objects shared by
  `fork`, `dup`, and `dup2`. The object records the type (console, VFS, pipe),
  flags, and shared offset.
- Initial user tasks run as root (uid 0); `setuid` lets root drop to a regular
  uid, and the VFS enforces permission bits afterwards.
- Uniprocessor first. SMP is a separate milestone using LAPIC/IOAPIC and AP
  bring-up.
- Built-in kernel only. Loadable modules are not implemented, but subsystem
  boundaries should not prevent adding them later.

## Memory

- Limine HHDM for physical memory access.
- Early bump allocator, then a buddy page allocator, then a slab allocator for
  kernel objects.
- Virtual memory: higher-half kernel, user space in the lower half, W^X once
  paging is under kernel control.
- Each user process gets its own PML4. The kernel copies the higher-half and
  HHDM entries into every process so the kernel can keep running after a CR3
  switch. Kernel mappings added later must be propagated explicitly.
- `fork` is copy-on-write: user data pages are refcounted, mapped read-only
  with a software COW bit, and copied lazily on a write fault. User address
  spaces are destroyed on `execve` and when a task is reaped, freeing data
  pages and page-table pages.
- Device MMIO is mapped into a dedicated uncached kernel window before user
  address spaces are created, so every process inherits the mapping.
- DMA buffers are physically contiguous allocations from the buddy allocator,
  zeroed before use and released with the matching size.
- Stack canaries and W^X as soon as paging is active.
- SMEP/SMAP when entering user mode.
- KASLR once the kernel is relocatable.

## Scheduling

- Preemptive round-robin with priorities for the first implementation.
- The policy is isolated behind a scheduler-class interface: enqueue, dequeue,
  pick-next, and tick. MLFQ or EEVDF can replace the policy later without
  touching context switching, wait queues, or SMP code.
- Kernel threads and user processes share the same task structure.
- Idle task per CPU when SMP arrives.

## Syscalls

- `syscall`/`sysret` entry on x86_64.
- Negative `errno` return convention.
- Own syscall table; no Linux syscall numbers in the core ABI.
- Pointer validation and user-copy helpers are mandatory before user mode.
- `execve` builds the standard initial user stack: `argc`, `argv` pointers, a
  NULL terminator, `envp` pointers, and a final NULL. libc `_start` reads it
  and calls `main(argc, argv, envp)`.

## Pipes and signals

- An anonymous pipe is a 4 KiB ring buffer shared by a read `struct file` and
  a write `struct file`. Reads and writes block while the buffer is empty or
  full, and the pipe is freed when both ends close.
- Signals are minimal: a per-task pending signal and a 32-entry handler table.
  `kill` sends a signal, `signal` installs `SIG_DFL` or `SIG_IGN`, and
  `SIGTERM`, `SIGKILL`, and `SIGSEGV` terminate by default. Handler delivery
  and `sigreturn` remain future work.

## Interrupts and time

- APIC/LAPIC from the start; BSP only until SMP.
- IOAPIC for external interrupts.
- LAPIC timer for scheduling ticks.
- IDT with dedicated exception stubs and a double-fault path.
- Interrupt handlers are short; deferred work runs in task context.

## Drivers

Order of work:

1. serial console;
2. LAPIC timer;
3. PS/2 keyboard;
4. framebuffer text console;
5. PCI enumeration and BAR mapping;
6. AHCI and NVMe storage;
7. xHCI and USB mass storage.

The first storage drivers poll their hardware; MSI, MSI-X, and IOAPIC routing
come later. The serial console remains the primary debug output even after
the framebuffer exists.

## Storage

- Drivers register a `struct block_device` with a name, sector count, sector
  size, and read/write operations. The block layer adds byte-oriented helpers
  and publishes `/dev/<name>` nodes.
- AHCI handles SATA HDD/SSD devices with READ/WRITE DMA EXT. NVMe uses one
  admin queue and one I/O queue pair with PRP1 transfers. USB mass storage
  uses the bulk-only transport with SCSI READ(10)/WRITE(10).
- Device names are `sda`, `sdb`, ..., `nvme0n1`, and `usb0`, so transports can
  coexist.
- Polling is deliberate for the first milestone: it avoids interrupt routing
  while the data path is being validated.
- The whole device is exposed as one block node. Partition tables and
  filesystems are separate work.

## Filesystems

- VFS first, with an initramfs/tmpfs as the root filesystem.
- Initramfs files are page-backed and read-only; the VFS exposes raw data for
  the user ELF loader.
- VFS nodes carry `uid`, `gid`, and permission bits. Root bypasses checks;
  regular users use owner/group/other bits.
- The block layer exists; partition tables and ext2/FAT are next.
- The VFS interface should not assume a block device.

## Networking

Deferred until the VFS and userland exist. The socket interface will be
designed with the VFS, but no network stack is part of the early milestones.
Loopback and UDP are the first optional steps; a full TCP/IP stack comes later.

## Security

- W^X and stack canaries with paging.
- SMEP/SMAP when user mode starts.
- KASLR for the kernel virtual base; Limine also randomizes the HHDM base.
- No ambient authority: credentials and capability checks are part of the
  syscall boundary design.
- Kernel and user pointers are never trusted across the boundary.

## Rust

- Rust is limited to leaf modules behind a C ABI: drivers, filesystems, crypto,
  and similar isolated components.
- Stable Rust, `no_std`, no third-party crates initially.
- The kernel stays at least 80% C outside assembly and build files.
- Rust modules must not own core scheduling, memory-management, or syscall
  policy.

## Build and test

- CMake with clang and ld.lld; Ninja is the default generator.
- Pinned Limine download with SHA256 verification.
- A bootable ISO target and a QEMU run target.
- QEMU smoke tests check a serial boot marker and a clean halt.
- Host unit tests for architecture-independent code once such code exists.
- Formatting is checked with the repository `.clang-format`.

## Milestones

1. Boot through Limine, initialize serial, load an IDT, and panic cleanly.
2. GDT/TSS, exception coverage, LAPIC timer, and keyboard input.
3. Physical memory, paging, HHDM, buddy and slab allocators.
4. Kernel threads and the round-robin scheduler.
5. VFS, initramfs, syscalls, and the first user-mode process.
6. Own libc, init, shell, and the Linux syscall shim for musl.
7. SMP, PCI, virtio, block layer, ext2.
8. Networking, starting with loopback and UDP.
