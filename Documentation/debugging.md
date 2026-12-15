# Debugging and reliability (0.6.0)

This document describes the debug-only reliability features added for the
0.6.0 cycle. They are intentionally scoped for atto's small kernel and are
not a full Linux KASAN/lockdep implementation.

## Build options

All features are off by default so release images stay small.

| Option | Purpose |
| --- | --- |
| `ATTO_DEBUG_IMAGE=ON` | Convenience switch: enables KASAN, lockdep, tracepoints, fault injection and boot selftests. |
| `ATTO_KASAN=ON` | Enable the KASAN-like slab/page memory checks. |
| `ATTO_LOCKDEP=ON` | Enable lock-order and lock-misuse checks. |
| `ATTO_TRACE=ON` | Enable lightweight tracepoints and the debugfs trace buffer. |
| `ATTO_FAULT_INJECT=ON` | Enable allocation-failure injection hooks. |
| `ATTO_DEBUG_SELFTEST=ON` | Run deterministic debug selftests at boot (used by `tools/debug-check.sh`). |

Example debug build:

```sh
cmake -S . -B build/debug-image -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/x86_64-toolchain.cmake \
  -DCMAKE_BUILD_TYPE=Debug \
  -DATTO_DEBUG_IMAGE=ON
cmake --build build/debug-image -j"$(nproc)"
./tools/debug-check.sh build/debug-image/atto.iso
```

## KASAN-like checks

`CONFIG_ATTO_KASAN` adds a small debug allocator checker:

- **Slab redzones**: `kmalloc` returns an object surrounded by redzones.
  `kfree` checks the redzones and reports `slab-redzone-overflow`.
- **Slab poison/quarantine**: freed slab objects are poisoned and placed in a
  small quarantine so use-after-free writes are detected when the quarantine
  entry is checked/drained. Reports `use-after-free` / `double-free`.
- **Page allocator checks**: freed pages are poisoned with a magic marker.
  Double frees are detected and reported as `page-double-free`; stale poison
  corruption is reported as `page-use-after-free`.

The boot selftest (`CONFIG_ATTO_DEBUG_SELFTEST`) performs a deliberate slab
overflow and a deliberate slab use-after-free/quarantine corruption, plus a
deliberate page double-free. It prints clear `atto: kasan ... detected`
markers and `atto: kasan selftest ok`.

Limitations:

- Not compiler-instrumented shadow memory (no `-fsanitize=kernel-address`).
- Not a full address-space shadow map; checks are allocator-boundary checks.
- Page checks are lightweight (magic + poison in the first bytes) and do not
  track full per-page lifetime metadata.
- Quarantine is fixed-size (256 entries).

## Lockdep-like checks

`CONFIG_ATTO_LOCKDEP` instruments spinlock acquire/release and keeps a small
per-CPU held-lock stack and lock-class order table.

It detects:

- double lock of the same lock on the same CPU;
- lock-order inversion (A then B, later B then A);
- unlock without a held lock / unlock of a not-held lock.

The boot selftest establishes an A->B order then deliberately takes B->A and
expects `atto: lockdep inversion detected`.

Limitations:

- Not a full Linux lockdep (no IRQ-context class matrix, no lockdep_map
  classes per static lock site, no cross-release dependency graph beyond the
  simple order table).
- Class identity is the lock object pointer (simple and local to this boot).
- Held-lock stack is fixed-size per CPU.
- The checker uses a small internal gate, not a tracked spinlock.

## Tracepoints

`CONFIG_ATTO_TRACE` provides lightweight tracepoints recorded into a fixed
ring buffer (256 events) and per-kind counters.

Instrumented points:

- `syscall`: syscall dispatch (id = syscall number).
- `page_cache`: lookup hit/miss.
- `sched`: enqueue and schedule.
- `block_io`: block read/write (id 1=read, 2=write).

Debugfs exposes the counters and recent events at:

```
/sys/kernel/debug/trace/events
```

The boot selftest records a syscall tracepoint and checks the counter
increases (`atto: trace selftest ok`).

Limitations:

- Fixed ring buffer, no per-CPU buffers.
- No timestamp/CPU field in the event record.
- Not a general tracing framework; no dynamic enable/disable per event.

## Fault injection

`CONFIG_ATTO_FAULT_INJECT` adds allocation-failure hooks controlled by a
boot/test knob (the kernel API and boot selftest). The current state is
exposed read-only in debugfs:

```
/sys/kernel/debug/fault/inject
```

Hooks:

- `kmalloc` (slab allocator)
- `phys` (physical page allocator)
- `page_cache` (page-cache miss/load allocation path)
- `vfs` (VFS node allocation)

The boot selftest injects a kmalloc failure and checks `kmalloc()` returns
`NULL` cleanly, then injects a page-cache failure and checks
`page_cache_get_page()` returns `NULL` with `-ENOMEM` and no panic/leak
(`atto: fault inject selftest ok`).

Limitations:

- Control is API/boot-selftest oriented; debugfs is status-only (read-only).
- Not a systematic fault-injection framework covering every allocation site.
- No userspace control interface yet.

## Debug image and CI

The debug image is built separately with `ATTO_DEBUG_IMAGE=ON`. CI has a
`debug-image` job that builds it and runs:

```sh
./tools/debug-check.sh build/debug-image/atto.iso
./tools/debugfs-check.sh build/debug-image/atto.iso
```

The normal debug/release build keeps all debug options off by default.
