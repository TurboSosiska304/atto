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
work=$(mktemp -d "${TMPDIR:-/tmp}/atto-debug-check.XXXXXX")
log="$work/serial.log"
fifo="$work/stdin"
qemu_pid=""

cleanup() {
  if [ -n "$qemu_pid" ]; then
    kill "$qemu_pid" 2>/dev/null || true
    wait "$qemu_pid" 2>/dev/null || true
  fi
  rm -rf "$work"
}
trap cleanup EXIT HUP INT TERM

wait_for_log() {
  marker="$1"
  limit="$2"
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

prompt_count() {
  grep -o 'atto# ' "$log" 2>/dev/null | wc -l | tr -d ' '
}

wait_for_prompts() {
  want="$1"
  limit="$2"
  waited=0
  while [ "$waited" -lt "$limit" ]; do
    if [ "$(prompt_count)" -ge "$want" ]; then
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

send_chars() {
  rest="$1"
  while [ -n "$rest" ]; do
    ch=${rest%"${rest#?}"}
    printf '%s' "$ch" >&3
    sleep 0.01
    rest=${rest#?}
  done
}

mkfifo "$fifo"
: > "$log"
timeout 90 qemu-system-x86_64 \
  -M q35 -accel tcg -cpu max -m 2G \
  -cdrom "$iso" -boot d -serial stdio -monitor none -display none -no-reboot \
  <"$fifo" >"$log" 2>&1 &
qemu_pid=$!
exec 3<>"$fifo"

if ! wait_for_prompts 1 60; then
  echo "debug-check: guest shell did not become ready" >&2
  tail -n 160 "$log" >&2 || true
  exit 1
fi
cr=$(printf '\r')
send_chars "debugfstest$cr"
wait_for_log "debugfstest: all ok" 30 || true
wait_for_prompts 2 30 || true
send_chars "exit$cr"
wait_for_log "atto: halting" 10 || true
exec 3>&-
kill "$qemu_pid" 2>/dev/null || true
wait "$qemu_pid" 2>/dev/null || true
qemu_pid=""

for marker in \
  "atto: kasan enabled" \
  "atto: kasan slab overflow detected" \
  "atto: kasan slab uaf detected" \
  "atto: kasan page double-free detected" \
  "atto: kasan selftest ok" \
  "atto: lockdep enabled" \
  "atto: lockdep inversion detected" \
  "atto: lockdep selftest start" \
  "atto: trace enabled" \
  "atto: trace selftest ok" \
  "atto: fault injection enabled" \
  "atto: fault inject kmalloc ok" \
  "atto: fault inject selftest ok" \
  "debugfstest: all ok" \
  "atto: halting"; do
  if ! grep -q "$marker" "$log"; then
    echo "debug-check: missing marker: $marker" >&2
    tail -n 160 "$log" >&2 || true
    exit 1
  fi
done

if grep -q "PANIC:" "$log"; then
  echo "debug-check: panic during boot" >&2
  tail -n 120 "$log" >&2 || true
  exit 1
fi

echo "debug-check: passed"
