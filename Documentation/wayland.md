# Wayland (0.5.0, QEMU virtio-gpu)

This document describes the minimal Wayland window manager delivered for the
0.5.0 QEMU gate. It is intentionally small and deterministic; it is not a full
desktop stack.

## Components

- `user/wayland/compositor.c` (`/bin/wl_compositor`, musl) — compositor / WM.
- `user/wayland/wl_client.h` + `user/wayland/wl_term.c` (`/bin/wl_term`, musl)
  — terminal client (fixed 8x8 bitmap font, echoes wl_keyboard keys).
- `user/wayland/wl_view.c` (`/bin/wl_view`, musl) — image viewer (PPM).
- `user/wayland/font8x8.h` — in-tree 8x8 bitmap font (no external font files).
- `user/wayland/wl_proto.h` — wire constants/helpers.

## Transport

Clients connect to the compositor over **UDP loopback** `127.0.0.1:5000`
(`AF_INET`/`SOCK_DGRAM`). atto does not implement `AF_UNIX` yet, so the usual
Wayland Unix-socket transport is not used. The wire framing follows Wayland's
message layout (object id, `size<<16|opcode`, little-endian payload). One
datagram carries one or more Wayland messages.

## Window manager model

- Single-user, single-output, single-seat.
- Several toplevels may be mapped at once. Each toplevel gets a deterministic
  fixed slot on first map (two columns, two rows): (40,40), (360,40), (40,280),
  (360,280), slot size 300x200 pixels.
- The focused window is drawn with a green border and title bar; others use a
  muted border. Initial focus prefers `wl_term` when it maps (deterministic demo
  policy); otherwise the first mapped surface is focused.
- `wl_compositor demo` starts the compositor in the foreground and spawns
  `wl_view /share/sample.ppm` and `wl_term` as demo clients.

## Focus and input

- Keyboard focus is a single focused toplevel. `Tab` cycles focus to the next
  mapped toplevel and the compositor prints `wl: focus <name>`.
- The compositor reads stdin (foreground console) and forwards printable/control
  bytes to the focused client as `wl_keyboard.key` press+release events (ASCII
  key value; documented deviation from evdev keycodes). Keys are routed only to
  the focused client.
- `Ctrl-W` (`0x17`) sends `xdg_toplevel.close` to the focused toplevel and
  prints `wl: close <name>`.
- `wl_term` renders keys received via `wl_keyboard` (it no longer reads stdin
  directly).

## Pointer

- PS/2 mouse events are exposed by the kernel as `/dev/input/mouse0`
  (`struct ps2_mouse_event` records, non-blocking read).
- The compositor polls `/dev/input/mouse0`, moves a software cursor, and sends
  `wl_pointer.enter/leave/motion/button` to clients that requested a pointer.
- Left button press performs click-to-focus and starts a drag; motion while
  pressed moves the focused window (drag-to-move). Pointer coordinates are
  surface-local in `wl_pointer` events.
- No pointer acceleration, no scroll wheel, no cursor theme protocol.

## Protocol subset (supported)

Interfaces/globals advertised by the compositor: `wl_compositor` (v4),
`wl_shm` (v1), `wl_seat` (v7, keyboard and pointer capabilities),
`wl_output` (v2), `xdg_wm_base` (v2).

Requests handled (minimal): `wl_display.get_registry/sync`,
`wl_registry.bind`, `wl_compositor.create_surface`, `wl_shm.create_pool`
(deviation, see below), `wl_shm_pool.create_buffer/destroy`,
`wl_surface.attach/damage/commit/destroy`,
`wl_seat.get_keyboard/get_pointer`, `wl_pointer.set_cursor` (no-op),
`xdg_wm_base.get_xdg_surface/pong`, `xdg_surface.get_toplevel/ack_configure`,
`xdg_toplevel.set_title/set_app_id` (no-op), `xdg_toplevel.destroy`.

