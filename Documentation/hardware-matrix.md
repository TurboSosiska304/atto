# Hardware validation matrix

This document records what has actually been observed on real hardware and in
QEMU. It is deliberately conservative: "QEMU" means the check is part of the
automated suite, "X1" means a result was seen in a serial log from the
ThinkPad X1, and "untested" means nobody has looked yet.

Status legend:

| Value | Meaning |
| --- | --- |
| yes | works and is covered by a check |
| partial | works with known limits, described in the notes |
| no | known broken |
| untested | no observation on that platform |
| n/a | component does not exist on that platform |

## Platforms

| Platform | Notes |
| --- | --- |
| QEMU x86_64 | BIOS and UEFI boots, virtio and e1000 NICs, NVMe, USB |
| ThinkPad X1 (Kaby Lake) | UEFI boot from USB, 8 CPUs with SMT, 32 GiB RAM |
| Host tests | `tools/unit-test.sh`, no QEMU |

## Core

| Component | QEMU | X1 | Notes |
| --- | --- | --- | --- |
| Boot to shell (BIOS) | yes | n/a | Limine, serial console |
| Boot to shell (UEFI) | yes | yes | v0.2.0 image, USB stick |
| SMP bring-up | yes | yes | 8/8 CPUs including SMT on the X1 |
| LAPIC timer | yes | yes | X1 reports `rate=15000060Hz count=15000/10ms` |
| Signals (`rt_sigframe`) | yes | untested | `tools/signal-check.sh` |
| Job control | yes | untested | `tools/job-control-check.sh` |
| musl / dash userland | yes | untested | static and dynamic-base tests |
| File-backed mmap, ET_DYN/PT_INTERP | yes | untested | `tools/interp-check.sh`; ET_DYN bias fixed for default-PIE toolchains |
| NVMe | yes | yes | X1: `nvme0n1`, 488386 MiB |
| USB mass storage | yes | yes | X1: 121995264 sectors |
| PS/2 keyboard and mouse | yes | yes | IRQ1/IRQ12 through the IOAPIC |
| Framebuffer | yes | yes | X1: 1920x1080, 32 bpp |
| Audio (HDA) | yes | untested | Minuet playback in QEMU |
| virtio-gpu KMS | yes | n/a | `tools/virtio-gpu-kms-check.sh`; dumb buffers, page flip, cursor |
| Wayland compositor | yes | n/a | `tools/wayland-check.sh`; reviewed screendump, PS/2 key |
| Dynamic userland (libc.so, ld-atto, dlopen) | yes | untested | `tools/dyn-userland-check.sh` |
| ASLR and RELRO | yes | untested | two boots differ; RELRO write faults |
| `.ao` signed modules | yes | untested | `tools/ao-check.sh`; valid, bad sig, bad metadata, warn |
| procfs | yes | untested | `tools/procfs-check.sh` |
| FAT32 read-write | yes | untested | `tools/fat32-check.sh`; fsck.fat and mtools on the host |
| ISO9660 read-only | yes | untested | `tools/iso9660-check.sh`; Joliet and Rock Ridge |
| USB port 15 (X1) | n/a | no | `reset failed` during enumeration |

## Networking

| Component | QEMU | X1 | Notes |
| --- | --- | --- | --- |
| virtio-net IPv4 | yes | n/a | DHCP, DNS, TCP, ICMP |
| e1000 IPv4 | yes | untested | |
| virtio-net IPv6 | yes | n/a | |
| e1000 IPv6 | yes | untested | |
| TCPv6 | yes | untested | loopback over virtio-net and e1000 |
| SLAAC | yes | untested | injected RA harness (slirp does not send RAs) |
| L2 virtio / e1000 | yes | untested | four variants in CI and nightly |
| DHCP renew | yes | untested | `tools/dhcp-renew-check.sh` |
| Wi-Fi simulator | yes | n/a | `tools/wifi-sim-check.sh`; scan, assoc, DHCP/DNS/TCP, reconnect |
| RNDIS USB tethering | yes | no | X1 port 15 fails reset |
| RTL8153 USB NIC | untested | untested | driver code shipped, hardware-unverified |
| AX88179 USB NIC | untested | untested | driver code shipped, hardware-unverified |

