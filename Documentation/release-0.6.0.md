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

Status (merged into `dev_contribute`):

- Implemented and tested: `.apkg` v1 header/manifest/tar/Ed25519 format
  (`lib/apkg.c`, host unit tests), host build/sign/index tools
  (`tools/apkg-build`, `tools/apkg-sign`, `tools/apkg-mkindex`), and the
  musl-linked userland `apkg` tool (`install`, `remove`, `upgrade`, `list`,
  `search`, `rollback`, dependency resolution/conflict checks, local DB).
- `tools/apkg-check.sh` proves local repository install/list/search/upgrade/
  rollback/remove, dependency-conflict and missing-dependency rejection, and
  tampered-package rejection; it is wired into CI and Nightly.
- HTTPS repository transport in `apkg` uses the TLS track API
  (`atto_https_get`) with mandatory certificate/hostname validation, mandatory
  index/package signature verification, and fail-closed entropy handling.
  `tools/apkg-https-check.sh` proves signed install, upgrade and rollback over
  local HTTPS repositories, plus tampered-repo and wrong hostname/CA
  rejection in QEMU.
- Real GitHub Releases hosting/publishing is documented (layout and rollback
  policy in `apkg.md`) but not exercised by an automated test; the same signed
  index/package files are served by the local HTTPS test server.

### POSIX and multiplexing

1. `epoll` (`create`, `ctl`, `wait`), `poll` and `select` over files, pipes,
   sockets and event sources; `eventfd` and `timerfd`.
2. Correct non-blocking `accept`, `shutdown`, `EAGAIN` semantics and wakeups.
3. Close the POSIX gaps left by 0.5.0: `rename`, `truncate`, `symlink`/
   `readlink`, stable directory offsets, `fsync` and metadata after writeback.
4. Toybox and the BSD utilities from 0.5.0 run in the documented test mode;
   add a compatibility suite with explicit pass/fail per applet.
5. A stable syscall ABI document and a conformance test set.

Status (merged into `dev_contribute`): `Documentation/syscall-abi.md` is the
authoritative syscall ABI contract; `tools/abi-check.sh` verifies struct
layouts, `-errno` returns, representative behaviors and `-ENOSYS` for
unimplemented syscalls. `tools/compat-check.sh` runs dash, the Toybox applet
subset and `fsck_msdosfs` with a PASS/FAIL table and is wired into CI and
Nightly. Multiplexing is implemented and covered by
`tools/multiplex-check.sh`.

### Isolation and limits

1. PID, mount, UTS and IPC namespaces with `clone`/`unshare` flags, visible
   through `/proc`.
2. cgroup-like limits for CPU time, memory and process count, enforced on
   allocation, fork and scheduling.
3. Tests: a process in a PID namespace sees only its own tree; a mount
   namespace hides a mount; a memory-limited group is killed or refused
   cleanly at the limit.

Status (merged into `dev_contribute`): PID/mount/UTS/IPC namespaces and
cgroup-like PID/memory/CPU limits are implemented and covered by
`tools/namespaces-check.sh`; documented limits are in
[namespaces.md](namespaces.md).

### Debugging and reliability

1. KASAN-like debug checks for the kernel (`ATTO_KASAN`): slab redzones,
   poison/quarantine for use-after-free, and lightweight page-allocator
   poison/double-free checks. A boot selftest performs a deliberate slab
   overflow/UAF and a page double-free and reports clear `atto: kasan ...`
   markers. Not compiler-instrumented shadow memory.
2. Lockdep-like checks in debug builds (`ATTO_LOCKDEP`): per-CPU held-lock
   tracking and lock-order inversion/misuse detection for spinlocks. A boot
   selftest triggers a deliberate wrong-order and reports it.
3. Lightweight tracepoints (`ATTO_TRACE`) for syscalls, page cache,
   scheduler and block I/O, exposed via debugfs (`/sys/kernel/debug/trace/events`)
   as counters plus a recent ring buffer. A selftest proves events appear.
4. Fault-injection hooks (`ATTO_FAULT_INJECT`) for allocation failures in
   kmalloc, physical allocator, page cache and VFS, controlled by a
   boot/test knob/API with read-only debugfs status (`/sys/kernel/debug/fault/inject`).
   A selftest proves an injected page-cache allocation failure returns clean
   `-ENOMEM` and no panic/leak.
5. Separate debug image option/CI job (`ATTO_DEBUG_IMAGE`, `tools/debug-check.sh`);
   release images keep debug options off by default.
6. Details and limitations: [debugging.md](debugging.md).

Status (merged into `dev_contribute`): `tools/debug-check.sh` and
`tools/debugfs-check.sh` pass on the debug image built with
`ATTO_DEBUG_IMAGE=ON`; release images keep debug options off.

## TLS track status

The first 0.6.0 TLS slice is implemented:

- BearSSL (MIT) is vendored in `userland/bearssl/` and built as a static
  userland library against the musl sysroot.
- `getrandom(2)` is backed by x86_64 `RDSEED`/`RDRAND` and fails closed with
  `-EIO` when no supported hardware entropy source is present.
