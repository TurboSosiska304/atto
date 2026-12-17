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
The guest workload measures both phases with `CLOCK_REALTIME`, which is
backed by the CMOS RTC wall clock, so the requested load and idle durations
are wall-clock time even when TCG guest timer ticks vary. The CI workflow no
longer relies on late serial control bytes to end the phases.

QEMU TCG is slow, so the local defaults are intentionally short.

## Release gate

The 0.5.0 gate requires two hours under load and one hour idle on four CPUs
with no panic, no assertion, no lost wakeups, and memory returning near the
baseline. Run it with:

```sh
SOAK_LOAD_SECONDS=7200 SOAK_IDLE_SECONDS=3600 \
  ./tools/soak.sh build/x86_64-debug/atto.iso
```

`CLOCK_REALTIME`/RTC wall time keeps the phases accurate under TCG, and the
host still waits for the guest prompt before sending the command and waits
for the `soak: PASS` marker before exiting the shell.

Or trigger `.github/workflows/soak.yml`, which defaults to 120 load minutes
and 60 idle minutes.

The workflow and in-guest workload are implemented on this branch. The full
3-hour run has not been completed in this change and remains required before
tagging `v0.5.0`.
