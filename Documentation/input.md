# Input devices

atto supports polled PS/2 input behind the i8042 controller:

- the keyboard, which injects decoded ASCII into the console;
- an AUX pointer, used as a basic touchpad stand-in.

USB HID keyboards are handled separately by the xHCI/HID path and inject into
the same console input queue.

## PS/2 keyboard

`drivers/input/ps2.c` initializes the i8042 controller, enables keyboard port 1,
enables scanning, and drains the controller output buffer. The driver is polled
from `console_poll_input()` (the same path used by the USB HID keyboard poll).
It also registers an `irq_alloc()` handler for future routed IRQ use, but the
controller IRQ1 bit is left masked because atto does not yet program a legacy
PIC or IOAPIC route; polling is the active delivery path.

Controller ports:

- `0x60` data port (read scancodes, write keyboard commands)
- `0x64` status/command port

The status register is checked before every read. Bytes with the AUX bit set are
forwarded to `ps2_mouse_handle_byte()` so keyboard and mouse bytes can share the
controller safely. Output-buffer draining is bounded.

Scancodes:

- Set 1 (translated) is the primary supported set and is the QEMU default.
- Minimal set 2 handling is present (0xF0 break prefix and common make codes)
  for untranslated configurations where practical.
- `0xE0` extended sequences are consumed; keypad Enter and keypad `/` are
  mapped, fake-shift prefixes are ignored, and unsupported extended keys are
  dropped cleanly.
- `0xE1` Pause is consumed as a sequence and ignored.

Modifiers and keymap:

- Left/right Shift, left/right Ctrl, left/right Alt, and Caps Lock are tracked.
- US keymap for letters, digits, punctuation, Enter, Backspace, Tab, Space,
  and Escape.
- Ctrl/Alt combinations do not emit console characters (no line discipline).
- Unsupported keys are ignored without breaking decoder state.

Useful boot markers:

- `atto: ps2 kbd ready (translated set1, polling)`
- `atto: ps2 kbd irq vector=... (polling mode)`
- `atto: ps2 kbd first scancode=0x...`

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

## Tests

```sh
./tools/ps2-check.sh build/x86_64-debug/atto.iso
./tools/ps2-kbd-check.sh build/x86_64-debug/atto.iso
./tools/pointer-check.sh build/x86_64-debug/atto.iso
```

`ps2-check.sh` boots QEMU, types `pwd` and `exit` through the QEMU monitor
`sendkey` interface, and requires the shell to print `/` and halt cleanly.

`ps2-kbd-check.sh` boots QEMU with a PS/2 keyboard, waits for the shell prompt,
types `echo ps2ok` through a unix monitor socket `sendkey` command, and requires
the shell to execute it and print `ps2ok` before a clean halt.

`pointer-check.sh` injects mouse movement/button events through the QEMU monitor
and requires decoded mouse events.

## Real-hardware validation (ThinkPad X1)

Real ThinkPad X1 Carbon Gen6 validation is pending user access. The boot log is
the first check: confirm `atto: ps2 kbd ready`, the IRQ vector line, and a first
scancode when a key is pressed.

Still needs real-hardware validation:

- internal keyboard on the X1 (set 1 translated vs. firmware behavior);
- I2C HID touchpad (not covered by the PS/2 AUX mouse driver);
- brightness / function keys and other non-US or vendor-specific keys;
- non-US keyboard layouts.

## Future work

- Route IRQ1/IRQ12 through an IOAPIC/legacy PIC and switch from polling.
- A framebuffer pointer cursor and a `/dev/input`-style event interface.
- USB HID mouse and absolute pointer tablets.
- Real I2C HID touchpads on hardware that exposes them.