- `userland/tls/` provides a small HTTPS GET client API (`atto_https_get`) and
  the `httpsfetch` demo. Certificate validation uses a PEM CA bundle
  (`/etc/ssl/ca-bundle.pem` by default) and mandatory hostname verification.
- `tools/tls-check.sh` boots QEMU, serves HTTPS from a local Python test server
  with a committed test CA, verifies a successful fetch, rejects wrong hostname,
  wrong CA, expired certificate and tampered certificate, and checks the
  entropy-failure path by booting with a CPU model lacking RDRAND/RDSEED.

Known limits:

- HTTPS GET only (no POST/PUT, redirects, chunked decoding, HTTP keep-alive,
  client certificates, or TLS 1.3).
- The clock falls back to 2024-01-01 UTC when the RTC is unset; this keeps local
  test certificates verifiable but is not a full time-validation solution.
- The shipped CA bundle is a convenience copy of the host Mozilla bundle; real
  deployments should install an explicit trust store.
- The `apkg` package manager consumes the `atto_https_get` interface for
  HTTPS repositories; local QEMU HTTPS tests cover package fetch and
  certificate/hostname rejection. Real public HTTPS endpoints are not a CI
  gate.

## 0.6.0 gate

- [x] TLS: HTTPS request with certificate validation against a test server;
      no TLS timeout or certificate bypass in the package path.
      (`tools/tls-check.sh` covers good fetch, wrong hostname/CA, expired and
      tampered certificates and entropy failure; `tools/apkg-https-check.sh`
      covers the package path. Real public HTTPS endpoints are not a CI gate.)
- [x] Packages: signed `.apkg` install, dependency resolution, upgrade,
      remove, rollback; tampered package rejected; local and HTTPS
      repository. (`tools/apkg-check.sh` and `tools/apkg-https-check.sh` pass;
      search and dependency-conflict checks were added.)
- [x] Multiplexing: `tools/multiplex-check.sh` passes eventfd/timerfd/epoll/
      pipe/poll/select/socket-accept-nonblock/shutdown checks.
- [x] POSIX: rename, truncate, symlink/readlink, stable getdents, fsync and
      metadata covered by existing checks; `tools/abi-check.sh` and
      `tools/compat-check.sh` pass (dash, Toybox subset, fsck_msdosfs).
- [x] Isolation: `tools/namespaces-check.sh` passes PID/mount/UTS/IPC and
      cgroup PID/memory/CPU limit checks; limits are documented in
      `namespaces.md`.
- [x] Debug: `tools/debug-check.sh` and `tools/debugfs-check.sh` pass on the
      `ATTO_DEBUG_IMAGE=ON` debug image; KASAN-like, lockdep-like, tracepoint
      and fault-injection selftests pass. Not full Linux KASAN/lockdep; see
      [debugging.md](debugging.md).
- [ ] Soak: eight hours loaded plus idle on four CPUs, with no panic, leak or
      lost wakeup. Workload/script/workflow/selftest are implemented and
      `tools/soak-selftest.sh` passes; a short 4-CPU local soak validates the
      runtime path. The full continuous 8-hour loaded gate has not been run:
      GitHub-hosted jobs are limited to 6 hours and the local workstation
      powers off before an 8-hour run can finish. Run
      `SOAK_LOAD_HOURS=8 SOAK_IDLE_MINUTES=60 SOAK_BOOT_MARGIN=300
      ./tools/soak.sh build/x86_64-debug/atto.iso` locally or on a self-hosted
      runner; `.github/workflows/soak.yml` provides a 5-hour CI soak
      (240m load + 60m idle) that fits GitHub's limit.
- [~] All existing checks and the nightly matrix stay green: 0.5.0 CI on
      `dev` is green; rerun CI/Nightly after the 0.5.0 tag and merge.
- [x] `Documentation/release-0.6.0.md` updated, limitations recorded; tag
      `v0.6.0` remains pending the 8-hour soak gate.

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

## Multiplexing status

Implemented and merged into `dev_contribute`:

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

## Namespace and cgroup status

Implemented and merged into `dev_contribute`:

- PID/mount/UTS/IPC namespace objects and `clone`/`unshare` flag handling for
  `CLONE_NEWPID`, `CLONE_NEWNS`, `CLONE_NEWUTS`, `CLONE_NEWIPC`.
- Minimal `setns` (308) via procfs namespace fds, `sethostname`/`setdomainname`,
  and minimal `mount` (proc only) for mount-namespace demonstration.
- `/proc/<pid>/ns/*` and namespace ID fields in `/proc/<pid>/status`.
- Simple cgroup-like limits via `SYS_atto_cgroup` (450): pids/memory/cpu,
  enforced on fork, brk/mmap allocation, and scheduler tick.
- QEMU check: `tools/namespaces-check.sh`.

Known gaps (documented in `Documentation/namespaces.md`): no nested PID
namespace vpid mapping, simplified cross-namespace wait semantics, no
network/user namespaces, no mount propagation/umount, no SysV IPC objects (IPC
ns is identity/visibility only), coarse cgroup memory accounting.
