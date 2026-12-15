#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

pass_log="$tmp/pass.log"
leak_log="$tmp/leak.log"
hang_log="$tmp/hang.log"

cat > "$pass_log" <<'LOG'
atto: booted
atto# 
soak: start load=2 idle=1 report_every=1 min_free_ratio=40
soak: baseline memfree_kb=100000 memavail_kb=100000 pc_pages=10
soak: progress iter=1 tcp=1 memfree_kb=90000 memavail_kb=90000 pc_pages=12 pc_dirty=0 pc_hits=1 pc_misses=2 sched_switches=10 sched_wakeups=5
soak: progress iter=2 tcp=2 memfree_kb=89000 memavail_kb=89000 pc_pages=12 pc_dirty=0 pc_hits=2 pc_misses=3 sched_switches=20 sched_wakeups=10
soak: load done iter=2 tcp=2
soak: after_load iter=2 tcp=2 memfree_kb=92000 memavail_kb=92000 pc_pages=11 pc_dirty=0 pc_hits=3 pc_misses=4 sched_switches=30 sched_wakeups=15
soak: idle iter=2 tcp=2 memfree_kb=95000 memavail_kb=95000 pc_pages=10 pc_dirty=0 pc_hits=3 pc_misses=4 sched_switches=31 sched_wakeups=16
soak: final iter=2 tcp=2 memfree_kb=96000 memavail_kb=96000 pc_pages=10 pc_dirty=0 pc_hits=3 pc_misses=4 sched_switches=32 sched_wakeups=16
soak: PASS iter=2 tcp=2
atto# exit
atto: halting
LOG

cat > "$leak_log" <<'LOG'
atto: booted
atto# 
soak: start load=2 idle=1 report_every=1 min_free_ratio=40
soak: baseline memfree_kb=100000 memavail_kb=100000 pc_pages=10
soak: progress iter=1 tcp=1 memfree_kb=30000 memavail_kb=30000 pc_pages=12 pc_dirty=0 pc_hits=1 pc_misses=2 sched_switches=10 sched_wakeups=5
soak: load done iter=1 tcp=1
soak: after_load iter=1 tcp=1 memfree_kb=30000 memavail_kb=30000 pc_pages=11 pc_dirty=0 pc_hits=3 pc_misses=4 sched_switches=30 sched_wakeups=15
soak: idle iter=1 tcp=1 memfree_kb=30000 memavail_kb=30000 pc_pages=10 pc_dirty=0 pc_hits=3 pc_misses=4 sched_switches=31 sched_wakeups=16
soak: final iter=1 tcp=1 memfree_kb=30000 memavail_kb=30000 pc_pages=10 pc_dirty=0 pc_hits=3 pc_misses=4 sched_switches=32 sched_wakeups=16
soak: PASS iter=1 tcp=1
atto# exit
atto: halting
LOG

cat > "$hang_log" <<'LOG'
atto: booted
atto# 
soak: start load=2 idle=1 report_every=1 min_free_ratio=40
soak: baseline memfree_kb=100000 memavail_kb=100000 pc_pages=10
soak: progress iter=1 tcp=1 memfree_kb=90000 memavail_kb=90000 pc_pages=12 pc_dirty=0 pc_hits=1 pc_misses=2 sched_switches=10 sched_wakeups=5
LOG

make_fake_qemu() {
  _log=$1
  _status=${2:-0}
  cat > "$tmp/qemu-system-x86_64" <<SCRIPT
#!/bin/sh
cat >/dev/null &
catpid=\$!
cat "$_log"
kill \$catpid 2>/dev/null || true
wait \$catpid 2>/dev/null || true
exit $_status
SCRIPT
  chmod +x "$tmp/qemu-system-x86_64"
}

mkdir -p "$tmp/bin"
cp "$(dirname "$0")/soak.sh" "$tmp/soak.sh"
chmod +x "$tmp/soak.sh"

# Pass case.
make_fake_qemu "$pass_log" 0
PATH="$tmp:$PATH" SOAK_LOAD_SECONDS=2 SOAK_IDLE_SECONDS=1 SOAK_REPORT_EVERY=1 \
  SOAK_BOOT_MARGIN=5 "$tmp/soak.sh" /dev/null >"$tmp/out-pass.txt" 2>&1
grep -q "soak: passed" "$tmp/out-pass.txt"

# Leak-growth case must fail.
make_fake_qemu "$leak_log" 0
if PATH="$tmp:$PATH" SOAK_LOAD_SECONDS=2 SOAK_IDLE_SECONDS=1 SOAK_REPORT_EVERY=1 \
  SOAK_BOOT_MARGIN=5 "$tmp/soak.sh" /dev/null >"$tmp/out-leak.txt" 2>&1; then
  echo "soak-selftest: leak case should have failed" >&2
  cat "$tmp/out-leak.txt" >&2
  exit 1
fi
grep -q "leak-growth limit violated" "$tmp/out-leak.txt"

# Hang/timeout case must fail (missing markers).
make_fake_qemu "$hang_log" 0
if PATH="$tmp:$PATH" SOAK_LOAD_SECONDS=2 SOAK_IDLE_SECONDS=1 SOAK_REPORT_EVERY=1 \
  SOAK_BOOT_MARGIN=5 "$tmp/soak.sh" /dev/null >"$tmp/out-hang.txt" 2>&1; then
  echo "soak-selftest: hang case should have failed" >&2
  cat "$tmp/out-hang.txt" >&2
  exit 1
fi
grep -q "missing marker" "$tmp/out-hang.txt"

# Guest FAIL marker case.
cat > "$tmp/fail.log" <<'LOG'
atto: booted
atto# 
soak: start load=2 idle=1 report_every=1 min_free_ratio=40
soak: baseline memfree_kb=100000 memavail_kb=100000 pc_pages=10
soak: FAIL file_io
atto# exit
atto: halting
LOG
make_fake_qemu "$tmp/fail.log" 0
if PATH="$tmp:$PATH" SOAK_LOAD_SECONDS=2 SOAK_IDLE_SECONDS=1 SOAK_REPORT_EVERY=1 \
  SOAK_BOOT_MARGIN=5 "$tmp/soak.sh" /dev/null >"$tmp/out-fail.txt" 2>&1; then
  echo "soak-selftest: fail case should have failed" >&2
  cat "$tmp/out-fail.txt" >&2
  exit 1
fi
grep -q "guest reported failure" "$tmp/out-fail.txt"

echo "soak-selftest: ok"
