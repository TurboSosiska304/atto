#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -ne 1 ]; then
  echo "usage: $0 <atto.iso>" >&2
  exit 2
fi

iso=$1
work=$(mktemp -d "${TMPDIR:-/tmp}/atto-soak.XXXXXX")
log="$work/serial.log"
fifo="$work/stdin"
mkfifo "$fifo"
qemu_pid=""
cleanup() {
  if [ -n "$qemu_pid" ]; then
    kill "$qemu_pid" 2>/dev/null || true
    wait "$qemu_pid" 2>/dev/null || true
  fi
  rm -rf "$work"
}
trap cleanup EXIT HUP INT TERM

# QEMU TCG is slow, so local defaults are short. The release gate uses
# longer values (e.g. SOAK_LOAD_SECONDS=7200 SOAK_IDLE_SECONDS=3600).
load_seconds=${SOAK_LOAD_SECONDS:-120}
idle_seconds=${SOAK_IDLE_SECONDS:-30}
report_every=${SOAK_REPORT_EVERY:-25}
cpus=${SOAK_CPUS:-4}
min_free_ratio=${SOAK_MIN_FREE_RATIO:-40}
boot_margin=${SOAK_BOOT_MARGIN:-120}
wall_control=${SOAK_WALL_CONTROL:-0}
control_slack=${SOAK_CONTROL_SLACK:-20}
qemu_timeout=$((load_seconds + idle_seconds + boot_margin))

if ! command -v qemu-system-x86_64 >/dev/null 2>&1; then
  echo "soak: qemu-system-x86_64 not found" >&2
  exit 1
fi

echo "soak: config load=${load_seconds}s idle=${idle_seconds}s cpus=${cpus} timeout=${qemu_timeout}s wall_control=${wall_control}"

wait_for_log() {
  marker=$1
  limit=$2
  waited=0
  while [ "$waited" -lt "$limit" ]; do
    if grep -q "$marker" "$log" 2>/dev/null; then
      return 0
    fi
    if [ -n "$qemu_pid" ] && ! kill -0 "$qemu_pid" 2>/dev/null; then
      return 1
    fi
    sleep 1
    waited=$((waited + 1))
  done
  return 1
}

timeout "$qemu_timeout" qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu max \
  -smp "$cpus" \
  -m 2G \
  -cdrom "$iso" \
  -boot d \
  -serial stdio \
  -monitor none \
  -display none \
  -no-reboot <"$fifo" >"$log" 2>&1 &
qemu_pid=$!
exec 3>"$fifo"

# Wait for the guest shell prompt instead of a fixed boot delay; commands
# typed too early can be dropped before the guest serial driver reads them.
if ! wait_for_log "atto# " 180; then
  echo "soak: guest shell did not become ready" >&2
  tail -n 120 "$log" >&2 || true
  exit 1
fi

