# atto 0.5.0 scope

This document records the decisions taken for 0.5.0. It is a scope contract,
not a promise of dates. 0.5.0 starts after 0.4.0 is tagged.

## Goal

0.5.0 is a **kernel maturity release**: combine reliability with memory and
SMP performance, close the POSIX gaps that real programs hit, and make the
kernel observable. There is no new hardware work: real devices stay parked
indefinitely, and everything must be provable in QEMU.

Wayland gets a small, single-user window manager as the userland priority.
The Linux ABI is a means, not a goal: POSIX behaviour wins when the two
disagree.

## Decisions

| Area | Decision |
| --- | --- |
| Hardware | Postponed indefinitely. No 8265, i915, touchpad, USB NIC, power/S3 or external display work in 0.5.0. |
| Priority | Quality and performance together: no feature lands without a stress or accounting check. |
| Compatibility | POSIX first. Linux ABI work only where it lets unmodified third-party programs run in test mode. |
| Memory | Unified page cache for ext2, FAT32 and ISO9660, readahead, LRU reclaim and writeback. No swap. |
| Paging | Demand paging and file-backed `mmap` backed by the page cache. |
| SMP | Per-CPU runqueues, a workqueue, deferred freeing, a lock audit and assertion builds. |
| Driver model | Debugfs only. No sysfs and no kobject-like device model in 0.5.0. |
| Security | Process and file capabilities, rlimits, stack protector and a user-copy audit. |
| Wayland | A minimal single-user window manager: several toplevels, focus, pointer, resize and keyboard. |
| Third-party proof | Toybox (0BSD) and BSD utilities run unmodified in a documented test mode. |
| `makefs` | Still deferred. Only the BSD-2 `fsck_msdosfs` port is in scope, carried over from 0.4.0. |

## Progress (2026-12-14)

All 0.5 work is merged into `dev`; this table records the final evidence.

| Component | State | Branch / evidence |
| --- | --- | --- |
| Page cache core | done, merged into dev | core ops, LRU reclaim, dirty protection, flush callback, readahead, dirty/writeback counters; `page-cache-check` |
| ext2/FAT32/ISO9660 cache | done, merged into dev | all read paths use the cache; sequential readahead wired into ext2/FAT32/ISO9660; ext2/FAT32 writes are buffered, dirtied and written back through `writepage`; ISO9660 read-only |
| Workqueue | done, merged into dev | one `kworker`, FIFO, boot self test; page-cache writeback uses a dedicated `pcache-wb` thread so the shared worker is not monopolised |
| Cache observability | done, merged into dev | `/proc/pagecache` and `/sys/kernel/debug/page-cache/stats` expose hits/misses/readahead/dirty/writebacks/writeback_errors |
| debugfs | done, merged into dev | memory, scheduler, block, network, module, page-cache and lock counters; full held-lock owner tracking is not implemented |
| Process capabilities | done, merged into dev | effective/permitted/inheritable sets, syscall checks |
| File capabilities | partial | in-memory side table keyed by path; not persistent, no xattr format |
| rlimits | done, merged into dev | CPU, AS (approximate), NOFILE, NPROC; `security-check` |
| Hardening | done, merged into dev | stack protector; guarded kernel-stack VA mappings; kernel-image W^X enforced/checked; `.ao` section protections; user-copy audit + DHCP/`copy_user_string` fixes. Limits: Limine HHDM is not fully NX-rewritten, 1 GiB huge pages cannot be split, boot stack is not guard-paged |
| Demand paging / file mmap | done for private file mappings, merged into dev | `demand-paging-check`; shared file writes remain rejected |
| POSIX gaps | done with limits, merged into dev | rename/renameat (ramfs, ext2, FAT32), truncate/ftruncate, real stat dev/ino, symlink/readlink/lstat (ramfs+ext2; FAT32 EOPNOTSUPP), DT_LNK, getdents cookies stable across partial reads. Limits: index-based cookies can skip/duplicate after mutation before the cursor, hard links ENOSYS, `fsync` maps to global sync |
| SMP per-CPU work | done with limits, merged into dev | per-CPU runqueues/locks, wake-time placement, migrations/switches/wakeups counters, deferred task stack/struct reap, block→schedule lost-wakeup fix, lock ordering documented + contention counters; no cross-CPU stealing and no rank/owner assertions (0.6.0 lockdep) |
| Wayland window manager | done, merged into dev | several toplevels, focus, keyboard, pointer click/drag, Ctrl-W close, fixed-slot placement/configure; deterministic screenshot + PS/2 pointer checks in CI; UDP-loopback transport is a documented deviation |
| Toybox test mode | done, merged | applet subset green; dash command-substitution heap loss fixed (fork preserves brk/mmap_next/rlimits) with `dash-check` regression; BSD utilities (`dash`, `fsck_msdosfs`) run in test mode |
| Soak workflow | implemented; full 3-hour run pending | `user/soak.c`, `tools/soak.sh`, `.github/workflows/soak.yml`, `Documentation/soak.md`; 90s/120s 4-CPU local runs pass after the SMP fix |

