# atto 0.4.0 scope

This document records the decisions taken for 0.4.0. It is a scope contract,
not a promise of dates. Anything not listed here is out of scope.

## Goal

0.4.0 turns the 0.3.0 groundwork into a usable system:

- a dynamic userland with a real shared libc and a loader,
- a working Wi-Fi data path on the X1 (scan and open networks),
- a signed kernel-extension loader,
- the first graphical stack.

## Decisions

| Area | Decision |
| --- | --- |
| Wi-Fi | Scan, association and DHCP/DNS/TCP on **open networks** only. WPA2-PSK (4-way handshake, CCMP) moves to 0.5.0. |
| Dynamic userland | `ld.so`, `libc.so`, dash and the utilities linked dynamically. `dlopen`, ASLR and RELRO are part of 0.4.0, not deferred. |
| Coreutils | Original utilities plus permissively licensed OpenBSD/FreeBSD code. No GPL code in the tree, no GNU coreutils package. |
| Graphics | Wayland path first: our compositor plus a minimal client, built on musl. No X11. |
| `.ao` loader | Full loader with Ed25519 signature verification, trust store and `off`/`warn`/`enforce` modes. |

## Wi-Fi (open networks)

Dependencies already landed in 0.3.0: reference iwm port, firmware loading,
SRAM verification, secure-boot diagnostics, the Rust 802.11 leaf (frame codec,
STA state machine, EAPOL/CCMP helpers) and the C crypto module.

Still to do:

1. Make the 8265 CPU start: the image is verified present in SRAM, but the
   secure-boot CPU status stays `0x0` and the CPU never runs. This is the
   single blocker for everything above the driver.
2. `post_alive` (paging, error/event tables, calibration results).
3. REGULAR image load after stop/start.
4. Command queue and host commands.
5. Scan: probe request transmission, dwell, result list with RSSI.
6. Open auth and association.
7. Data TX/RX for Ethernet frames, `wlan0` registration, DHCP/DNS/TCP.
8. Reconnect after link loss.

WPA2 is explicitly out of 0.4.0. The supplicant, EAPOL and CCMP code already
in the tree stays as tested groundwork for 0.5.0.

## Dynamic userland

1. Real `libc.so` (musl built as a shared object with our syscall ABI).
2. `ld.so` with symbol resolution, relocation processing, lazy binding.
3. `dlopen`/`dlsym`/`dlclose` for leaf modules.
4. ASLR for the executable, shared libraries and stack.
5. RELRO, GNU_RELRO and BIND_NOW semantics.
6. dash and the utilities built dynamically against `libc.so`.
7. Interpreter path and `PT_INTERP` handoff validated for ET_DYN executables
   on the X1 and in the QEMU suite.

## Utilities

Original implementations plus permissive ports (OpenBSD/FreeBSD) for the
commands needed by an interactive system: file operations, text processing,
process and network tools. Every ported directory follows
`Documentation/third-party.md` with notices and `README.atto`.

## Graphics

Decisions: i915 KMS with dumb buffers, software rendering in the compositor,
virtio-gpu as the automated test path, hardware cursor plane, and GuC/HuC
firmware support.

1. i915 driver for the X1 (Gen9): display detection, modeset, dumb buffer
   creation and page flip. The UEFI framebuffer remains the fallback when the
   driver does not bind.
2. Hardware cursor plane on i915; the compositor draws everything else on the
   CPU and hands finished buffers to KMS.
3. virtio-gpu: modeset, dumb buffers and page flip, so the Wayland stack is
   exercised automatically in QEMU.
4. GuC/HuC firmware loading and verification as an in-scope item with a
   **local, non-redistributable firmware file** (same policy as the Wi-Fi
   firmware). The driver must run without them as well: no GuC/HuC means the
   non-GuC submission path, and the firmware is never embedded in release
   images.
5. Wayland compositor on musl, a minimal client library and demo clients
   (terminal, image viewer), input routing from PS/2 and the I2C touchpad,
   fonts sufficient for a terminal window.
6. Explicitly out of scope: 3D/OpenGL/Vulkan, video decode, HDMI audio,
   multi-monitor, display hotplug, PSR/DC states and non-Intel GPUs.

X11 is not implemented.

## `.ao` loader

1. ELF64 `ET_REL` validation per `Documentation/ao-abi.md`.
2. Relocation application with range and overflow checks.
3. Symbol resolution against an explicit kernel export table.
4. `.atto.sig` verification with Ed25519.
5. Trust store, key identifiers, revocation and the `off`/`warn`/`enforce`
   policy with `enforce` as the default for signed builds.
6. Host tooling: metadata generator, signer, inspector.

## Non-goals for 0.4.0

- WPA2-PSK, WPA3, roaming and enterprise authentication.
- PCIe/USB GPU drivers and 3D acceleration.
- GNU coreutils, GPL or LGPL code in the kernel tree.
- Suspend/resume completion: S3 stays refused until `\_S3` can be evaluated and
  the restore hooks exist.
- Architecture ports other than x86_64.

## Validation

- Per-push CI and nightly stay green.
- Host tests for every parser, state machine and crypto primitive.
- X1 runs for: Wi-Fi open-network DHCP/TCP, dynamic userland, `.ao` load with a
  valid and an invalid signature, and the Wayland compositor.
- Results recorded in `Documentation/hardware-matrix.md`.
