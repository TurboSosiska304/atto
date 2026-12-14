# debugfs

`debugfs` is a read-only, generated filesystem mounted at
`/sys/kernel/debug`. Like procfs, it has no storage: directory entries are
produced in `readdir` and file content is rendered when the file is read.
The content reflects the current kernel state.

## Tree

```text
/sys/kernel/debug/
  memory/
    free
    total
  scheduler/
    tasks
  block/
    devices
  network/
    devices
  modules/
    list
  page-cache/
    stats
  locks/
    state
  trace/
    events
  fault/
    inject
```

## Files

| Path | Content |
| --- | --- |
| `memory/free` | `MemFree:` in bytes, from `phys_stats_get()` |
| `memory/total` | `MemTotal:` in bytes, from `phys_stats_get()` |
| `scheduler/tasks` | Live tasks (`pid`, `name`, `state`, `ticks`) from `task_collect_info()` |
| `block/devices` | Registered block devices: name, sectors, sector size, bytes, read-only, partition |
| `network/devices` | Registered net devices: name, link state, MAC, IPv4, IPv6 link-local/global |
| `modules/list` | Loaded `.ao` modules: name, version, refcount |
| `page-cache/stats` | Page cache status, cached pages, hit/miss/insertion/eviction/flush counters and workqueue depth |
| `locks/state` | Spinlock acquisition/contention counters |
| `trace/events` | Tracepoint counters and recent ring-buffer events (when `ATTO_TRACE=ON`) |
| `fault/inject` | Fault-injection state (when `ATTO_FAULT_INJECT=ON`) |

## Ownership model

- debugfs is mounted once by init at `/sys/kernel/debug`.
- The filesystem is read-only (`ro` in the mount table) and files are
  exposed as `0444`, directories as `0555`.
- There is no per-user ownership model beyond the VFS mode/uid/gid fields;
  the tree is global kernel state intended for inspection and debugging.
- Values are generated on read, so there is no cached file content to keep
  consistent.

## Limitations

- The tree is fixed and small; there is no generic registration API for
  drivers or subsystems to add files yet.
- Values are rendered into an 8 KiB buffer; large task/module lists are
  truncated by the buffer limit rather than paged.
- `scheduler/tasks` reports live tasks visible to `task_collect_info()`;
  it does not expose per-CPU runqueue counters yet.
- `block/devices` and `network/devices` report registered objects and their
  static/configured state, not I/O counters or error counters.
- `modules/list` reports loaded modules and refcounts; it does not expose
  symbol, section or signature details.
- `page-cache/stats` is a stub because the unified page cache is not
  present in this tree.

## Deliberately deferred

- Writable files and control knobs (debugfs in Linux is often writable;
  atto keeps it read-only for now).
- Tracing, tracepoints, log buffers and per-event records.
- Per-CPU scheduler counters, lock contention counters and SMP debug state
  (planned by the 0.5.0 scope, but not available as counters yet).
- Block I/O queue/in-flight/error counters and network packet/error/socket
  counters.
- Module signature policy/details beyond the loaded list.
- A driver/device-model debugfs registration interface.

## Check

`tools/debugfs-check.sh <atto.iso>` boots QEMU, runs `debugfstest`, and
requires the mount marker, every file marker, and a clean halt.
