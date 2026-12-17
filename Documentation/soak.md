# Soak test

The 0.5.0 soak gate exercises the kernel under mixed load on four CPUs and
then checks that it idles cleanly. It is not a per-push CI check; it runs as
`workflow_dispatch` or on the weekly schedule.

## Workload

`/bin/soak [load_seconds] [idle_seconds] [report_every]` runs a deterministic
loop during the load phase:

- file I/O on ramfs: create, write, read, rewrite, rename, truncate, unlink;
- fork/exec churn: a plain fork/exit child and a fork/exec of `/bin/echo`;
- anonymous `mmap`/touch/`munmap` and file-backed private `mmap` reads;
- a TCP loopback client/server exchange on `127.0.0.1`;
- periodic progress lines with `/proc/meminfo` and `/proc/pagecache` counters.

After the load phase it idles for the requested duration, printing counters,
then prints a final counter line and `soak: PASS`.

## Local run

Build the debug ISO, then run a short validation (default 120s load + 30s
idle, 4 CPUs):

```sh
cmake --preset x86_64-debug
cmake --build --preset x86_64-debug
./tools/soak.sh build/x86_64-debug/atto.iso
```

Environment variables:

- `SOAK_LOAD_SECONDS` (default `120`)
- `SOAK_IDLE_SECONDS` (default `30`)
- `SOAK_REPORT_EVERY` (default `25`)
- `SOAK_CPUS` (default `4`)
- `SOAK_MIN_FREE_RATIO` (default `40`, final free/available memory must stay
  at or above this percentage of the baseline)
- `SOAK_BOOT_MARGIN` (default `120`, seconds added to the QEMU timeout)
- `SOAK_WALL_CONTROL` (default `0`; `1` makes the host end the load and idle
  phases after wall-clock time using control bytes, immune to guest timer
  tick lag under TCG; the CI workflow sets this)
- `SOAK_CONTROL_SLACK` (default `20`, extra wall seconds added to the load
  phase in wall-control mode)

QEMU TCG is slow, so the local defaults are intentionally short.

## Release gate

The 0.5.0 gate requires two hours under load and one hour idle on four CPUs
with no panic, no assertion, no lost wakeups, and memory returning near the
baseline. Run it with:

```sh
SOAK_WALL_CONTROL=1 SOAK_LOAD_SECONDS=7200 SOAK_IDLE_SECONDS=3600 \
  ./tools/soak.sh build/x86_64-debug/atto.iso
```

`SOAK_WALL_CONTROL=1` is important for long TCG runs: guest monotonic time can
advance more slowly than wall time on a contended runner, and the host-driven
mode still guarantees at least two hours of load and one hour of idle wall
time while keeping the job under GitHub's six-hour limit. The host waits for
the guest prompt, sends the command slowly, sends `s` at the end of load and
waits for the `soak: load done` marker, then sends `q` after the idle period
and waits for `soak: PASS`, retrying a lost serial byte before giving up.

Or trigger `.github/workflows/soak.yml`, which defaults to 120 load minutes
and 60 idle minutes.

The workflow and in-guest workload are implemented on this branch. The full
3-hour run has not been completed in this change and remains required before
tagging `v0.5.0`.
