# atto

**atto** is a small, portable, Linux-like kernel.

The name comes from the SI prefix **atto-** (10⁻¹⁸, one quintillionth). It refers
to the scale of the project: the kernel is built from very small, simple, and
independent pieces, each doing exactly one thing.

## Overview

The project is at an early stage: the kernel boots, runs user programs, and
serves a small POSIX-like environment. It is not ready for general use.

The goal is a compact Unix-like kernel that:

- follows the Unix philosophy: small components, clear interfaces, "everything
  is a file";
- is portable across architectures and platforms;
- runs on real hardware, in emulators, and as a host port for debugging;
- stays understandable: it can be read in full and reasoned about.

atto is **Linux-like**, not Linux-derived. It is not a fork and does not aim for
binary compatibility. "Linux-like" describes the architecture: a monolithic
kernel with a VFS, a POSIX-style syscall interface, a unified driver model, and
per-architecture ports.

## Design principles

- **Portability.** The kernel is not tied to a single architecture.
  Machine-dependent code is isolated behind a narrow architecture interface;
  everything else is shared.
- **Small and understandable.** No features "just in case". A subsystem is
  added only when it is actually needed.
- **Clarity.** Simple code beats clever optimization. A clear failure is better
  than implicit behavior.
- **Familiar interfaces.** Where reasonable, atto follows established Unix and
  Linux conventions so that existing programs and tools can be ported without
  surprises.
- **Correctness first.** The kernel is the last line of defense. Invariants are
  documented, checked in debug builds, and never violated silently.

## Architecture

atto is a **monolithic kernel**, organized like Linux: core subsystems share a
single privileged address space and call each other directly through internal
interfaces. The user/kernel boundary is a stable syscall interface.

```text
                  user space
        ─── system call boundary ───
                  kernel/
        sched · time · signals · tasks
                    │
     fs/ ─ mm/ ─ net/ ─ ipc/ ─ security/
                    │
                 drivers/
                    │
                   arch/
        ──────────────────────────
                 hardware
```

| Subsystem | Directory | Responsibility |
| --- | --- | --- |
| Architecture | `arch/` | boot, traps and interrupts, MMU, context switching, SMP bring-up |
| Core kernel | `kernel/` | scheduler, timekeeping, locking, signals, syscalls, modules |
| Memory management | `mm/` | physical page allocator, slab allocator, virtual memory, mappings |
| Block layer | `block/` | block devices, I/O scheduling, partitions |
| Virtual file system | `fs/` | VFS, filesystems, mounts, page cache |
| Drivers | `drivers/` | buses, character and block devices, platform drivers |
| Networking | `net/` | sockets, protocols, network devices |
| IPC | `ipc/` | pipes, message queues, shared memory, semaphores |
| Security | `security/` | credentials, capabilities, hooks for access control |
| Crypto | `crypto/` | hashing, ciphers, random number generation |
| Library | `lib/` | generic data structures and helpers with no subsystem dependencies |
| Headers | `include/` | public kernel headers and the internal API |
| Initialization | `init/` | early boot entry and subsystem initialization |
| Tools | `tools/` | host-side build, image, and debugging tools |

Planned repository layout:

```text
arch/           per-architecture code (e.g. x86_64, aarch64, riscv64)
  <arch>/
    boot/       boot protocol and early setup
    kernel/     traps, context switch, SMP
    mm/         page tables, TLB, cache
    include/
block/          block layer
crypto/         cryptographic primitives
drivers/        device drivers, grouped by bus and class
fs/             VFS and filesystems
include/        kernel headers
init/           boot entry and initialization
ipc/            inter-process communication
kernel/         scheduler, time, locking, signals, syscalls
lib/            generic helpers
mm/             memory management
net/            network stack
security/       credentials and access control
tools/          host-side tooling
initramfs/      files packed into the boot initramfs
user/           user-mode programs and their linker script
cmake/          CMake toolchain files
third_party/    vendored headers and their licenses
Documentation/  design notes and subsystem documentation
```

The exact set of subsystems and the order in which they appear will be refined
as development progresses. The table describes direction, not a release plan.

### Portability model

