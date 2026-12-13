# Wayland (0.4.0, QEMU virtio-gpu)

This document describes the minimal Wayland track delivered for the 0.4.0 QEMU
gate. It is intentionally small and deterministic; it is not a full desktop
stack.

## Components

- `user/wayland/compositor.c` (`/bin/wl_compositor`, musl) — compositor.
- `user/wayland/wl_client.h` + `user/wayland/wl_term.c` (`/bin/wl_term`, musl)
  — terminal client (fixed 8x8 bitmap font, echoes typed keys).
- `user/wayland/wl_view.c` (`/bin/wl_view`, musl) — image viewer (PPM).
- `user/wayland/font8x8.h` — in-tree 8x8 bitmap font (no external font files).
- `user/wayland/wl_proto.h` — wire constants/helpers.

## Transport

Clients connect to the compositor over **TCP loopback** `127.0.0.1:5000`
(`AF_INET`/`SOCK_STREAM`). atto does not implement `AF_UNIX` yet, so the usual
Wayland Unix-socket transport is not used. The wire framing follows Wayland's
message layout (object id, `size<<16|opcode`, little-endian payload).

## Wire subset (supported)

Interfaces/globals advertised by the compositor: `wl_compositor` (v4),
`wl_shm` (v1), `wl_seat` (v7, keyboard capability), `wl_output` (v2),
`xdg_wm_base` (v2).

Requests handled (minimal): `wl_display.get_registry/sync`,
`wl_registry.bind`, `wl_compositor.create_surface`, `wl_shm.create_pool`
(deviation, see below), `wl_shm_pool.create_buffer`, `wl_surface.attach/damage/
commit/destroy`, `wl_seat.get_keyboard/get_pointer` (pointer no-op),
`xdg_wm_base.get_xdg_surface/pong`, `xdg_surface.get_toplevel/ack_configure`,
`xdg_toplevel.set_title` (no-op).

Events emitted: `wl_registry.global`, `wl_callback.done`,
`wl_display.delete_id`, `wl_seat.capabilities/name`, `wl_output.geometry/mode/
done`, `wl_keyboard.keymap/enter/leave/modifiers/key` (key events),
`xdg_surface.configure`, `xdg_toplevel.configure`, `wl_buffer.release`.

## Deviations / not implemented

- **No `AF_UNIX` / no fd passing.** `wl_shm.create_pool` takes a path string
  (ramfs file) instead of an fd. The compositor reads pixel data from that file
  on commit. This is a documented deviation from real Wayland shm.
- Single-seat, single-output, no pointer motion/buttons, no touch.
- No wl_subsurface, wl_region, wl_data_device, DMA-BUF, or input-method.
- No multi-output, no hotplug, no frame callbacks beyond basic flow.
- Keyboard "key" codes are ASCII values forwarded by the compositor/clients
  (documented deviation from evdev keycodes); sufficient for the deterministic
  demo.
- Fixed surface placement (staggered); no window management.
- Software composition only; no GPU rendering/GL.

## Rendering / presentation

The compositor composes client shm buffers into a CPU-side XRGB8888 buffer and
presents it via `/dev/dri/card0` (virtio-gpu KMS dumb buffer, SET_SCANOUT,
PAGE_FLIP). The kernel virtio-gpu driver provides dumb-buffer allocation/mmap
and page flip (Stage 1).

## Input path

QEMU monitor `sendkey` -> PS/2 keyboard -> kernel console -> foreground
userland stdin. The terminal demo reads stdin and echoes typed keys into its
shm buffer (and prints `wl_term: key <c>`). The compositor also forwards stdin
keys as `wl_keyboard.key` events to the focused client.

## Running

```sh
wl_compositor &
wl_view /share/sample.ppm &
wl_term
# type keys; screenshot via QEMU monitor
```

## Checks / fixtures

- `tools/wayland-check.sh <image.iso>` boots QEMU with virtio-gpu, starts the
  compositor and both clients, injects a PS/2 key (`a`), captures an HMP
  screendump, and compares deterministic regions against
  `tests/fixtures/wayland.ppm` (tolerance for minor rounding).
- `tools/wayland-refresh.sh <image.iso>` regenerates the fixture. **Review the
  image before committing.**
- Both scripts fail fast with a clear message when QEMU lacks virtio-gpu.

## Limitations

- Requires a QEMU build with the virtio-gpu device/module.
- Not a real Wayland compositor; protocol is a minimal, documented subset with
  the fd-passing deviation noted above.
- No libwayland/libdrm build dependency (in-tree protocol and ioctls).
