# atto 0.6.0 scope

This document records the decisions taken for 0.6.0 and fixes the criteria for
1.0. It is a scope contract, not a promise of dates. 0.6.0 starts after 0.5.0
is tagged.

## Goal

0.6.0 makes atto **usable as an ecosystem**: packages can be fetched over TLS,
installed and removed; POSIX programs run without recompilation in a documented
test mode; the kernel gains multiplexing, isolation and the debugging tools
needed to trust it. It stays x86_64-only and QEMU-only. Real hardware is still
parked, but it becomes a 1.0 requirement (see below).

## Decisions

| Area | Decision |
| --- | --- |
| Theme | Ecosystem and applicability together with POSIX compatibility. |
| Hardware | No hardware work in 0.6.0. Hardware is required for 1.0. |
| Architecture | x86_64 only. No ARM64 or RISC-V in 0.6.0. |
| TLS | A permissive userland library (BearSSL or mbedTLS) with a CA bundle; no kTLS in the kernel. |
| Packages | Own `.apkg` format: tar payload, manifest, Ed25519 signature, dependencies and versions. Repository on GitHub Releases. |
| Isolation | PID, mount, UTS and IPC namespaces; cgroup-like limits for CPU, memory and process count. No network or user namespaces in 0.6.0. |
| Multiplexing | `epoll`, `poll` on all descriptor types, `eventfd`, `timerfd`, correct `accept`/`shutdown` and non-blocking semantics. |
| Debugging | KASAN, lockdep-like checks and tracepoints, with a separate debug image; counters through debugfs. |
| ABI | Syscall ABI, `.ao` and `.apkg` formats are documented and frozen for 1.0. |
| Gate | Measured criteria plus the feature list. 1.0 criteria are fixed by this release. |

## Roadmap after 0.6.0

- **0.7.0**: kernel completeness and the known deferred backlog, plus userspace
  and security work.
- **0.8.0**: hardening and scale: SMP and memory matrices, performance, fault
  injection, ABI freeze.
- **0.9.0**: hardware bring-up on the X1.
- **1.0.0**: hardware acceptance and long-run proof.

The full shape, including the CPU/RAM scale matrix, is in
[roadmap-1.0.md](roadmap-1.0.md). 0.6.0 remains QEMU-only.

## Deliverables

### Packages and TLS

1. Vendor a permissive TLS library in the userland, with a documented licence
   and a CA bundle. Entropy must come from a real source; a predictable
   fallback must be documented and refused for package verification.
2. HTTPS client sufficient for the package repository, with certificate
   validation and clear errors.
3. `.apkg` format: payload, manifest (name, version, dependencies, files,
   hashes), Ed25519 signature, and a repository index.
4. `apkg` tool: `install`, `remove`, `upgrade`, `list`, `search`, dependency
   resolution, conflict detection, and a local database. Signature
   verification is mandatory unless an explicit development override is set.
5. Repository hosted as GitHub Releases, with signed indexes and documented
   rollback to a previous package version.
6. A test package built from the tree, installed in QEMU over HTTPS or a local
   repository, and removed cleanly.

### POSIX and multiplexing

1. `epoll` (`create`, `ctl`, `wait`), `poll` and `select` over files, pipes,
   sockets and event sources; `eventfd` and `timerfd`.
2. Correct non-blocking `accept`, `shutdown`, `EAGAIN` semantics and wakeups.
3. Close the POSIX gaps left by 0.5.0: `rename`, `truncate`, `symlink`/
   `readlink`, stable directory offsets, `fsync` and metadata after writeback.
4. Toybox and the BSD utilities from 0.5.0 run in the documented test mode;
   add a compatibility suite with explicit pass/fail per applet.
5. A stable syscall ABI document and a conformance test set.

### Isolation and limits

1. PID, mount, UTS and IPC namespaces with `clone`/`unshare` flags, visible
   through `/proc`.
2. cgroup-like limits for CPU time, memory and process count, enforced on
   allocation, fork and scheduling.
3. Tests: a process in a PID namespace sees only its own tree; a mount
   namespace hides a mount; a memory-limited group is killed or refused
   cleanly at the limit.

### Debugging and reliability

1. KASAN for the kernel, lockdep-like lock-order checks in debug builds, and
   tracepoints for syscalls, page cache, scheduler and block I/O.
2. A separate debug image and CI job; release images stay small.
3. Fault-injection hooks for allocation failures in the page cache and VFS.
4. Soak: eight hours under load on four CPUs, then idle with counters, no
   panic, no leak growth and no lost wakeups.

## 0.6.0 gate