Machine-dependent code lives only under `arch/<arch>/`. Each port implements a
small, documented interface: early console, interrupt controller, timer, page
table manipulation, context switching, and SMP startup. The rest of the kernel
is architecture-independent and must not include architecture-private headers.

## Status

Early development: the kernel boots on x86_64 via Limine, reaches the serial
console, manages memory, runs a preemptive scheduler, serves a VFS and cpio
initramfs, and starts a first user-mode init in its own address space through
`syscall`/`sysret`, with SMEP/SMAP, W^X, and KASLR where the CPU and
bootloader support them. A user-space init execs a minimal `/bin/sh` that can
fork and wait for external programs, read files through file descriptors, and
drop from root to a regular user. File descriptors are shared through `dup` and
`dup2`, anonymous pipes connect processes, the VFS supports directories with
`mkdir`, `unlink`, `stat`, `chdir`, and `getcwd`, `execve` passes `argc`,
`argv`, and `envp` to `main`, and a minimal signal interface delivers
termination signals. `fork` uses copy-on-write user pages, and user address
spaces are freed on `execve` and task exit. PCI devices are enumerated, and a
block layer serves SATA disks through AHCI, NVMe namespaces, and USB flash
drives through xHCI mass storage. AHCI, NVMe, and xHCI complete I/O through
MSI or MSI-X interrupts, with a polling fallback. MBR and GPT partitions appear
as `/dev/sda1`, `/dev/nvme0n1p1`, and similar nodes. USB HID and PS/2
keyboards feed the console, a polled PS/2 AUX pointer provides basic mouse
events, and Intel HDA plays a test tone. A read-write ext2 filesystem with
timestamps and sync is mounted at `/mnt`.
An IPv4 network stack provides Ethernet, ARP, ICMP, UDP, and a first TCP
implementation over virtio-net and e1000 devices, with a POSIX
`AF_INET`/`SOCK_DGRAM`/`SOCK_STREAM` socket subset, loopback, `ping`, a UDP
echo program, and a TCP echo test. A DHCP client and a DNS A-record resolver
are available as `dhcp` and `nslookup`. IPv6 provides link-local and static
global addressing, Neighbor Discovery, ICMPv6 echo, UDPv6, TCPv6, DNS AAAA
resolution, SLAAC from router advertisements, and `ping6`/`udpecho6`/
`tcpecho6`.
Boot messages and the shell are mirrored to a framebuffer text console and to
the serial port.

0.4.0 turns atto into a complete QEMU development target. musl is built as
`libc.so` with the `ld-atto` loader, `dlopen`, ASLR and RELRO; dash and the
utilities run dynamically. Kernel extensions use the signed `.ao` format
(ELF64 `ET_REL`, Ed25519, trust store, `off`/`warn`/`enforce`). FAT32 is
read-write and ISO9660 read-only on block devices, with `fsck_msdosfs` ported
from FreeBSD. procfs exposes process and memory state. virtio-gpu provides KMS
dumb buffers, page flip and a cursor, and a minimal Wayland compositor runs a
terminal and an image viewer. An in-kernel Wi-Fi simulator drives the 802.11
stack through scan, association, DHCP/DNS/TCP and reconnect. Real hardware is
still parked.

