# procfs

`procfs` is a generated, read-only filesystem mounted at `/proc`. It has no
storage: directory entries are produced in `readdir` and file content is
rendered when the file is read.

## Files

| Path | Content |
| --- | --- |
| `/proc/self` | Directory for the calling task |
| `/proc/<pid>` | Directory for a live task |
| `/proc/<pid>/status` | Name, state, pid, ppid, uid, gid, threads |
| `/proc/<pid>/cmdline` | Exec name (see the limitation below) |
| `/proc/meminfo` | MemTotal, MemFree and MemAvailable in KiB |
| `/proc/mounts` | Mounted filesystems in `source path type options 0 0` form |

Directories are created on lookup and linked into the parent. A cached pid
directory is dropped when the process disappears. `stat` reports size 0 for
generated files, and reads always reflect the current kernel state.

## Limitations

- The task structure does not retain `argv`, so `cmdline` is the exec name,
  not the original command line.
- `Threads` is always 1; thread groups are not exposed separately.
- There is no `/proc/self/fd`, `/proc/<pid>/maps`, `/proc/stat` or
  `/proc/uptime` yet.
- Values are rendered into a 2048-byte buffer; the mount table is truncated
  if it does not fit.
- `sysfs` and `debugfs` do not exist. `sysfs` reflects a device model atto
  does not have, and `debugfs` would be a new unstable ABI; both are
  deliberately postponed.

## Check

`tools/procfs-check.sh <atto.iso>` boots QEMU, runs `proctest`, and requires
the mount marker, every file marker, a successful directory listing with
`self`, `meminfo`, `mounts` and at least one pid, and a clean halt.
