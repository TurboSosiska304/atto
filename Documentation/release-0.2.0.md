# atto 0.2.0

Theme: **multi-core POSIX and the first real-hardware boot**.

**Status: released as `v0.2.0` on 2026-12-08 at `1ef81c5`.**
<https://github.com/TurboSosiska304/atto/releases/tag/v0.2.0>

The QEMU/OVMF gate and per-push CI were green before the tag. Real-X1
validation runs in parallel; fixes found there ship as `0.2.x` patches and do
not reopen the release. The text below is the original plan, kept for
history, with the released status noted where it differs.

## 1. SMP and synchronization

Status: the SMP foundation is merged in `mainline` (AP bring-up on all MADT
CPUs, per-CPU state, IPIs, TLB shootdown, SMP scheduler, spinlocks, short
stress). Wait queues/select/poll, pthreads/TLS, the Linux-compatible ABI, and
the static musl/dash ports with per-task FPU/SSE state are merged.

- Parse the MADT and start every CPU listed there, including SMT siblings
  (8 logical CPUs on the ThinkPad X1 Carbon Gen6).
- Per-CPU GDT/TSS/kernel stacks and per-CPU scheduler state.
- LAPIC/IOAPIC routing, IPIs, TLB shootdown.
- Spinlocks, read-write locks, atomics, and a lock-order audit across MM,
  VFS, scheduler, and networking.
- No CPU hotplug in 0.2.0.

Acceptance:

- QEMU boots with 4 vCPUs and with the host's CPU count.
- Short SMP stress run with many tasks, IPIs, TLB activity, and network
  traffic: no panic, lost wakeup, or deadlock. The one-hour stress mode is
  not required for subagents during development; it runs in the nightly
  full build at 00:00 MSK and before release candidates and major releases.
- CPU-bound test on 4 cores shows real parallel speedup over 1 core.
- Lock audit has no unresolved findings.

## 2. POSIX, wait queues, threads

- Wait queues replace polling for pipes, sockets, `read`/`write`, `wait`,
  console input, and block I/O.
- `select`, `poll`, `fcntl`, and `O_NONBLOCK` for files and sockets.
- `nanosleep` and `clock_gettime` with a monotonic clock.
- Socket options: `SO_REUSEADDR`, `SO_ERROR`, `SO_RCVTIMEO`,
  `SO_SNDTIMEO`, `getsockname`, `getpeername`.
- No `shutdown`, `epoll`, socket keepalive, or linger in 0.2.0.

pthreads:

- `clone`-based 1:1 user threads.
- `pthread_create`, `pthread_join`, `pthread_exit`, `pthread_self`.
- Per-thread kernel stack, TLS, and `errno`.
- `pthread_mutex_*` and `pthread_cond_*`, backed by a futex syscall.
- No detach, cancellation, cleanup handlers, or user-selectable attributes.

## 3. Userland

- User-facing syscalls switch to the **Linux x86_64 syscall ABI**: Linux
  numbers and Linux-compatible semantics. This intentionally breaks the
  v0.1.0 custom numbering; all atto user programs are rebuilt from source.
- Port **musl** as the static libc.
- Port **dash** as the shell.
- Keep the existing atto test programs working.
- Static linking only; no dynamic linker in 0.2.0.
- Coreutils are intentionally deferred; do not block 0.2.0 on `ls`/`cp`/
  `grep` and friends.

## 4. Networking

- RX interrupts/MSI/MSI-X for virtio-net and e1000; polling remains a
  fallback.
- DHCP lease renewal and rebind, including NAK handling.
- The POSIX socket options and `select`/`poll` integration above.
- USB network tethering on the real ThinkPad. The target device is the
  user's Pixel 7 Pro (`18d1:4eeb`), which Linux exposes as `cdc_ncm`; the
  driver also supports CDC-ECM and RNDIS for QEMU/other gadgets. RTL8153/
  AX88179 docks and the Intel I219-V are not part of the 0.2.0 gate.
  Status: xHCI USB network driver added (`usb0`) with CDC-ECM, CDC-NCM
  (NTH16/NDP16), and RNDIS (encapsulated control, 44-byte packet header).
  `tools/usb-net-check.sh` validates RNDIS end-to-end in QEMU (`qemu-xhci` +
  `usb-net`: `usb0` enumeration, DHCP, gateway ICMP, DNS attempt). QEMU
  `usb-net` on this host exposes RNDIS, not CDC-ECM/NCM, so CDC-ECM/NCM QEMU
  coverage is not claimed. Pixel 7 Pro NCM (`18d1:4eeb`) remains implemented
  but hardware-pending (needs physical access).
- Deferred to 0.3.0: Wi-Fi/Intel 8265, TCPv6, DNS AAAA/CNAME, SLAAC/router
  discovery, and IPv6 fragmentation.

## 5. Hardware: ThinkPad X1 Carbon Gen6

