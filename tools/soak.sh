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
log=$(mktemp)
trap 'rm -f "$log"' EXIT HUP INT TERM

# QEMU TCG is slow, so local defaults are short. The release gate uses
# longer values (e.g. SOAK_LOAD_HOURS=8 SOAK_IDLE_HOURS=0 for the 0.6.0
# loaded phase, or the split workflow described in Documentation/soak.md).
if [ -n "${SOAK_LOAD_HOURS:-}" ]; then
  load_seconds=$((SOAK_LOAD_HOURS * 3600))
elif [ -n "${SOAK_LOAD_MINUTES:-}" ]; then
  load_seconds=$((SOAK_LOAD_MINUTES * 60))
else
  load_seconds=${SOAK_LOAD_SECONDS:-120}
fi
if [ -n "${SOAK_IDLE_HOURS:-}" ]; then
  idle_seconds=$((SOAK_IDLE_HOURS * 3600))
elif [ -n "${SOAK_IDLE_MINUTES:-}" ]; then
  idle_seconds=$((SOAK_IDLE_MINUTES * 60))
else
  idle_seconds=${SOAK_IDLE_SECONDS:-30}
fi
report_every=${SOAK_REPORT_EVERY:-25}
cpus=${SOAK_CPUS:-4}
min_free_ratio=${SOAK_MIN_FREE_RATIO:-40}
boot_margin=${SOAK_BOOT_MARGIN:-120}
qemu_timeout=$((load_seconds + idle_seconds + boot_margin))

if ! command -v qemu-system-x86_64 >/dev/null 2>&1; then
  echo "soak: qemu-system-x86_64 not found" >&2
  exit 1
fi

case "$load_seconds" in
  ''|*[!0-9]*) echo "soak: invalid load_seconds: $load_seconds" >&2; exit 2 ;;
esac
case "$idle_seconds" in
  ''|*[!0-9]*) echo "soak: invalid idle_seconds: $idle_seconds" >&2; exit 2 ;;
esac
case "$report_every" in
  ''|*[!0-9]*|0) echo "soak: invalid report_every: $report_every" >&2; exit 2 ;;
esac

echo "soak: config load=${load_seconds}s idle=${idle_seconds}s cpus=${cpus} report_every=${report_every} min_free_ratio=${min_free_ratio} timeout=${qemu_timeout}s"

qemu_status=0
fifo="$log.fifo"
rm -f "$fifo"
mkfifo "$fifo"
trap 'rm -f "$log" "$fifo"' EXIT HUP INT TERM

(
  sleep 5
  printf 'soak %s %s %s %s\r' "$load_seconds" "$idle_seconds" "$report_every" "$min_free_ratio"
  # Wait for the soak workload to finish, then exit the shell.
  sleep $((load_seconds + idle_seconds + 30))
  printf 'exit\r'
) >"$fifo" &
feeder_pid=$!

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

while kill -0 "$qemu_pid" 2>/dev/null; do
  if grep -q "atto: halting" "$log" 2>/dev/null; then
    sleep 1
    kill "$qemu_pid" 2>/dev/null || true
    break
  fi
  sleep 2
done

wait "$qemu_pid" || qemu_status=$?
kill "$feeder_pid" 2>/dev/null || true
wait "$feeder_pid" 2>/dev/null || true
rm -f "$fifo" 

if [ "$qemu_status" -eq 124 ]; then
  echo "soak: qemu hit timeout after ${qemu_timeout}s" >&2
fi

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

if grep -q "soak: FAIL" "$log"; then
  echo "soak: guest reported failure" >&2
  grep -n "soak: FAIL" "$log" | tail -n 10 >&2 || true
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

# Leak-growth check over the whole run: every counter line must stay above the
# baseline-derived limit. This catches monotonic leaks that recover before the
# final sample would miss if the limit were only applied at the end.
leak_fail=0
while IFS= read -r line; do
  sample_free=$(printf '%s\n' "$line" | sed -n 's/.*memfree_kb=\([0-9][0-9]*\).*/\1/p')
  sample_avail=$(printf '%s\n' "$line" | sed -n 's/.*memavail_kb=\([0-9][0-9]*\).*/\1/p')
  if [ -z "$sample_free" ]; then
    continue
  fi
  if [ -z "$sample_avail" ]; then
    sample_avail=$sample_free
  fi
  if [ "$sample_free" -lt "$min_free" ] && [ "$sample_avail" -lt "$min_avail" ]; then
    echo "soak: leak-growth limit violated: $line" >&2
    leak_fail=1
  fi
done <<EOF
$(grep -E "soak: (progress|after_load|idle|final) " "$log" || true)
EOF

if [ "$leak_fail" -ne 0 ]; then
  echo "soak: memory did not stay near baseline over the whole run" >&2
  tail -n 120 "$log" >&2 || true
  exit 1
fi

if [ "$final_free" -lt "$min_free" ] && [ "$final_avail" -lt "$min_avail" ]; then
  echo "soak: memory did not return near baseline" >&2
  tail -n 120 "$log" >&2 || true
  exit 1
fi

echo "soak: passed"
