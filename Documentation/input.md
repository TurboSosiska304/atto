# Input devices

atto supports PS/2 input behind the i8042 controller:

- the keyboard, which injects decoded ASCII into the console;
- an AUX pointer, used as a basic touchpad stand-in.

USB HID keyboards are handled separately by the xHCI/HID path and inject into
the same console input queue.

## PS/2 keyboard

`drivers/input/ps2.c` initializes the i8042 controller, enables keyboard port 1,
enables scanning, and drains the controller output buffer. When the IOAPIC is
available, `ps2_enable_irqs()` routes ISA IRQ1 (keyboard) and ISA IRQ12 (AUX)
through the IOAPIC to LAPIC vectors allocated with `irq_alloc()`. The
controller IRQ1/IRQ12 config bits are enabled only after routing succeeds.

If IOAPIC routing is unavailable or IRQ1 routing fails, the driver keeps both
controller IRQ bits masked and stays in polling mode. `console_poll_input()`
calls `ps2_poll()`, which drains the 8042 output buffer only while IRQ mode is
inactive, so interrupt-delivered bytes are not double-consumed.

Controller ports:

- `0x60` data port (read scancodes, write keyboard commands)
- `0x64` status/command port

The status register is checked before every read. Bytes with the AUX bit set are
forwarded to `ps2_mouse_handle_byte()` so keyboard and mouse bytes can share the
controller safely. Output-buffer draining is bounded and non-blocking.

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

## ISA IRQ routing

`arch/x86_64/kernel/ioapic.c` maps IOAPIC MMIO from ACPI MADT entries and
routes legacy ISA IRQs. `ioapic_route_isa_irq()` resolves MADT interrupt source
overrides (ISA bus source -> GSI, polarity/trigger flags), allocates a vector
from the shared device IRQ range (`IRQ_BASE_VECTOR..+15`), programs the IOAPIC
redirection entry, and unmasks it.

Redirection entry programming uses:

- fixed delivery mode;
- physical destination (current BSP LAPIC ID);
- edge trigger, active-high polarity by default for ISA IRQs;
- MADT ISO polarity/trigger overrides when present;
- mask bit cleared after the low/high redirection words are written.

The common IRQ dispatcher sends the LAPIC EOI after the registered handler
returns, which is the EOI path for both MSI and IOAPIC-routed interrupts.

Useful boot markers:

- `atto: ioapic id=... addr=... gsi=...-...`
- `atto: ioapic isa irq1 -> gsi=... vec=... edge|level high|low`
- `atto: ioapic isa irq12 -> gsi=... vec=... edge|level high|low`
- `atto: ps2 irq mode active irq1=... irq12=...`
- `atto: ps2 irq1 first count=1`
- `atto: ps2 irq12 first count=1`
- `atto: ps2 kbd first scancode=0x...`

## PS/2 AUX pointer

`drivers/input/ps2_mouse.c` enables the AUX port, resets the device, selects
the default 3-byte packet format, and enables streaming. AUX bytes are drained
from the shared 8042 output buffer by the PS/2 IRQ handler in IRQ mode, or by
`ps2_poll()` in polling fallback mode. `ps2_mouse_handle_byte()` checks the sync
bit, reconstructs signed `dx`/`dy` values from the sign bits, and decodes the
three buttons.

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

The driver is a relative PS/2 mouse, not an absolute multitouch touchpad: there
is no gesture, pressure, or absolute-coordinate support yet.

## Tests

```sh
./tools/ps2-irq-check.sh build/x86_64-debug/atto.iso
./tools/ps2-check.sh build/x86_64-debug/atto.iso
./tools/ps2-kbd-check.sh build/x86_64-debug/atto.iso
./tools/pointer-check.sh build/x86_64-debug/atto.iso
```

`ps2-irq-check.sh` boots QEMU, verifies IOAPIC ISA IRQ1/IRQ12 routing markers,
drives keyboard input with HMP `sendkey` and mouse input with `mouse_move`/
`mouse_button` over a unix monitor socket, and requires the first IRQ1/IRQ12
interrupt markers, shell execution, and a clean halt.

`ps2-check.sh` boots QEMU, types `pwd` and `exit` through the QEMU monitor
`sendkey` interface, and requires the shell to print `/` and halt cleanly.

`ps2-kbd-check.sh` boots QEMU with a PS/2 keyboard, waits for the shell prompt,
types `echo ps2ok` through a unix monitor socket `sendkey` command, and requires
the shell to execute it and print `ps2ok` before a clean halt.

`pointer-check.sh` injects mouse movement/button events through the QEMU monitor
and requires decoded mouse events.

## Real-hardware validation (ThinkPad X1)

Real ThinkPad X1 Carbon Gen 6 validation is pending user access. The boot log is
the first check: confirm IOAPIC routing markers for ISA IRQ1/IRQ12, the
`ps2 irq mode active` line, and first IRQ/scancode/mouse markers when input is
used. If routing is unavailable, the driver must report fallback to polling and
the IRQ check must fail rather than passing as interrupt-driven.

Still needs real-hardware validation:

- internal keyboard on the X1 (set 1 translated vs. firmware behavior);
- internal TrackPoint / touchpad exposed as PS/2 AUX on this model;
- I2C HID touchpad paths on machines that do not expose AUX over i8042;
- brightness / function keys and other non-US or vendor-specific keys;
- non-US keyboard layouts.

## Future work

- A framebuffer pointer cursor and a `/dev/input`-style event interface.
- USB HID mouse and absolute pointer tablets.
- Real I2C HID touchpads on hardware that exposes them.