send_chars() {
  rest=$1
  while [ -n "$rest" ]; do
    ch=${rest%"${rest#?}"}
    printf '%s' "$ch" >&3
    sleep 0.02
    rest=${rest#?}
  done
}

cr=$(printf '\r')
if [ "$wall_control" = "1" ]; then
  # Host-driven phases: QEMU TCG guest timer ticks can lag wall time on
  # loaded CI runners. Send the command a character at a time so a slow
  # guest never drops the tail token, wait load_seconds wall time before
  # stopping load, confirm the guest saw it, then idle for idle_seconds
  # before requesting PASS. Retry control bytes if serial input was lost.
  send_chars "soak $load_seconds $idle_seconds $report_every ctl$cr"
  sleep $((load_seconds + control_slack))
  attempts=0
  while [ "$attempts" -lt 5 ]; do
    printf 's' >&3
    if wait_for_log "soak: load done " 10; then
      break
    fi
    attempts=$((attempts + 1))
  done
  if ! grep -q "soak: load done " "$log" 2>/dev/null; then
    echo "soak: missing marker: soak: load done " >&2
    grep -a "soak:" "$log" | tail -n 20 >&2 || true
    exit 1
  fi
  sleep $((idle_seconds + 5))
  attempts=0
  while [ "$attempts" -lt 5 ]; do
    printf 'q' >&3
    if wait_for_log "soak: PASS " 15; then
      break
    fi
    attempts=$((attempts + 1))
  done
  if ! grep -q "soak: PASS " "$log" 2>/dev/null; then
    echo "soak: missing marker: soak: PASS " >&2
    grep -a "soak:" "$log" | tail -n 20 >&2 || true
    exit 1
  fi
  sleep 2
  printf 'exit\r' >&3
else
  send_chars "soak $load_seconds $idle_seconds $report_every$cr"
  # Wait for the wall-clock workload to finish, then exit the shell.
  wait_for_log "soak: PASS " "$((load_seconds + idle_seconds + 60))" || true
  if kill -0 "$qemu_pid" 2>/dev/null; then
    printf 'exit\r' >&3
  fi
fi

exec 3>&-
wait "$qemu_pid" 2>/dev/null || true
qemu_pid=""

if grep -q "PANIC:" "$log"; then
  echo "soak: panic detected" >&2
  grep -n "PANIC:" "$log" | tail -n 5 >&2 || true
  tail -n 120 "$log" >&2 || true
  exit 1
fi

if grep -q "ASSERT" "$log"; then
  echo "soak: assertion detected" >&2
  grep -n "ASSERT" "$log" | tail -n 5 >&2 || true
  tail -n 120 "$log" >&2 || true
  exit 1
fi

for marker in \
  "soak: start load=${load_seconds} idle=${idle_seconds}" \
  "soak: baseline " \
  "soak: load done " \
  "soak: PASS "; do
  if ! grep -q "$marker" "$log"; then
    echo "soak: missing marker: $marker" >&2
    tail -n 160 "$log" >&2 || true
    exit 1
  fi
done

if ! grep -q "atto: halting" "$log"; then
  echo "soak: missing clean halt marker" >&2
  tail -n 120 "$log" >&2 || true
  exit 1
fi

baseline_line=$(grep "soak: baseline " "$log" | tail -n 1)
final_line=$(grep "soak: final " "$log" | tail -n 1)

baseline_free=$(printf '%s\n' "$baseline_line" | sed -n 's/.*memfree_kb=\([0-9][0-9]*\).*/\1/p')
final_free=$(printf '%s\n' "$final_line" | sed -n 's/.*memfree_kb=\([0-9][0-9]*\).*/\1/p')
baseline_avail=$(printf '%s\n' "$baseline_line" | sed -n 's/.*memavail_kb=\([0-9][0-9]*\).*/\1/p')
final_avail=$(printf '%s\n' "$final_line" | sed -n 's/.*memavail_kb=\([0-9][0-9]*\).*/\1/p')

if [ -z "$baseline_free" ] || [ -z "$final_free" ]; then
  echo "soak: could not parse memory counters" >&2
  echo "baseline: $baseline_line" >&2
  echo "final: $final_line" >&2
  exit 1
fi

if [ -z "$baseline_avail" ]; then
  baseline_avail=$baseline_free
fi
if [ -z "$final_avail" ]; then
  final_avail=$final_free
fi

min_free=$((baseline_free * min_free_ratio / 100))
min_avail=$((baseline_avail * min_free_ratio / 100))

echo "soak: baseline_memfree_kb=${baseline_free} final_memfree_kb=${final_free} min_free_kb=${min_free}"
echo "soak: baseline_memavail_kb=${baseline_avail} final_memavail_kb=${final_avail} min_avail_kb=${min_avail}"

if [ "$final_free" -lt "$min_free" ] && [ "$final_avail" -lt "$min_avail" ]; then
  echo "soak: memory did not return near baseline" >&2
  tail -n 120 "$log" >&2 || true
  exit 1
fi

echo "soak: passed"
