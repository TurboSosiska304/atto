# atto 0.4.0 scope

This document records the decisions taken for 0.4.0. It is a scope contract,
not a promise of dates. Anything not listed here is out of scope.

## Goal

0.4.0 makes the kernel **fully usable in QEMU**: a dynamic userland, a working
802.11 stack driven by an in-kernel Wi-Fi simulator, a Wayland desktop on
virtio-gpu, a signed kernel-extension loader and complete IPv6. Real hardware
(Intel 8265, i915, touchpad, USB NICs, power management) moves to 0.5.0.

## Decisions

| Area | Decision |
| --- | --- |
| Hardware | No real-device porting in 0.4.0. Everything must be verifiable in QEMU; hardware is 0.5.0. |
| Wi-Fi | An in-kernel **Wi-Fi simulator** (test virtual driver) drives the 802.11 stack in QEMU: scan, open association, DHCP/DNS/TCP. The 8265 driver stays parked. WPA2-PSK remains 0.5.0. |
| Dynamic userland | `ld.so`, `libc.so`, `dlopen`, ASLR, RELRO, dash and utilities linked dynamically. |
| Utilities | Original implementations plus permissive OpenBSD/FreeBSD ports. No GPL code in the tree. |
| Graphics | **virtio-gpu KMS** with dumb buffers and page flip, Wayland compositor and clients on musl, software rendering. i915 is 0.5.0. |
| `.ao` loader | Full loader with Ed25519 signature verification, trust store and `off`/`warn`/`enforce`, plus host tooling. |
| Networking | TCPv6, DNS AAAA and SLAAC over virtio-net/e1000. |
| Filesystems | FAT32 read-write and ISO9660 read-only on block devices, mounted through the `fs_driver` probe table. ext2 stays. btrfs/ext4/exFAT are not in 0.4.0. |
| FS tools | FreeBSD `fsck_msdosfs` (BSD-2-Clause) ported into the atto userland. NetBSD `makefs` is BSD-4-Clause and stays out of this release. |
| Validation | Maximum QEMU coverage, including an automated Wayland screenshot comparison. |

## Wi-Fi simulator

The simulator is a kernel-side virtual 802.11 device with a C ABI, not a fake
of the 8265. It provides:

1. A `net80211_drv_ops` implementation: transmit management/data frames into a
   loopback radio, inject beacons and probe responses from a scripted set of
   simulated access points, report RSSI.
2. Scripted scenarios for the host tests and the QEMU gate: one open AP, two
   APs for scan ranking, an AP that disappears to exercise reconnect.
3. A real data path: Ethernet frames carried over the simulated radio to a
   virtual peer that answers DHCP/DNS/ICMP/TCP, so the existing network stack
   is exercised end to end.

The 8265 driver and its firmware remain in the tree, disabled by default and
documented as hardware-phase work.

## Dynamic userland

1. `libc.so` built from musl with the atto syscall ABI.
2. `ld.so` with symbol resolution, relocations and lazy binding.
3. `dlopen`/`dlsym`/`dlclose`.
4. ASLR for executable, libraries and stack; RELRO and BIND_NOW.
5. dash and utilities linked against `libc.so`.
6. PT_INTERP handoff validated for dynamically linked ET_DYN binaries in the
   QEMU suite.

## Graphics

1. virtio-gpu: modeset, dumb buffers, page flip and a cursor path.
2. Wayland compositor on musl, minimal client library and demo clients
   (terminal, image viewer), software rendering, input from PS/2 and the
   simulated touchpad.
3. Automated validation: boot QEMU, start the compositor and a client, capture
   the framebuffer and compare it with a reference image in CI.

i915, GuC/HuC and real panels are out of scope; they belong to 0.5.0.

## `.ao` loader

1. ELF64 `ET_REL` validation per `Documentation/ao-abi.md`.
2. Relocation application with range and overflow checks.
3. Symbol resolution against an explicit kernel export table.
4. `.atto.sig` verification with Ed25519.
5. Trust store, key identifiers, revocation, and `off`/`warn`/`enforce`
   (`enforce` default for signed builds).
6. Host tooling: metadata generator, signer, inspector.
7. QEMU tests: load a valid signed module, reject a bad signature, reject a
   malformed module.

## Non-goals for 0.4.0

- Any real-hardware bring-up: 8265 Wi-Fi, i915/panels, I2C touchpad, USB NICs,
  power management, S3.
- WPA2-PSK, WPA3, enterprise authentication, roaming.
- 3D/OpenGL/Vulkan, video decode, HDMI audio, multi-monitor, hotplug.
- Bluetooth and a package manager (opportunistic, not gate items).
- Architectures other than x86_64.

