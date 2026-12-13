#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-/tmp/opencode/ao-build-clang}"
BUILD_DIR="$(cd "$BUILD_DIR" && pwd)"
ISO="$BUILD_DIR/atto.iso"
LIMINE_DIR="$ROOT/external/limine"
WORK="/tmp/opencode/ao-check"
mkdir -p "$WORK"

mkcase_iso() {
  local name="$1" policy="$2" autoload="$3" unload="$4"
  local root="$WORK/root-$name"
  rm -rf "$root"
  cp -a "$BUILD_DIR/initramfs-root" "$root"
  printf '%s\n' "$policy" > "$root/ao-sig-policy"
  printf '%s\n' "$autoload" > "$root/ao-autoload"
  if [ -n "$unload" ]; then
    printf '%s\n' "$unload" > "$root/ao-unload"
  else
    rm -f "$root/ao-unload"
  fi
  (cd "$root" && find . -print | LC_ALL=C sort | cpio -o -H newc --owner=0:0 --quiet > "$WORK/$name.cpio")
  cp "$ISO" "$WORK/$name.iso" 2>/dev/null || true
  # rebuild iso with this initramfs
  "$ROOT/tools/mkiso.sh" "$BUILD_DIR" "$ROOT" "$LIMINE_DIR" "$WORK/$name.iso" >/dev/null
  # but mkiso uses $BUILD_DIR/initramfs.cpio; so override by placing our cpio
  # easier: copy our cpio to build dir temporarily
}

run_case() {
  local name="$1" policy="$2" autoload="$3" unload="$4"
  local root="$WORK/root-$name"
  rm -rf "$root"
  cp -a "$BUILD_DIR/initramfs-root" "$root"
  printf '%s\n' "$policy" > "$root/ao-sig-policy"
  printf '%s\n' "$autoload" > "$root/ao-autoload"
  if [ -n "$unload" ]; then
    printf '%s\n' "$unload" > "$root/ao-unload"
  else
    rm -f "$root/ao-unload"
  fi
  (cd "$root" && find . -print | LC_ALL=C sort | cpio -o -H newc --owner=0:0 --quiet > "$BUILD_DIR/initramfs.cpio")
  "$ROOT/tools/mkiso.sh" "$BUILD_DIR" "$ROOT" "$LIMINE_DIR" "$WORK/$name.iso" >/dev/null
  local log="$WORK/$name.log"
  timeout 20 qemu-system-x86_64 -machine q35 -m 256M -serial stdio -display none -no-reboot -cdrom "$WORK/$name.iso" > "$log" 2>&1 || true
  echo "$log"
}

fail() { echo "ao-check: FAIL: $1" >&2; exit 1; }

echo "ao-check: case 1 valid module (enforce)"
log=$(run_case valid enforce "/mod/hello.ao" "hello")
grep -q "ao_hello: init ok" "$log" || fail "missing init marker"
grep -q "ao: loaded hello 1.2.3" "$log" || fail "missing loaded marker"
grep -q "ao: modules: hello 1.2.3 refs=1" "$log" || fail "missing modules marker"
grep -q "ao_hello: exit ok" "$log" || fail "missing exit marker"
grep -q "ao: unloaded hello" "$log" || fail "missing unloaded marker"
grep -q "PANIC:" "$log" && fail "panic in valid case"

echo "ao-check: case 2 bad signature (enforce)"
log=$(run_case badsig enforce "/mod/hello-badsig.ao" "")
grep -q "ao: invalid module signature" "$log" || grep -q "ao: signature payload hash mismatch" "$log" || fail "missing bad-signature refusal"
grep -q "ao_hello: init ok" "$log" && fail "bad sig module should not run"
grep -q "PANIC:" "$log" && fail "panic in badsig case"

echo "ao-check: case 3 bad signature (warn)"
log=$(run_case badsig-warn warn "/mod/hello-badsig.ao" "hello")
# in warn mode, invalid signature is still rejected per ABI table? "Invalid signature | warn | reject -EPERM + log"
# so warn does NOT load invalid signatures.
grep -q "ao: invalid module signature\|ao: signature payload hash mismatch" "$log" || fail "missing warn rejection marker"
grep -q "ao_hello: init ok" "$log" && fail "bad sig should not run in warn"

echo "ao-check: case 4 malformed metadata"
log=$(run_case badmeta enforce "/mod/hello-badmeta.ao" "")
grep -q "ao: invalid .atto.modinfo" "$log" || fail "missing malformed metadata marker"
grep -q "ao_hello: init ok" "$log" && fail "bad meta should not run"
grep -q "PANIC:" "$log" && fail "panic in badmeta case"

echo "ao-check: case 5 unsigned (warn loads)"
# create an unsigned module copy
# We'll use the unsigned file; but it's not in initramfs. Copy it.
cp "$BUILD_DIR/mod/hello.ao.unsigned" "$BUILD_DIR/initramfs-root/mod/hello.unsigned.ao" 2>/dev/null || true
log=$(run_case unsigned warn "/mod/hello.unsigned.ao" "hello")
grep -q "ao: unsigned module loaded (warn)" "$log" || fail "missing unsigned-warn marker"
grep -q "ao_hello: init ok" "$log" || fail "unsigned module should load in warn"
grep -q "PANIC:" "$log" && fail "panic in unsigned warn case"

echo "ao-check: OK"