- [x] Boot on x86_64 via Limine
- [x] Serial console, panic path, and CPU exception handlers
- [x] GDT/TSS and LAPIC timer interrupts
- [x] Boot memory map, HHDM probe, and early physical page allocator
- [x] Kernel page-table mapping helper for MMIO
- [x] Per-process address spaces
- [x] W^X for user code/stack, NX MMIO, and SMEP/SMAP
- [x] KASLR and kernel relocation
- [x] Buddy physical page allocator
- [x] Slab allocator
- [x] Preemptive round-robin scheduler and kernel threads
- [x] VFS and initramfs/tmpfs
- [x] Syscall interface via syscall/sysret
- [x] User-space libc, init, and /bin/sh
- [x] User ELF loader and execve
- [x] Process model: fork, wait, multiple processes
- [x] File descriptors and open/close
- [x] Basic privilege separation: root/admin and regular users
- [x] Pipes, `dup`/`dup2`, and shared file descriptions
- [x] Directory operations: `mkdir`, `unlink`, `stat`, `chdir`, `getcwd`
- [x] `argc`/`argv`/`envp` passed to user `main`
- [x] Minimal signals with `kill` and `signal`
- [x] Copy-on-write `fork` and freed user address spaces
- [x] PCI enumeration, BAR mapping, MMIO, and contiguous DMA
- [x] Block layer with `/dev` block nodes
- [x] AHCI driver for SATA HDD/SSD
- [x] NVMe block driver
- [x] xHCI host controller and USB mass storage
- [x] MSI/MSI-X and interrupt-driven AHCI/NVMe I/O
- [x] xHCI MSI/MSI-X event ring
- [x] MBR and GPT partition parsing
- [x] USB HID boot keyboard and PS/2 keyboard
- [x] Polled PS/2 AUX pointer, used as a basic touchpad stand-in
- [x] Intel HDA output stream with a 440 Hz self-test tone
- [x] Read-write ext2 with timestamps and sync mounted at `/mnt`
- [x] Framebuffer text console with serial mirroring
- [x] Networking: Ethernet, ARP, IPv4, ICMP, UDP, sockets, loopback
- [x] virtio-net and e1000 drivers with QEMU user-mode and tap/bridge checks
- [x] TCP over IPv4 with listen/accept, loopback and host echo checks
- [x] DHCPv4 client and DNS A-record resolver with user tools
- [x] IPv6: link-local/global addressing, ND, ICMPv6, UDPv6, loopback
- [x] TCP over IPv6, DNS AAAA, SLAAC
- [x] Dynamic userland: `libc.so`, `ld-atto`, `dlopen`, ASLR, RELRO
- [x] Signed `.ao` kernel extensions with Ed25519 and a trust store
- [x] FAT32 read-write and ISO9660 read-only on block devices
- [x] procfs with processes, memory and mounts
- [x] `fsck_msdosfs` port with in-place repair
- [x] virtio-gpu KMS and a minimal Wayland desktop
- [x] In-kernel Wi-Fi simulator for the 802.11 stack
- [x] Licence and attribution audits in CI
- [ ] Ports to multiple architectures

## Building

Requirements: `clang`, `ld.lld`, CMake 3.20 or newer, Ninja, QEMU,
`xorriso`, `cpio`, `curl`, `tar`, `make`, and `sha256sum`.

The first configure downloads the pinned Limine release into
`external/limine` and verifies its SHA256 checksum.

```sh
cmake --preset x86_64-debug
cmake --build --preset x86_64-debug
```

Boot the resulting ISO:

```sh
./tools/run-qemu.sh build/x86_64-debug/atto.iso
```

Or use the CMake target:

```sh
cmake --build --preset x86_64-debug --target run
```

Run the boot smoke test:

```sh
./tools/smoke.sh build/x86_64-debug/atto.iso boot
```

Check that the kernel base changes across boots:

```sh
./tools/kaslr-check.sh build/x86_64-debug/atto.iso
```

Drive the user-space shell non-interactively, including fork/exec/wait, file
descriptors, pipes, directories, signals, and the root-to-user transition:

```sh
./tools/shell-check.sh build/x86_64-debug/atto.iso
```

Exercise the storage stack with a QEMU-attached raw image:

```sh
./tools/disk-check.sh build/x86_64-debug/atto.iso   # AHCI /dev/sda
./tools/nvme-check.sh build/x86_64-debug/atto.iso   # NVMe /dev/nvme0n1
./tools/usb-check.sh build/x86_64-debug/atto.iso    # USB /dev/usb0
./tools/partition-check.sh build/x86_64-debug/atto.iso
./tools/ext2-check.sh build/x86_64-debug/atto.iso   # /mnt ext2
./tools/ps2-check.sh build/x86_64-debug/atto.iso
./tools/usb-hid-check.sh build/x86_64-debug/atto.iso
./tools/fb-check.sh build/x86_64-debug/atto.iso
./tools/pointer-check.sh build/x86_64-debug/atto.iso
./tools/audio-check.sh build/x86_64-debug/atto.iso
./tools/net-check.sh build/x86_64-debug/atto.iso        # loopback
./tools/net-virtio-check.sh build/x86_64-debug/atto.iso # virtio-net
./tools/net-e1000-check.sh build/x86_64-debug/atto.iso  # e1000
./tools/tcp-check.sh build/x86_64-debug/atto.iso        # TCP echo
./tools/dhcp-check.sh build/x86_64-debug/atto.iso       # DHCP lease
./tools/dns-check.sh build/x86_64-debug/atto.iso        # DNS resolver
./tools/net6-virtio-check.sh build/x86_64-debug/atto.iso # IPv6 virtio
./tools/net6-e1000-check.sh build/x86_64-debug/atto.iso  # IPv6 e1000
```

