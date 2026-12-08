# Framebuffer text console

atto uses the Limine framebuffer for a simple text console. Serial output
remains available and receives the same bytes, so the kernel can be debugged
without a display.

## Boot information

Limine reports the framebuffer address, width, height, pitch, bits per pixel,
memory model, and RGB mask sizes and shifts. `arch/x86_64/boot/limine.c`
copies one usable framebuffer into `struct boot_info`, and `console_init()`
passes it to `fb_init()`.

The Limine request is the common framebuffer request (revision 0), which works
for BIOS boots and UEFI GOP boots. When Limine reports multiple framebuffers,
the boot code selects a sane RGB framebuffer (preferring 32 bpp, then 24 bpp,
then 16 bpp, and preferring the requested 1024x768 mode when present). Entries
with a missing address, unsupported memory model, unsupported bpp, zero
geometry, invalid masks, or an inconsistent pitch are rejected.

Only RGB modes with 16, 24, or 32 bits per pixel are accepted by the console
driver. Indexed modes and missing or inconsistent geometry are rejected; the
kernel then continues with serial output only and prints
`atto: no usable framebuffer` or `atto: framebuffer present but unusable`.

The Limine config requests a 1024x768 mode with `resolution: 1024x768`. The
bootloader may choose another mode (QEMU commonly reports 1280x800), so the
console always uses the geometry that the framebuffer request actually
returns.

## Text console

`drivers/video/fb.c` draws an 8x16 cell grid. The glyph data is a
public-domain 8x8 font (`drivers/video/font8x8.c`) scaled vertically by
duplicating each row. Text is light gray on a dark blue background.

The console supports:

- `\n`, `\r`, `\b`, and `\t`;
- wrapping at the right edge;
- scrolling by moving the framebuffer up one text row and clearing the last
  row;
- a block cursor at the current cell.

Pixel packing uses the RGB masks from Limine rather than assuming a fixed
channel order. A 32-bit mode writes one 32-bit word per pixel, 24-bit modes
write three bytes, and 16-bit modes write one 16-bit word.

`console_putc()` first writes the byte to COM1 and then forwards it to the
framebuffer. Boot messages, kernel diagnostics, and the user-space shell all
take this path. Input still comes from serial, PS/2, and USB HID.

## Testing

`tools/fb-check.sh` boots QEMU, types `pwd` through the PS/2 keyboard using the
QEMU monitor, captures a `screendump` PPM image, and then exits the shell. The
check verifies:

- the serial log contains the framebuffer mode line and a clean halt;
- the serial log does not report a missing/unusable framebuffer;
- the screenshot is a valid P6 PPM;
- the screenshot contains enough bright pixels to prove that text was
  rendered, not just a cleared background.

Run it with:

```sh
./tools/fb-check.sh build/x86_64-debug/atto.iso
./tools/fb-check.sh build/x86_64-debug/atto.iso uefi
```

The second form boots with OVMF (`ATTO_QEMU_OVMF_CODE`/`ATTO_QEMU_OVMF_VARS`
can override firmware paths) and checks the same framebuffer rendering path
over a UEFI GOP handoff.

## Limitations

- Text only: no graphics API, drawing primitives, or framebuffer device node.
- No ANSI escape sequences or colour attributes.
- One fixed font size and no font scaling.
- No cursor blink or damage tracking; scrolling copies the whole framebuffer.
- Serial remains the primary debug channel, especially with `-display none`.

## Licensing

The font is public domain. Its provenance is recorded in
[third-party.md](third-party.md); the framebuffer driver itself is original
atto code.
