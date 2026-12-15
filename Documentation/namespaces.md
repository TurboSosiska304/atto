# Namespaces and cgroup-like limits (0.6.0 preparatory)

This is preparatory 0.6.0 isolation work on the `0.6/namespaces` branch.
It is not a complete Linux namespace/cgroup implementation.

## Namespaces

Supported clone/unshare flags:

- `CLONE_NEWNS` (`0x00020000`): mount namespace
- `CLONE_NEWUTS` (`0x04000000`): UTS namespace
- `CLONE_NEWIPC` (`0x08000000`): IPC namespace
- `CLONE_NEWPID` (`0x20000000`): PID namespace

Syscalls (Linux x86_64 numbers): `unshare` (272), `setns` (308),
`sethostname` (170), `setdomainname` (171). `mount` (165) supports only
`proc` for namespace tests; `umount2` (166) returns `-ENOSYS`.

`/proc/<pid>/ns/{pid,mnt,uts,ipc}` exposes namespace IDs. `/proc/<pid>/status`
includes `NSpid/NSmnt/NSuts/NSipc`.

### PID namespace

- Processes have a namespace-local vpid. `getpid()`/`/proc` show the vpid in the
  caller's PID namespace.
- `clone(CLONE_NEWPID)` creates the child in a new PID namespace; the child gets
  vpid 1 in that namespace.
- `unshare(CLONE_NEWPID)` moves the caller into a new PID namespace and assigns
  a new vpid (vpid 1 becomes the namespace init view for that process).
- `/proc` and PID lookup filter by PID namespace visibility.
- A PID-namespace init (vpid 1 in non-root ns) reports ppid 0.

Limitations: one vpid per process (no nested per-namespace vpid mapping), no
PID namespace fd lifecycle beyond procfs nodes, cross-namespace parent/wait
semantics are simplified compared to Linux.

### Mount namespace

- Mount tables are per-mntns (`copy on unshare/clone(CLONE_NEWNS)`).
- VFS lookups and `/proc/mounts` consult the current mount namespace.
- The root mount namespace keeps legacy global node mount-root fallback for
  boot/runtime compatibility; non-root mnt namespaces do not fall back to global
  mount roots.
- `procfs` may be mounted more than once (each mount gets a generated root) so a
  mount can be demonstrated inside a namespace.

Limitations: no mount propagation, no umount, no bind mounts, no user mounts
except minimal `mount(..., "proc")`.

### UTS namespace

- `hostname` and `domainname` are per-UTS namespace.
- `uname()` reads the current UTS namespace.
- `sethostname`/`setdomainname` update the current UTS namespace.

### IPC namespace

- IPC namespace is a real kernel object with distinct ID/visibility and is
  copied/created by clone/unshare.
- atto currently has no SysV IPC or POSIX mqueue objects; IPC namespace
  therefore isolates namespace identity/state container only (documented scope).

Not supported in 0.6.0 preparatory work: user namespaces, network namespaces.

## cgroup-like limits

atto provides a small cgroup-like mechanism (not Linux cgroupfs).

Syscall: `SYS_atto_cgroup` (450).

Commands:

- `ATTO_CGROUP_NEW` (1): create group, returns id
- `ATTO_CGROUP_JOIN` (2, id): join group
- `ATTO_CGROUP_SET` (3, id, kind, value): set limit
- `ATTO_CGROUP_KILL` (4, id): mark/kill tasks in group

Limit kinds:

- `ATTO_CGROUP_SET_PIDS_MAX` (1): max process count in group
- `ATTO_CGROUP_SET_MEM_MAX` (2): max memory bytes (coarse)
- `ATTO_CGROUP_SET_CPU_MAX` (3): max CPU ticks

Enforcement:

- PIDs: checked on fork; fork refused with `-EAGAIN` when limit is reached.
- Memory: charged on `brk` growth and `mmap`; refused cleanly (`-ENOMEM` / brk
  unchanged) when limit would be exceeded. `munmap`/`brk` shrink uncharge
  best-effort (coarse accounting; no kernel memory leak).
- CPU: charged on scheduler ticks; when exceeded the process/group is terminated
  (SIGKILL/group exit path).

No kernel panics/leaks are expected on limit failures; memory accounting is
coarse and documented as best-effort.
