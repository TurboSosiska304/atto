# atto

**atto** is a portable Unix-like kernel.

The name comes from the SI prefix **atto-** (10⁻¹⁸, one quintillionth). It
reflects the scale the project aims for: a kernel built from very small,
simple, independent pieces, each doing one thing well.

## About

The project is at a very early stage. The repository currently contains
documentation only — there is no code yet.

The goal is a small Unix-like kernel that:

- follows the Unix spirit: small components, clear interfaces, "everything is a file";
- is portable across architectures and platforms;
- runs on real hardware, in emulators, and as a host port for debugging;
- stays understandable: it should be possible to read the whole kernel and
  understand how it works.

## Principles

- **Portability.** The kernel is not tied to a single architecture. All
  machine-dependent code lives behind a narrow interface; everything else is shared.
- **Minimalism.** No features "just in case". A subsystem is added only when it
  is actually needed.
- **Clarity.** Simple code beats clever optimization. A clear failure is better
  than implicit behavior.
- **Compatibility.** Where reasonable, we follow familiar Unix interfaces so
  existing programs and tools can be ported without surprises.

## Architecture

atto is a **monolithic, Linux-like kernel**: a single privileged kernel image
organized into the same broad subsystems as Linux, with a narrow
machine-dependent layer at the bottom and a system-call boundary at the top.
"Linux-like" describes the structure and the division of responsibilities, not
ABI compatibility: atto is not a Linux clone and does not aim to run Linux
binaries out of the box.

```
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

Each layer may depend only on the layers below it. The machine-dependent code
in `arch/` is isolated behind a small set of interfaces so that the rest of the
kernel stays portable.

| Subsystem | Responsibility |
| --- | --- |
| `arch/` | boot, entry code, interrupts, exceptions, MMU, context switching — everything machine-dependent |
| `init/` | kernel initialization and the boot sequence |
| `kernel/` | tasks and processes, scheduler, timekeeping, timers, signals |
| `mm/` | physical and virtual memory, page allocator, slab allocator, address spaces |
| `fs/` | VFS, file systems, page cache, block layer |
| `drivers/` | device drivers: buses, character and block devices, input, console |
| `net/` | socket layer, protocols, network devices |
| `ipc/` | pipes, message queues, shared memory, semaphores |
| `security/` | credentials, capabilities, security hooks |
| `lib/` | generic data structures and helpers with no dependencies on higher layers |
| `include/` | public and internal kernel headers |

### Planned source tree

```
.
├── arch/           # architecture-specific code
├── init/           # boot and kernel initialization
├── kernel/         # scheduler, time, signals, tasks
├── mm/             # memory management
├── fs/             # VFS and file systems
├── drivers/        # device drivers
├── net/            # networking
├── ipc/            # inter-process communication
├── security/       # credentials and security hooks
├── lib/            # generic helpers
├── include/        # kernel headers
├── Documentation/  # design notes and guides
└── tools/          # build scripts and developer utilities
```

The exact set of subsystems and the order in which they appear will be refined
as development progresses. The table describes the direction, not a release plan.

## Status

Early development: the kernel does not build or boot yet. The sections below
will be filled in as code appears.

- [ ] Boot on a supported platform
- [ ] Memory management
- [ ] Task scheduler
- [ ] VFS and a first file system
- [ ] System calls
- [ ] User space
- [ ] Networking
- [ ] Ports to multiple architectures

## Building

Build instructions will appear together with the first code and the build system.

## Contributing

The project is open to ideas, discussion, and patches. Please read
[CONTRIBUTING.md](CONTRIBUTING.md) before sending changes. For larger work,
describe the task in an issue first: it is easier to agree on the architecture
up front than to redo the work twice.

## License

The project is distributed under the **Mozilla Public License 2.0** (MPL-2.0).
The full text is in the [LICENSE](LICENSE) file.

MPL-2.0 is a file-level copyleft license: modifications to project files must
remain under MPL-2.0, but the code can be combined with code under other
licenses as part of a larger work. Source files may use the standard notice:

```c
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
```

---

atto — 10⁻¹⁸. Small steps.
