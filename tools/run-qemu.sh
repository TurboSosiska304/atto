#!/bin/sh
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.

set -eu

if [ "$#" -lt 1 ] || [ "$#" -gt 3 ]; then
  echo "usage: $0 <boot-image> [timeout-seconds] [log-file]" >&2
  exit 2
fi

image=$1
timeout_seconds=${2:-10}
log=${3:-}
smp=${ATTO_QEMU_SMP:-1}
firmware=${ATTO_QEMU_FIRMWARE:-bios}
boot_mode=${ATTO_QEMU_BOOT:-cdrom}
display=${ATTO_QEMU_DISPLAY:-none}
monitor=${ATTO_QEMU_MONITOR:-none}

if ! command -v qemu-system-x86_64 >/dev/null 2>&1; then
  echo "run-qemu: qemu-system-x86_64 not found" >&2
  exit 1
fi

if [ -n "$log" ]; then
  exec >"$log" 2>&1
fi

tmp_vars=""

cleanup() {
  if [ -n "$tmp_vars" ] && [ -f "$tmp_vars" ]; then
    rm -f "$tmp_vars"
  fi
}

trap cleanup EXIT HUP INT TERM

cpu_model=${ATTO_QEMU_CPU:-max}

set -- timeout "$timeout_seconds" qemu-system-x86_64 \
  -M q35 \
  -accel tcg \
  -cpu "$cpu_model" \
  -smp "$smp" \
  -m 2G

case "$firmware" in
bios)
  ;;
uefi)
  ovmf_code=${ATTO_QEMU_OVMF_CODE:-}
  ovmf_vars=${ATTO_QEMU_OVMF_VARS:-}
  if [ -z "$ovmf_code" ]; then
    for candidate in \
      /usr/share/OVMF/x64/OVMF_CODE.4m.fd \
      /usr/share/OVMF/OVMF_CODE_4M.fd \
      /usr/share/edk2/x64/OVMF_CODE.4m.fd \
      /usr/share/edk2/ovmf/OVMF_CODE.fd \
      /usr/share/OVMF/OVMF_CODE.fd; do
      if [ -f "$candidate" ]; then
        ovmf_code=$candidate
        break
      fi
    done
  fi
  if [ -z "$ovmf_vars" ]; then
    for candidate in \
      /usr/share/OVMF/x64/OVMF_VARS.4m.fd \
      /usr/share/OVMF/OVMF_VARS_4M.fd \
      /usr/share/edk2/x64/OVMF_VARS.4m.fd \
      /usr/share/edk2/ovmf/OVMF_VARS.fd \
      /usr/share/OVMF/OVMF_VARS.fd; do
      if [ -f "$candidate" ]; then
        ovmf_vars=$candidate
        break
      fi
    done
  fi
  if [ -z "$ovmf_code" ] || [ ! -f "$ovmf_code" ]; then
    echo "run-qemu: OVMF CODE firmware not found" >&2
    exit 1
  fi
  if [ -z "$ovmf_vars" ] || [ ! -f "$ovmf_vars" ]; then
    echo "run-qemu: OVMF VARS firmware not found" >&2
    exit 1
  fi
  tmp_vars=$(mktemp "${TMPDIR:-/tmp}/atto-ovmf-vars.XXXXXX.fd")
  cp "$ovmf_vars" "$tmp_vars"
  set -- "$@" \
    -drive "if=pflash,format=raw,readonly=on,file=$ovmf_code" \
    -drive "if=pflash,format=raw,file=$tmp_vars"
  ;;
*)
  echo "run-qemu: unknown firmware: $firmware" >&2
  exit 2
  ;;
esac

case "$boot_mode" in
cdrom)
  set -- "$@" -cdrom "$image" -boot d
  ;;
usb)
  set -- "$@" \
    -drive "if=none,id=usbstick,format=raw,file=$image" \
    -device qemu-xhci,id=xhci \
    -device usb-storage,drive=usbstick,bus=xhci.0
  ;;
*)
  echo "run-qemu: unknown boot mode: $boot_mode" >&2
  exit 2
  ;;
esac

case "$monitor" in
none)
  set -- "$@" -monitor none
  ;;
stdio)
  set -- "$@" -monitor stdio
  ;;
*)
  set -- "$@" -monitor "$monitor"
  ;;
esac

net=${ATTO_QEMU_NET:-none}
case "$net" in
none)
  ;;
user)
  set -- "$@" -netdev user,id=net0 -device virtio-net-pci,netdev=net0
  ;;
*)
  echo "run-qemu: unknown net: $net" >&2
  exit 2
  ;;
esac

set -- "$@" \
  -serial stdio \
  -display "$display" \
  -no-reboot

exec "$@"