## Deliverables

### Memory and page cache

1. One page cache shared by ext2, FAT32 and ISO9660, keyed by device and
   block, with hit/miss accounting.
2. Read-ahead for sequential reads and LRU reclaim of clean pages; dirty
   pages are written back before eviction.
3. Buffered and direct paths must agree: a file read after writeback returns
   the same bytes through both.
4. `mmap` of a file maps cache pages; `msync`/`munmap` flush dirty data.
5. Demand paging for user mappings, including file-backed pages and a
   fault path that can fail cleanly under pressure.
6. No swap. When memory is exhausted the kernel reclaims, then fails the
   allocation with `-ENOMEM`; it must not panic or leak.

### Scheduler and SMP

1. Per-CPU runqueues with migration and load balancing; no global runqueue
   lock on the wake path.
2. A workqueue for deferred work and a deferred-free mechanism for objects
   that readers may still hold.
3. A lock audit: lock ordering documented, assertions in debug builds, and a
   stress run that exercises the same paths on four CPUs.
4. Counters for context switches, wakeups, migrations and runqueue depth,
   visible through debugfs.

### VFS and filesystems

1. Page cache integration for all three filesystems.
2. POSIX gaps that real programs hit: `rename`, `truncate`/`ftruncate`,
   `symlink`/`readlink`, `fsync` semantics, and directory offsets that
   survive multiple `getdents` calls.
3. Correct `stat`/`fstat` metadata after writeback, including size and times.
4. No new filesystem formats; ext4, exFAT, btrfs and network filesystems stay
   out.

### Debugfs

Mounted at `/sys/kernel/debug`, read-only:

- memory: free lists, page cache entries, hits/misses, reclaim counts;
- scheduler: per-CPU runqueues, context switches, migrations;
- block: queues, in-flight requests, errors;
- network: per-device counters and socket counts;
- modules: loaded `.ao` modules, refcounts, signature policy;
- locks: held locks and contention counters in debug builds.

### Security

1. Process capabilities (effective, permitted, inheritable) with checks in
   the key syscalls; `setuid` no longer grants everything implicitly.
2. File capabilities stored with the executable and applied on `execve`.
3. rlimits: CPU, address space, file descriptors and process count, enforced
   on allocation and fork.
4. Hardening: stack protector, guard pages for kernel stacks, W^X for kernel
   mappings, and a full audit of user-pointer copies.

### Wayland

1. Minimal single-user window manager: several toplevels, focus, pointer,
   keyboard, resize and close.
2. Keep the existing terminal and image viewer; improve font and cursor
   rendering only if it does not delay the gate.
3. Fix the transport question: document UDP loopback or move the demo to a
   transport that survives a stress run. AF_UNIX is not in scope.
4. Screenshot checks stay deterministic and run in CI.

### Third-party programs

1. Build Toybox (0BSD) unmodified against the atto libc and run a documented
   subset of its utilities.
2. Run the BSD utilities ported in earlier releases unmodified.
3. A "test mode" switch (build option or runtime flag) that relaxes Linux ABI
   assumptions for these programs, with the limits written down. It is a
   compatibility aid, not a promise that arbitrary Linux binaries work.

