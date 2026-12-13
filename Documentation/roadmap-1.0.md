# Roadmap to 1.0

This document fixes the shape of the last releases before 1.0. It is a
direction, not a promise of dates. Individual scope documents are written when
a release starts.

## Shape

| Release | Theme | Hardware |
| --- | --- | --- |
| 0.6.0 | Ecosystem and POSIX: TLS, `.apkg` packages, multiplexing, namespaces/cgroups, kernel debugging | parked |
| 0.7.0 | Kernel completeness: finish everything deferred, userspace and security work | parked |
| 0.8.0 | Kernel hardening and scale: SMP and memory matrices, performance, fault injection, ABI freeze | parked |
| 0.9.0 | Hardware bring-up on the reference machine | X1 mandatory, work PC bonus |
| 1.0.0 | Hardware acceptance and long-run proof | X1 mandatory |

0.9.0 and 1.0.0 are expected to be the longest releases. Until 0.9.0 the
project stays QEMU-only.

## 0.7.0 — kernel completeness

The goal is that nothing needed for the hardware phase is still "left for
later". The list below is the known backlog; a deferred item found during the
release is added rather than silently dropped.

- Memory: readahead, the writeback worker, dirty throttling, memory pressure
  and failure paths, page-cache invalidation under concurrent access.
- VFS and filesystems: complete the POSIX surface, add the deferred formats
  (ext4 read-only, exFAT or another format if justified), metadata and error
  handling.
- Device model: a real device model and sysfs, or a documented decision that
  the 0.5-style debugfs fallback is enough; hotplug policy.
- Networking: the deferred socket and multiplexing gaps, a firewall/filter if
  the ecosystem needs it, IPv6 routing completeness.
- Userspace: the desktop beyond the minimal window manager, package
  ecosystem, shell features, real utilities and test mode for third-party
  programs.
- Security: complete capability enforcement, sandboxing/isolation, audit and
  hardening gaps listed in 0.5.0/0.6.0.
- Debugging: trace coverage, counters, crash dumps and reproducible test
  cases.

Start the scale matrix here: boot, stress and checks on 1, 2, 4, 6, 8, 10 and
12 CPUs, and with small and large RAM (see below). A failure in any cell is a
release blocker.

## 0.8.0 — hardening and scale

- SMP: per-CPU scheduling and locking at 12 CPUs, no lost wakeups, no
  lock-order inversions, no starvation.
- Memory: low-memory operation (allocation failure instead of panic), high-RAM
  operation, reclaim and writeback under pressure.
- Performance: baselines for context switch, page-cache hits, block I/O and
  TCP; regressions are reported, not hidden.
- Reliability: fault injection for allocation and I/O errors, long soak,
  reboot and filesystem consistency.
- ABI: freeze the syscall ABI, `.ao` and `.apkg`, and document the 1.0
  compatibility promise.
- Security: a full audit, capability tests, sandbox escapes, and a documented
  threat model.

The 0.8.0 gate includes the whole scale matrix and a five-hour soak in GitHub
Actions or locally.

## 0.9.0 — hardware bring-up

Reference machine: ThinkPad X1 (Kaby Lake). The user's work PC is an
additional target, not a blocker. Bring up, in this order:

1. CPU/SMP, all RAM, SATA/NVMe, USB;
2. internal keyboard, touchpad, USB input;
3. i915 panel and external display;
4. Wi-Fi 8265: scan, WPA2, DHCP, DNS, TCP, reconnect;
5. Bluetooth HID;
6. HDA speakers and microphone capture;
7. battery, AC, lid, thermal, S3 suspend/resume;
8. Ethernet if present.

Every item needs a recorded serial log and a repeatable check. A driver that
merely compiles does not count.

## 1.0.0 — acceptance

1. Packages work: signed install, dependencies, upgrade, remove, rollback.
2. The POSIX suite (Toybox/BSD and third-party test programs) passes in test
   mode.
3. No known data-loss or filesystem-corruption defects.
4. Syscall ABI, `.ao` and `.apkg` are stable and documented.
5. The X1 hardware checklist passes: 30-50 edge cases covering boot, input,
   display, network, audio, sleep, storage, package install and failure paths.
6. A five-hour soak in GitHub Actions where possible, otherwise on a local
   machine, with no panic, leak or lost wakeup.

## Scale matrix

| Axis | Values |
| --- | --- |
| CPUs | 1, 2, 4, 6, 8, 10, 12 |
| RAM | 256 MiB, 512 MiB, 1 GiB, 2 GiB, 4 GiB, 8 GiB, 16 GiB (32 GiB where the host allows) |
| Storage | small disk, large disk, full filesystem, read-only device |
| Network | loopback, virtio-net, e1000, no link, link flap |
| Load | idle, CPU-bound, I/O-bound, fork/exec, mmap, TCP, mixed |

The matrix is sampled per push where cheap, fully in nightly, and completely
before the 0.8.0 and 1.0.0 gates.
