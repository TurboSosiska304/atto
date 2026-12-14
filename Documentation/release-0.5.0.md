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

Work happens on `0.5/*` branches; nothing is merged into `dev` until 0.4.0 is
tagged.

| Component | State | Branch / evidence |
| --- | --- | --- |
| Page cache core | done, merged into dev; on `0.5/cache-writeback` readahead runtime wiring + buffered writeback worker are implemented (not merged) | `0.5/page-cache`: core/cache ops; `0.5/cache-writeback`: sequential readahead hook in ext2/FAT32/ISO9660, dirty/writeback/error counters, periodic kernel writeback thread, ext2/FAT32 buffered writes, QEMU+host ext2 writeback check |
| ext2/FAT32/ISO9660 cache | done, merged into dev; buffered writes on ext2/FAT32 on `0.5/cache-writeback` | read paths use page cache; ext2/FAT32 write paths update cache pages as dirty and write back via `writepage` |
| Workqueue | done, merged into dev | one `kworker`, FIFO, boot self test; page-cache periodic writeback uses it |
| Cache observability | done, merged into dev; writeback counters added on `0.5/cache-writeback` | `/proc/pagecache` and `/sys/kernel/debug/page-cache/stats` expose dirty/writebacks/writeback_errors |
| debugfs | done except lock state, merged into dev | `0.5/debugfs`, merged into the page-cache integration branch; `debugfs-check` |
| Process capabilities | done, merged into dev | `0.5/security`: effective/permitted/inheritable sets, syscall checks |
| File capabilities | partial | in-memory side table keyed by path; not persistent, no xattr format |
| rlimits | done, merged into dev | CPU, AS (approximate), NOFILE, NPROC; `security-check` |
| Hardening | partial (this branch) | stack canary; kernel task stacks mapped with an unmapped guard page in a dedicated VA range; kernel image W^X enforced/checked (`paging_enforce_kernel_wx`); ao loader section protections kept; user-copy audit script + dhcp/copy_user_string fixes; Limine HHDM still not fully rewritten |
| Demand paging / file mmap | done for private file mappings, merged into dev; shared writes still rejected | `0.5/page-cache` |
| POSIX gaps | partial: rename/renameat (ramfs, ext2, FAT32), truncate/ftruncate, real stat dev/ino, symlink/readlink/lstat (ramfs + ext2; FAT32 returns EOPNOTSUPP), getdents d_type/cookie round-trip for partial reads; mutation-stable dir cookies and fsync metadata/writeback semantics still open | `0.5/posix-fs`, `0.5/symlink` |
| SMP per-CPU work | partial | per-CPU runqueues/locks, wake-time balancing, per-CPU counters, task deferred reap, lock-order doc; cross-CPU stealing and broader lock assertions remain |
| Wayland window manager | blocked: protocol/focus/key routing work, but frames after the first PAGE_FLIP are not visible; branches not merged | `0.5/wayland-wm` |
| Toybox test mode | done, merged: applet subset green; dash loses an mmap heap page under repeated command substitution (open POSIX defect) | `0.5/toybox` |
| Soak workflow | workflow and in-guest workload added; full 3-hour gate run pending | `0.5/soak`: `user/soak.c`, `tools/soak.sh`, `.github/workflows/soak.yml`, `Documentation/soak.md` |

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

- [ ] Page cache: core, ext2/FAT32/ISO9660, LRU reclaim, counters and
      flush callback are merged into `dev`. On `0.5/cache-writeback`:
      sequential readahead is wired into ext2/FAT32/ISO9660 reads (post-copy,
      same owner/index/load context), dirty/writeback/error counters are
      exposed, a periodic kernel writeback thread flushes dirty pages, and
      ext2/FAT32 regular file writes are buffered through the cache (metadata
      updated, data marked dirty, sync/fsync/close/halt flush). ISO9660 stays
      read-only. `tools/page-cache-check.sh` verifies ext2 buffered write,
      read-back, readahead counter, and on-disk bytes/size with
      `e2fsck -fn`/debugfs. FAT32 buffered writeback is implemented but not
      yet covered by a dedicated FAT32 QEMU+fsck.fat/mtools writeback check.
      Not merged into `dev`.
- [ ] Demand paging and file-backed `mmap` work under pressure; `msync`
      flushes; allocation failure returns `-ENOMEM` without a panic.
- [ ] SMP: per-CPU runqueues, workqueue, deferred free, lock audit; four-CPU
      stress run shows no lockups and no lost wakeups. Per-CPU runqueues,
      wake-time balancing, per-CPU scheduler counters and task-stack deferred
      reap are in progress; cross-CPU work stealing and broader lock
      assertions remain.
- [ ] POSIX: `rename`, `truncate`, `symlink`/`readlink`, stable directory
      offsets, `fsync` and metadata after writeback.
- [ ] Debugfs exposes memory, scheduler, block, network, module and
      page-cache state; core scheduler lock counters are exposed, but full
      held-lock/owner tracking remains to be added. Merged into `dev`.
- [ ] Security: process capabilities, file-cap side table, rlimits and
      stack protector are merged. This branch adds real unmapped kernel-stack
      guard pages (dedicated VA mapping), kernel-image W^X enforcement/check,
      and a repeatable user-copy audit with fixes for missing range checks.
      Remaining: Limine HHDM is not fully NX-rewritten, ao-loader protection
      cannot split 1GB huge direct-map pages, and file capabilities are still
      an in-memory side table (no persistence).
- [ ] Wayland: minimal window manager with several toplevels, focus, pointer,
      resize; deterministic screendump test in CI.
- [ ] Toybox subset and BSD utilities run unmodified in test mode; the limits
      of that mode are documented.
- [ ] Soak: two hours under load and one hour idle on four CPUs, in a
      dedicated GitHub Actions workflow (not per-push), with no panic, no
      lost wakeups and memory returning near the baseline. Workflow and
      in-guest workload are implemented (`tools/soak.sh`, `user/soak.c`,
      `.github/workflows/soak.yml`); the full 3-hour QEMU/TCG run is still
      pending before the tag.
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