## Wi-Fi (Intel 8265)

| Stage | Status | Evidence |
| --- | --- | --- |
| PCI probe, BAR0, MSI | yes | `iwl8265 pci 8080:24fd`, `bar0 mapped`, `msi vector=53` |
| TLV firmware parse | yes | 63 TLVs, api 36, build `0xc8e8e144` |
| INIT image load | yes | `FH_UCODE_LOAD_STATUS=0xffffffff`, secure-boot `verf=completed` |
| Legacy RX ring programming | yes | reference port, `rx armed cfg=0x80501114 wptr=8` |
| Pre-alive init (apm/config/tx/shadow/host-ready) | yes | `prepare_card_hw nic_ready`, `tx init ok` |
| Per-type firmware sections | yes | `fw image type=0x14 sections=13`; CPU1/CPU2 + own separators |
| Ucode error/event log TLV | n/a | image reports `ptr=none`, so no ucode-side log |
| ALIVE response | no | `alive timeout`, `closed=0`, `fh=0x1(tx0)` |
| Scan, association, WPA2 | no | not implemented |
| `wlan0`, DHCP, TCP | no | not implemented |
| Reconnect, suspend/resume | no | not implemented |

Firmware is Intel proprietary and is **not** distributed with atto. The driver
is built only when a local `iwlwifi-8265-36.ucode` is supplied.

## I2C touchpad

| Stage | Status | Notes |
| --- | --- | --- |
| LPSS DesignWare I2C controller | untested | driver present |
| ACPI `_CRS` decode (I2C/MMIO/IRQ/GPIO) | yes | host tests, QEMU walk |
| PNP0C50 + INT344B resolution | untested | needs a real X1 DSDT |
| HID-over-I2C descriptor read | untested | probe wired, hardware-unverified |
| HID report descriptor parser | yes | host unit tests |
| Multitouch, click, two-finger scroll | untested | implemented via polling, hardware-unverified |
| PS/2 fallback | yes | PS/2 remains the working pointer |
| AML device walk on real DSDT | partial | DSDT `first=10 49 ...` is valid AML; SSDT walks stop early |

## Power

| Feature | Status | Notes |
| --- | --- | --- |
| FADT parsing | yes | `atto: acpi fadt ...` |
| Power-device diagnostics | yes | `atto: power dev ...` |
| ACPI EC driver | untested | code present, QEMU has no PNP0C09 |
| SCI/GPE dispatch | yes | ACPI mode enabled, handler installed in QEMU |
| Battery, AC, thermal, lid | no | raw EC bytes logged, not interpreted |
| S3 suspend/resume | no | entry is refused on purpose (`\_S3` needs AML) |

## Rust net80211 leaf

| Item | Status | Notes |
| --- | --- | --- |
| Crate builds for `x86_64-unknown-none` | yes | `cargo +1.98.1`, no third-party crates |
| Frame parse/build, IE, beacon, scan SM | yes | 15 host tests |
| STA/EAPOL/WPA2/CCMP ABI | yes | 25 host tests, crypto delegated to C callbacks |
| Links into `atto.elf` (`ATTO_RUST_NET80211=ON`) | yes | `nm` shows `net80211_*` symbols |
| Drives a real radio | no | no MAC/driver integration yet |

## How to reproduce

The automated part of this matrix is the CI suite:

```sh
cmake --preset x86_64-debug
cmake --build --preset x86_64-debug -j
./tools/smoke.sh build/x86_64-debug/atto.iso
```

Individual rows map to `tools/*-check.sh`. Real-hardware rows require a serial
log from the machine; when a row says "yes" for the X1, the corresponding log
line is quoted in the notes.