Target machine: ThinkPad X1 Carbon Gen6 (20KG family), UEFI, Intel 8th
generation CPU, NVMe, Intel HDA/Realtek codec.

Status update (UEFI/USB/framebuffer): QEMU/OVMF UEFI boot checks, a GPT FAT32
USB image target (`atto-usb.img`), and defensive Limine framebuffer selection
are implemented. The checks cover serial shell reachability and framebuffer
rendering over BIOS and OVMF GOP. Real ThinkPad X1 Carbon Gen6 validation is
still pending hardware access; see [uefi.md](uefi.md).

Must work in 0.2.0:

- UEFI boot from a USB drive to the shell through Limine.
- Internal PS/2 keyboard (i8042 driver implemented; QEMU `sendkey` check
  passes; real X1 validation pending).
- Limine framebuffer console.
- Intel HDA output with a synthesized **Bach Minuet**, about 15 seconds,
  48 kHz/16-bit stereo, generated from a note table (no embedded recording).
- USB mouse and USB hub.
- USB CDC-NCM tethering with the Pixel 7 Pro; no dock or USB-Ethernet
  adapter is currently available.

Not in 0.2.0:

- Internal I2C HID touchpad (Elan/ALPS), fingerprint reader.
- Intel UHD 620 / i915, external monitor output.
- Wi-Fi.
- NVMe root is optional; USB boot plus initramfs is sufficient.

## 6. Graphics (QEMU)

- `virtio-gpu` PCI driver: device init, modeset, framebuffer resource,
  damage/transfer, and hardware cursor.
- No windows, compositor, or GUI toolkit in 0.2.0.
- On the ThinkPad, graphics remains the Limine framebuffer.

Status: initial virtio-gpu driver merged on the `virtio-gpu` branch (modern
PCI transport, control/cursor queues, GET_DISPLAY_INFO modeset with 1024x768
fallback, BGRA/XRGB scanout, cursor resource/update/move). `tools/virtio-gpu-check.sh`
is added; execution requires a QEMU build with `virtio-gpu-pci` (not present in
the current dev QEMU).

## 7. CI and verification

GitHub Actions:

- Per push/PR: Debug build, smoke, unit tests, and static analysis on
  changed files.
- Nightly at 00:00 MSK: build everything, run the full QEMU matrix, L2
  IPv4/IPv6 for virtio-net and e1000, and the one-hour SMP stress run. A
  successful run moves the rolling `dev` tag; a failed run waits for
  next-day triage and does not block development. See
  [ci.md](ci.md).
- Sanitizer and static-analysis jobs must be green for the release commit.

Unit tests:

- allocators and page tables;
- lists, queues, hash maps, and parsers;
- IPv4/IPv6/TCP/UDP/DHCP/DNS packet codecs;
- ext2 and partition parsers.

No network/FS fuzzing in 0.2.0.

## 8. Release gate

v0.2.0 is cut when all of the following are true on one commit:

1. All SMP acceptance tests pass, including the short stress run. The
   one-hour stress is not a subagent-development gate; it runs in the
   nightly 00:00 MSK full build and before release candidates and major
   releases.
2. Wait queues and `select`/`poll` have no busy-poll paths left in the
   covered subsystems.
3. pthread create/join/exit/TLS, mutex, and cond tests pass.
4. musl + dash boot and run from the image; coreutils are not required.
5. RX MSI works for virtio-net; e1000 implements MSI with a polling
   fallback because QEMU's 82540EM exposes no MSI capability. DHCP
   renew/rebind passes. e1000 MSI on real hardware is hardware-pending.
6. UEFI USB boot, PS/2 keyboard, Limine framebuffer, HDA Minuet, USB HID,
   and virtio-gpu modeset/cursor pass the QEMU/OVMF checks. X1 validation
   and Pixel 7 Pro CDC-NCM tethering are hardware-pending. USB hub support
   is deferred to 0.3.0.
7. virtio-gpu modeset and cursor pass the QEMU check.
8. Per-push CI, nightly CI, and clang static analysis are green. The
   unit-test harness is deferred to 0.3.0.
9. Documentation, `STATE.md`, and known limitations are current.

## ABI decision

The 0.2.0 userland ABI is Linux x86_64, not the historical atto numbering.
The kernel keeps internal helper names, but the syscall table, struct layouts,
flags, errno returns, `clone`/`futex`, `mmap`/`brk`, signals, and `ioctl`
follow Linux. This is the porting contract for musl, dash, and future
Linux-adjacent software.

## Out of scope for 0.2.0

TCPv6, DNS AAAA, SLAAC, Wi-Fi, Intel i915, external monitors, I2C HID
touchpads, fingerprint readers, GUI windows, ARM64/RISC-V, HDA recording,
dynamic linking, Intel I219-V/e1000e, RTL8153/AX88179 USB-Ethernet
adapters, and basic coreutils (`ls`, `cp`, `grep`, and the rest) are
deferred.
