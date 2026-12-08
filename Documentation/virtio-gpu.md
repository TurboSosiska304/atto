# virtio-gpu

`drivers/video/virtio_gpu.c` implements a small virtio-gpu PCI driver for
modern virtio devices. It brings up one 2D scanout and a hardware cursor.

## Device and queues

- PCI vendor/device: `0x1af4:0x1050` (modern virtio-gpu). Transitional
  `0x1af4:0x1010` is matched but requires modern PCI capabilities.
- Virtio PCI capabilities are parsed from PCI capability list (`common`,
  `notify`; ISR/device config not required).
- Features negotiated: `VIRTIO_F_VERSION_1` only. No virgl/3D, no EDID.
- Two split virtqueues are used:
  - `controlq` (0): modeset and resource commands.
  - `cursorq` (1): cursor update/move commands.

## Modeset

During `virtio_gpu_init()` (after PCI enumeration):

1. Reset device, acknowledge/driver, negotiate features, setup queues.
2. `GET_DISPLAY_INFO` reads scanout modes. If no enabled mode is reported,
   the driver falls back to `1024x768`.
3. Create a 2D scanout resource (`RESOURCE_CREATE_2D`, format
   `B8G8R8X8_UNORM`, resource id 1).
4. Allocate physically contiguous DMA backing pages and attach them with
   `RESOURCE_ATTACH_BACKING`.
5. Bind resource 1 to scanout 0 with `SET_SCANOUT`.
6. Draw a test pattern (8 color bars over a checkerboard with an orange
   marker block), then `TRANSFER_TO_HOST_2D` and `RESOURCE_FLUSH`.

The scanout backing store is kept as DMA memory (`dma_alloc`/physically
contiguous pages) so the device can read it directly.

## Hardware cursor

- Cursor resource id 2, format `B8G8R8A8_UNORM`, 64x64.
- The driver draws a white arrow with black outline into the cursor backing.
- `UPDATE_CURSOR` uploads the cursor image and position; `MOVE_CURSOR` moves
  it to `(100,100)`.
- Cursor commands use `cursorq` only. Cursor setup failures are logged but do
  not tear down the active scanout.

## Console integration

The existing Limine framebuffer console (`drivers/video/fb.c`) is not
replaced. If a Limine framebuffer is already active, virtio-gpu only brings
up its own scanout/pattern. If no boot framebuffer is available, the kernel
still reaches the shell over serial and virtio-gpu keeps the test pattern on
its scanout (the serial console is not rebound to the GPU scanout, to avoid
clearing the pattern).

## QEMU check

`tools/virtio-gpu-check.sh <atto.iso>` boots:

```sh
qemu-system-x86_64 -M q35 -accel tcg -cpu max -m 2G -cdrom <iso> -boot d \
  -vga none -device virtio-gpu-pci -serial file:<log> -monitor stdio \
  -display none -no-reboot
```

It requires serial markers for display info, modeset, flush, cursor update,
cursor move, and shell prompt, then takes a QMP/HMP `screendump` and verifies
color-bar and marker pixels with Python.

Cursor verification: the driver logs device-accepted `RESP_OK_NODATA` for
`UPDATE_CURSOR` and `MOVE_CURSOR` (`cursor update ok`, `cursor move ok`). The
script also checks whether the headless screendump contains cursor pixels at
the moved position; some QEMU/headless configurations do not composite the
hardware cursor into screendumps, so the script reports cursor pixel detection
as informational and treats the device response markers as the authoritative
verification.

## Limitations

- 2D only; no virgl/3D, no GLES, no multi-context.
- One scanout, one displayed resource.
- No EDID feature negotiation.
- No dynamic resolution change after boot.
- No cursor hotplug/mouse integration; cursor is a fixed-position test image.
- Legacy virtio-gpu without modern PCI capabilities is not supported.
- Hardware cursor may not appear in headless QEMU screendumps depending on
  QEMU/display backend; device ACK markers are used for verification.
