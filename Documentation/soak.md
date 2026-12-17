# Soak test

The 0.6.0 soak gate exercises the kernel under mixed load on four CPUs and
then checks that it idles cleanly. It runs as `workflow_dispatch` or on the
weekly schedule, and the full 8-hour release gate is run locally or on a
self-hosted runner.

## Workload

`/bin/soak [load_seconds] [idle_seconds] [report_every] [min_free_ratio]`
runs a deterministic loop during the load phase:

- file I/O on ramfs: create, write, read, rewrite, rename, truncate, unlink;
- fork/exec churn: a plain fork/exit child and a fork/exec of `/bin/hello`;
- anonymous `mmap`/touch/`munmap` and file-backed private `mmap` reads;
- a TCP loopback client/server exchange on `127.0.0.1`;
- periodic progress lines with memory, page-cache, scheduler and TCP counters.

The TCP counter is the number of successful loopback request/response
exchanges completed by the soak (`tcp=`). Scheduler counters are summed from
`/sys/kernel/debug/scheduler/tasks` when debugfs is mounted (`sched_switches=`,
`sched_wakeups=`); if the file is unavailable they are reported as zero.

After the load phase it idles for the requested duration, printing counters,
then prints a final counter line and `soak: PASS`.

The guest fails early (`soak: FAIL leak_growth`) if memory drops below the
configured baseline ratio during the run. The host script also checks every
reported counter line, so leak growth over the whole run is rejected even if
memory appears to recover before the final sample.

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
- `SOAK_LOAD_MINUTES` / `SOAK_IDLE_MINUTES` (override seconds)
- `SOAK_LOAD_HOURS` / `SOAK_IDLE_HOURS` (override minutes/seconds)
- `SOAK_REPORT_EVERY` (default `25`)
- `SOAK_CPUS` (default `4`)
- `SOAK_MIN_FREE_RATIO` (default `40`, sampled and final free/available memory
  must stay at or above this percentage of the baseline)
- `SOAK_BOOT_MARGIN` (default `120`, seconds added to the QEMU timeout)
- `SOAK_WALL_CONTROL` (default `0`; `1` makes the host end the load and idle
  phases after wall-clock time using control bytes, immune to guest timer
  tick lag under TCG; the CI workflow sets this)
- `SOAK_CONTROL_SLACK` (default `20`, extra wall seconds added to the load
  phase in wall-control mode)

QEMU TCG is slow, so the local defaults are intentionally short. The host
waits for the guest `atto# ` prompt before sending the soak command, sends the
command a character at a time, and exits the shell after the markers are
confirmed. In wall-control mode it sends `s` at the end of the load phase and
waits for `soak: load done`, then sends `q` after the idle phase and waits for
`soak: PASS`, retrying a lost serial byte before giving up.

## Release gate

The 0.6.0 gate requires eight hours under load on four CPUs, then an idle
phase with counters, with no panic, no assertion, no lost wakeup, and no leak
growth.

GitHub Actions jobs are limited to 6 hours, so the full 8-hour loaded gate
cannot be completed in one GitHub-hosted job. The workflow
`.github/workflows/soak.yml` runs a CI soak that fits the limit (default 240
minutes load + 60 minutes idle, 5 hours total) and refuses larger totals.

`SOAK_WALL_CONTROL=1` is important for long TCG runs: guest monotonic time can
advance more slowly than wall time on a contended runner, and the host-driven
mode guarantees at least the requested wall-time load and idle phases.

Run the full 0.6.0 gate locally or on a self-hosted runner:

```sh
SOAK_WALL_CONTROL=1 SOAK_LOAD_HOURS=8 SOAK_IDLE_MINUTES=60 \
  SOAK_BOOT_MARGIN=300 ./tools/soak.sh build/x86_64-debug/atto.iso
```

For a shorter confidence run before the full gate:

```sh
SOAK_WALL_CONTROL=1 SOAK_LOAD_MINUTES=60 SOAK_IDLE_MINUTES=15 \
  ./tools/soak.sh build/x86_64-debug/atto.iso
```

## Status

Implemented and merged:

- long-run soak workload with configurable load/idle phases (hours/minutes/
  seconds), periodic memory/page-cache/scheduler/TCP counters, whole-run
  leak-growth limits, and clean halt;
- host wall-clock control bytes, prompt handshake and retry of lost control
  bytes in `tools/soak.sh`;
- `tools/soak-selftest.sh` synthetic-log checks for pass, leak-growth, guest
  failure, and missing-marker (hang/timeout) cases;
- `.github/workflows/soak.yml` weekly/manual CI soak within the GitHub 6-hour
  job limit (default 240 load + 60 idle minutes, wall-controlled).

Validated locally (2026-12-17): `soak-selftest.sh` passes; short 4-CPU soak
runs pass with the default and wall-control paths.

Not completed:

- the full 0.6.0 release gate (8 hours loaded plus idle on four CPUs). This
  must be run locally or on a self-hosted runner and recorded before tagging
  `v0.6.0`; GitHub-hosted jobs are limited to 6 hours.