- [ ] TLS: HTTPS request with certificate validation against a test server;
      no TLS timeout or certificate bypass in the package path.
- [ ] Packages: signed `.apkg` install, dependency resolution, upgrade,
      remove, rollback; tampered package rejected; local and HTTPS repository.
- [ ] Multiplexing: epoll/poll/select over files, pipes, sockets, eventfd and
      timerfd; accept/shutdown and non-blocking semantics tested.
- [ ] POSIX: rename, truncate, symlink/readlink, stable getdents, fsync and
      metadata; Toybox and BSD compatibility suite green.
- [ ] Isolation: PID, mount, UTS and IPC namespaces; CPU, memory and process
      limits enforced with clean failures.
- [ ] Debug: KASAN and lockdep clean on the debug image; tracepoints present;
      fault injection covers allocation failures.
- [ ] Soak: eight hours loaded plus idle on four CPUs, with no panic, leak or
      lost wakeup.
- [ ] All existing checks and the nightly matrix stay green.
- [ ] `Documentation/release-0.6.0.md` updated, limitations recorded, tag
      `v0.6.0`.

## 1.0 criteria (fixed now)

1. **Packages work**: signed installation, dependencies, upgrades and removal
   from the repository, with rollback.
2. **POSIX suite passes**: the documented Toybox/BSD set and the third-party
   test programs run without recompilation in test mode.
3. **No data-loss defects**: no known bug that loses data or corrupts a
   filesystem.
4. **Stable ABI**: syscall ABI, `.ao` and `.apkg` formats documented and
   frozen.
5. **Real hardware**: atto boots and is usable on the reference machine
   (ThinkPad X1, Kaby Lake). This is a hard gate, not a demo:
   - CPU and SMP, all installed RAM, SATA/NVMe storage, USB;
   - internal keyboard, touchpad and external USB input;
   - internal panel and an external display through i915;
   - Wi-Fi: scan, WPA2 association, DHCP, DNS and TCP;
   - Bluetooth HID (keyboard and mouse); BT audio and BLE are not required;
   - audio playback through the internal speakers and microphone capture;
     the headphone jack and volume hotkeys are best effort;
   - battery, AC, lid, thermal reporting and S3 suspend/resume;
   - Ethernet if the machine has it.
   The user's work PC is a bonus target, not a release blocker.

   Acceptance is a five-hour soak in GitHub Actions when the runner can host
   it, otherwise five hours on a local machine, plus a manual checklist of
   30-50 edge cases on the X1: boot, input, display, network, audio, sleep,
   storage, package install and failure paths. Every hardware item needs a
   recorded check and a serial log, not a code path that merely exists.

## Non-goals for 0.6.0

- Real hardware bring-up; it starts in 0.9.0 and is a 1.0 requirement.
- ARM64, RISC-V or any second architecture.
- sysfs, a kobject-like device model, or network/user namespaces.
- New filesystem formats, `makefs`, Bluetooth, or a GUI package store.
- kTLS, IPsec, or a general-purpose firewall.
- Bluetooth audio, BLE, hibernation (S4) and a second mandatory machine.

## Multiplexing status (0.6/multiplex)

Implemented in this track:

- `poll`, `ppoll`, `select`/`pselect6` over regular files, pipes, console,
  sockets, eventfd and timerfd.
- `eventfd`/`eventfd2` and `timerfd_create`/`timerfd_settime`/`timerfd_gettime`
  with blocking and non-blocking reads, `EAGAIN`, and close wakeups.
- `epoll_create1`, `epoll_ctl`, `epoll_wait`, `epoll_pwait` with
  level-triggered readiness, timeout handling, `EINTR`, `EBADF`, and
  `EPOLLERR`/`EPOLLHUP` propagation. `EPOLLET`/`EPOLLONESHOT` are rejected
  explicitly.
- `shutdown` for sockets and non-blocking `accept`/recv/send wakeups through
  existing socket wait queues.

Known limitations:

- Epoll/poll/select readiness waiting is coarse (tick-based sleep) rather than
  direct wait-queue registration on watched descriptors; wakeups are correct
  but may be observed on the next scheduler tick.
- Epoll has a fixed watch limit (`EPOLL_MAX_WATCHES`) and no epoll-over-epoll.
- Console readability remains opportunistic/limited compared to Linux TTY
  semantics.
- `ppoll`/`pselect6` do not apply signal masks.
- `tools/multiplex-check.sh` (`muxtest`) covers basic eventfd/timerfd/epoll/
  pipe/poll/select/socket-accept-nonblock/shutdown readiness cases in CI.
