# Input devices

atto supports two polled PS/2 devices behind the i8042 controller:

- the keyboard, which injects decoded ASCII into the console;
- an AUX pointer, used as a basic touchpad stand-in.

## PS/2 AUX pointer

`drivers/input/ps2_mouse.c` enables the AUX port, resets the device, selects
the default 3-byte packet format, and enables streaming. `ps2_poll()` forwards
AUX bytes to `ps2_mouse_handle_byte()`, which checks the sync bit, reconstructs
signed `dx`/`dy` values from the sign bits, and decodes the three buttons.

Decoded events are stored in a 32-entry ring. Consumers call
`ps2_mouse_poll_event()`:

```c
struct ps2_mouse_event event;

while (ps2_mouse_poll_event(&event)) {
  /* event.dx, event.dy, event.buttons, left/right/middle */
}
```

The first few nonzero packets are also logged on the serial console,
rate-limited so a moving pointer cannot flood the log.

The driver is polled and does not install IRQ 12. It is a relative PS/2 mouse,
not an absolute multitouch touchpad: there is no gesture, pressure, or
absolute-coordinate support yet.

## Test

```sh
./tools/pointer-check.sh build/x86_64-debug/atto.iso
```

The check boots QEMU with the monitor on stdio, injects `mouse_move` and
`mouse_button` events, and requires the `atto: ps2 mouse ready` marker plus at
least one movement or button event. A missing device or unresponsive AUX port
is a failure, not a skipped test.

## Future work

- IRQ-driven input instead of polling.
- A framebuffer pointer cursor and a `/dev/input`-style event interface.
- USB HID mouse and absolute pointer tablets.
- Real I2C HID touchpads on hardware that exposes them.