Events emitted: `wl_registry.global`, `wl_callback.done`,
`wl_display.delete_id`, `wl_seat.capabilities/name`, `wl_output.geometry/mode/
done`, `wl_keyboard.keymap/enter/leave/key`,
`wl_pointer.enter/leave/motion/button`,
`xdg_surface.configure`, `xdg_toplevel.configure/close`,
`wl_buffer.release`.

## Deviations / not implemented

- **No `AF_UNIX` / no fd passing.** `wl_shm.create_pool` takes a path string
  (ramfs file) instead of an fd. The compositor reads pixel data from that file
  on commit. This is a documented deviation from real Wayland shm.
- UDP loopback transport, not a Unix socket.
- Single-seat, single-output, no touch, no scroll wheel.
- No wl_subsurface, wl_region, wl_data_device, DMA-BUF, or input-method.
- No multi-output, no hotplug, no frame callbacks beyond basic flow.
- Keyboard "key" codes are ASCII values (documented deviation from evdev
  keycodes); sufficient for the deterministic demo.
- Pointer has no acceleration and no cursor image protocol.
- Resize policy is fixed-slot: compositor sends slot-sized `xdg_toplevel`
  configure; clients may ignore it and keep a fixed buffer. Compositor clips
  to the slot.
- Close is compositor-initiated via Ctrl-W (`xdg_toplevel.close`); clients do
  not implement a close button.
- Software composition only; no GPU rendering/GL.

## Rendering / presentation

The compositor composes client shm buffers into a CPU-side XRGB8888 buffer and
presents it via `/dev/dri/card0` (virtio-gpu KMS dumb buffer, SET_SCANOUT,
PAGE_FLIP). The kernel virtio-gpu driver provides dumb-buffer allocation/mmap
and page flip.

## Checks / fixtures

- `tools/wayland-check.sh <image.iso>` boots QEMU with virtio-gpu, starts
  `wl_compositor demo`, waits for both clients, switches focus with Tab,
  switches back, injects `a`, captures an HMP screendump, and compares
  deterministic regions against `tests/fixtures/wayland.ppm` (tolerance for
  minor rounding).
- `tools/wayland-pointer-check.sh <image.iso>` injects PS/2 mouse events via
  the QEMU monitor: it clicks `wl_view` (click-to-focus), drags it, releases,
  then sends `Ctrl-W` and requires the `wl: pointer click`, `wl: drag` and
  `wl: close` markers.
- `tools/wayland-refresh.sh <image.iso>` regenerates the fixture. **Review the
  image before committing.**
- All scripts fail fast with a clear message when QEMU lacks virtio-gpu.

The reviewed fixture (`tests/fixtures/wayland.ppm`, 1280x800) is a real QEMU
virtio-gpu screendump captured after the `wl: compositor ready`,
`wl_view: ready`, `wl_term: ready`, `wl: focus wl_view`, `wl: focus wl_term`,
and `wl_term: key a` serial markers. It contains the dark compositor
background, the "atto wayland wm" banner/status line, the `wl_view` window with
its red/green/blue/white image bars in the left slot, and the focused `wl_term`
window with its green border and "atto term" / "atto$ a" text in the right
slot. The deterministic check compares the banner and both window slot regions,
and separately fails if either slot has no visible client pixels.

## Fork and the GPU mapping

The compositor maps the virtio-gpu dumb buffer, then forks the demo clients.
Fork must not turn shared device mappings into copy-on-write private pages:
the device keeps reading the original physical pages, so the parent's later
draws would never reach the scanout and the screen would freeze on the frame
from before the first client was spawned. GPU pages carry `PAGING_SHARED`; the
address-space copy keeps them writable and shared instead of marking them COW.
`tools/wayland-check.sh` fails if either client slot is blank, so this
regression is covered end to end.

## Limitations

- Requires a QEMU build with the virtio-gpu device/module.
- Not a real Wayland compositor; protocol is a minimal, documented subset with
  the fd-passing and transport deviations noted above.
- No libwayland/libdrm build dependency (in-tree protocol and ioctls).
- Pointer support depends on PS/2 mouse device availability in QEMU/guest.