## 0.5.0 gate

- [x] Page cache: core, ext2/FAT32/ISO9660, LRU reclaim, readahead,
      counters, buffered writes and writeback are merged into `dev`.
      `tools/page-cache-check.sh` proves ext2 buffered write, read-back and
      on-disk bytes/size with `e2fsck -fn`/debugfs;
      `tools/fat32-writeback-check.sh` does the same for FAT32 with partial
      overwrite/append and `fsck.fat -n`/mtools.
- [x] Demand paging and file-backed `mmap` work for private mappings;
      `demand-paging-check` covers faults, `msync` and allocation failure.
      Shared file mappings still return an error by design.
- [x] SMP: per-CPU runqueues and locks, wake-time placement, migrations,
      workqueue and deferred task-stack/struct reap are merged; the
      block→schedule lost-wakeup/double-run race is fixed and a 4-CPU stress
      run shows no lockups. Limits: no cross-CPU stealing and no lock
      rank/owner assertions (lock ordering is documented and contention
      counters are exposed; full lockdep belongs to 0.6.0).
- [x] POSIX: `rename`, `truncate`, `symlink`/`readlink`, `lstat`, `DT_LNK`,
      getdents cookies across partial reads, `fsync` and metadata after
      writeback. Limits: mutation before the cursor may skip/duplicate,
      hard links remain `ENOSYS`, `fsync` is a global sync.
- [x] Debugfs exposes memory, scheduler, block, network, module and
      page-cache state, plus scheduler lock counters; full held-lock owner
      tracking is not implemented.
- [x] Security: process capabilities, file-cap side table, rlimits, stack
      protector, guarded kernel stacks, kernel-image W^X and the user-copy
      audit are merged. Limits: Limine HHDM is not fully NX-rewritten,
      1 GiB huge pages cannot be split, file capabilities stay in memory.
- [x] Wayland: several toplevels, focus, keyboard, pointer click/drag,
      Ctrl-W close and fixed-slot configure; deterministic screendump and
      PS/2 pointer checks run in CI. The UDP-loopback transport and
      fixed-slot resize policy are documented deviations.
- [x] Toybox subset and BSD utilities run unmodified in test mode; the
      command-substitution heap-loss defect is fixed and covered by
      `dash-check`; the limits of the test mode are documented.
- [ ] Soak: two hours under load and one hour idle on four CPUs, in the
      dedicated workflow, with no panic, no lost wakeups and memory
      returning near the baseline. Local 90s/120s 4-CPU runs pass; the full
      three-hour run is pending before the tag.
- [ ] All existing checks and the nightly matrix stay green.
- [ ] `Documentation/release-0.5.0.md` updated, limitations recorded, tag
      `v0.5.0`.

### Soak workflow

The soak test is a separate `workflow_dispatch` (and optionally weekly)
workflow because it occupies a runner for three hours. It boots the debug
image with four CPUs, runs a mixed workload (I/O through the page cache,
fork/exec, mmap, TCP) for two hours, then idles for one hour while sampling
memory counters. It fails on a panic, an assertion, a timeout, or free
memory that does not return near the baseline.

Implementation: `user/soak.c` (`/bin/soak`) runs the load/idle phases and
prints periodic counters from `/proc/meminfo` and `/proc/pagecache`.
`tools/soak.sh` boots QEMU, drives the workload, and checks markers and
memory recovery. `.github/workflows/soak.yml` runs the 2h load + 1h idle
gate manually or on the weekly schedule. See `Documentation/soak.md`.

## Non-goals for 0.5.0

- Any real-hardware bring-up; that track is parked without a target release.
- sysfs, a kobject-like device model, hotplug policy.
- Swap, OOM killer, NUMA, huge pages, memory cgroups.
- epoll/io_uring and a networking feature expansion, except fixes needed by
  the POSIX test programs.
- New filesystem formats, `makefs`, a package manager, Bluetooth.
- Multi-user Wayland, clipboard, drag-and-drop, 3D acceleration.
- Architectures other than x86_64.