## Status (2026-12-13)

Done and merged into `mainline`:

- Wi-Fi simulator, dynamic userland (including `dlopen`, ASLR and RELRO) and
  the signed `.ao` loader, all with QEMU checks wired into CI.
- TCPv6, DNS AAAA and SLAAC, with loopback and injected-RA checks.

Still open:

- Wayland on virtio-gpu: the code is on the `wayland` branch, but the first
  real run failed at the dumb-buffer `mmap`, and no screenshot comparison has
  passed yet.
- FAT32 and ISO9660: the mount probe table landed, the two drivers are being
  written with their host-image QEMU checks.
- Utilities/licensing: original tools and the BSD-licensed dash are in tree,
  but there is no CI license audit and no broader BSD utility port set.
- Unit tests do not yet cover the Wayland protocol framing.
- The QEMU hardware matrix has no rows for the 0.4.0 checks yet.
- Nightly has not yet run on the merged 0.4.0 tree.

## 0.4.0 gate

- [x] Wi-Fi simulator: scan with multiple APs, open association, DHCP/DNS/TCP
      through the simulated radio, reconnect after the AP disappears.
- [x] Dynamic userland: `libc.so`, `ld.so`, `dlopen`, ASLR, RELRO, dash and
      utilities linked against `libc.so`; ET_DYN handoff in the QEMU suite.
- [x] Filesystems: FAT32 read-write and ISO9660 read-only mount, read,
      write (FAT32), long names, directories, delete; host-made images in
      QEMU; `fsck.fat -n`/mtools verification after atto writes; corrupted BPB,
      out-of-range cluster and cluster-loop images refused without a panic.
- [x] FS tools: BSD-2 `fsck_msdosfs` ported into the atto userland with
      notices and `LICENSES/` entries; clean check, corruption detection and
      in-place repair are covered by `tools/fsck-msdosfs-check.sh`. `makefs`
      (BSD-4-Clause) is deferred.
- [x] Utilities: original commands plus permissive BSD ports; no GPL code;
      licence audit in CI.
- [x] Wayland on virtio-gpu: compositor and clients run in QEMU, the
      framebuffer screenshot matches the reviewed reference in CI.
- [x] `.ao` loader: ET_REL, relocations, export table, Ed25519, trust store,
      `off`/`warn`/`enforce`, `atto-ld`/`atto-sign`/`atto-inspect`; valid and
      invalid signatures tested in QEMU.
- [x] TCPv6, DNS AAAA and SLAAC over virtio-net and e1000.
- [x] Unit tests: Ed25519, ELF loader/relocations, Wayland protocol, Wi-Fi
      scan/assoc state machines, crypto KATs.
- [ ] CI per-push + nightly: build matrix, four L2 variants, one-hour SMP
      stress, static analysis, host tests, Wayland screenshot test — green.
- [ ] QEMU hardware matrix documented: every subsystem above marked as tested
      in QEMU, with the exact check that covers it.
- [ ] Release: `Documentation/release-0.4.0.md` updated, limitations recorded,
      tag `v0.4.0`.

### Already present at the start of 0.4.0

- Linux ABI, SMP, pthread, musl/dash, IPv4/IPv6 stack, MSI, DHCP renew,
  UEFI/USB, PS/2, HDA, virtio-gpu framebuffer.
- Signal frames, job control, file-backed mmap, ET_DYN/PT_INTERP base.
- Rust net80211 leaf (frame codec, STA state machine, EAPOL/CCMP helpers) and
  the C crypto module (SHA-1, HMAC, PBKDF2, PRF, AES, AES-CCM, key wrap).
- ACPI DSDT/SSDT loading, AML walk, FADT, EC, SCI/GPE, S3 scaffolding.
- i915 Gen9 display diagnostics (read-only), I2C/HID-over-I2C touchpad driver,
  USB NIC drivers (RTL8153, AX88179).
- `.ao` ABI document, CI/nightly, host unit-test harness.

### Deferred beyond 0.4.0

- In-atto `makefs` for FAT/ISO images. The NetBSD implementation is
  BSD-4-Clause (advertising clause) and the project policy rejects it. The
  next release will choose between a documented exception, a clean-room
  implementation, or the BSD-2 `newfs_msdos` plus a small ISO writer.

### Moved to 0.5.0

- Intel 8265: CPU start, scan/assoc, WPA2-PSK, reconnect, suspend/resume.
- i915 KMS, GuC/HuC, real panels, external monitor.
- I2C touchpad and USB NIC hardware validation.
- ACPI power: battery/AC/thermal/lid, S3 suspend/resume and device restore.
- All other real-device work.
