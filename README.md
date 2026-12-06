# atto

**atto** is a small, portable, Linux-like kernel.

The name comes from the SI prefix **atto-** (10⁻¹⁸, one quintillionth). It refers
to the scale of the project: the kernel is built from very small, simple, and
independent pieces, each doing exactly one thing.

## Overview

The project is at a very early stage. The repository currently contains only
documentation — there is no code yet.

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

Early development: the kernel does not build or boot yet. The checklist below
will be filled in as code appears.

- [ ] Boot on a supported platform
- [ ] Physical and virtual memory management
- [ ] Scheduler and tasks
- [ ] VFS and a first filesystem
- [ ] Syscall interface
- [ ] User space
- [ ] Networking
- [ ] Ports to multiple architectures

## Building

Build instructions will appear together with the first code and build system.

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