The network checks cover loopback UDP and ICMP, NIC detection, the gateway
ARP/ICMP path, and host UDP echo. An optional tap/bridge L2 check needs root:

```sh
ATTO_SUDO_PASSWORD_FILE=/path/to/pass \
  ./tools/l2-check.sh build/x86_64-debug/atto.iso virtio
ATTO_SUDO_PASSWORD_FILE=/path/to/pass \
  ./tools/l2-check6.sh build/x86_64-debug/atto.iso virtio
```

See the interactive [kernel map](Documentation/kernel-map.html) and
[Documentation/storage.md](Documentation/storage.md),
[Documentation/framebuffer.md](Documentation/framebuffer.md),
[Documentation/input.md](Documentation/input.md),
[Documentation/audio.md](Documentation/audio.md),
[Documentation/network.md](Documentation/network.md),
[Documentation/tcp.md](Documentation/tcp.md),
[Documentation/dhcp-dns.md](Documentation/dhcp-dns.md),
[Documentation/ipv6.md](Documentation/ipv6.md),
[Documentation/roadmap-1.0.md](Documentation/roadmap-1.0.md),
[Documentation/release-0.4.0.md](Documentation/release-0.4.0.md),
[Documentation/release-0.5.0.md](Documentation/release-0.5.0.md),
[Documentation/release-0.6.0.md](Documentation/release-0.6.0.md),
[Documentation/tls.md](Documentation/tls.md),
[Documentation/apkg.md](Documentation/apkg.md),
[Documentation/multiplexing.md](Documentation/multiplexing.md),
[Documentation/namespaces.md](Documentation/namespaces.md),
[Documentation/debugging.md](Documentation/debugging.md),
[Documentation/soak.md](Documentation/soak.md),
[Documentation/syscall-abi.md](Documentation/syscall-abi.md),
[Documentation/ao-abi.md](Documentation/ao-abi.md),
[Documentation/fat32.md](Documentation/fat32.md),
[Documentation/iso9660.md](Documentation/iso9660.md),
[Documentation/procfs.md](Documentation/procfs.md),
[Documentation/wifi-sim.md](Documentation/wifi-sim.md),
[Documentation/wayland.md](Documentation/wayland.md),
[Documentation/ci.md](Documentation/ci.md), and the interactive
[kernel map](Documentation/kernel-map.html) for details.

For an interactive shell, use the run target or `tools/run-qemu.sh` directly
and type at the `atto# ` prompt.

Panic and exception self-tests are separate builds:

```sh
cmake -S . -B build/x86_64-test-panic -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/x86_64-toolchain.cmake \
  -DATTO_TEST_PANIC=ON
cmake --build build/x86_64-test-panic
./tools/smoke.sh build/x86_64-test-panic/atto.iso panic
```

Use `-DATTO_TEST_EXCEPTION=ON` and the `exception` smoke mode to test the
page-fault path.

## Contributing

The project is open to ideas, discussions, and patches. See
[CONTRIBUTING.md](CONTRIBUTING.md) for the workflow, coding style, and commit
conventions.

All code, comments, commit messages, issues, and documentation are written in
English.

## License

The project is distributed under the **Mozilla Public License 2.0** (MPL-2.0).
The full text is in [LICENSE](LICENSE).

MPL-2.0 is a file-level copyleft license: modifications to project files must
remain under MPL-2.0, but the code can be combined with differently licensed
code in a larger work. New source files should carry the standard notice:

```c
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
```

---

atto — 10⁻¹⁸. Small steps.
