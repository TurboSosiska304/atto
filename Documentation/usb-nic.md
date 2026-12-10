# USB NICs (RTL8153 / AX88179)

atto includes minimal USB Ethernet drivers for:

- Realtek RTL8153 (`0bda:8153`) - "ure" bring-up derived from OpenBSD
  `if_ure.c` / `if_urereg.h` (BSD-2-Clause).
- ASIX AX88179 (`0b95:1790`) - "axen/axge" bring-up derived from OpenBSD
  `if_axen.c` / `if_axenreg.h` (ISC).

The drivers are **hardware-unverified**. QEMU does not model these devices, so
CI/smoke only proves that the kernel builds and boots cleanly with no panic and
no false USB NIC claim when no supported device is present.

## What is implemented

- VID/PID match during xHCI enumeration.
- Bulk IN/OUT endpoint selection from the active configuration.
- Minimal chip init (MAC read, RX/TX enable, promiscuous off, checksum
  offload off).
- RX/TX bulk transfers and netdev registration (`usb0`).
- RX frames are delivered to the existing atto net stack (`net_receive`), so
  DHCP/DNS/TCP use the unchanged IPv4/IPv6/TCP stack once a frame is received.
- Hotplug/unplug: port disconnect tears down the netdev/slot and frees DMA
  buffers (same xHCI slot tracking model as CDC NIC).

## What is not verified

- No real RTL8153 or AX88179 hardware validation was performed.
- DHCP, DNS, TCP, and link stability on real hardware are **not claimed**.
- RX aggregation/alternative chip revisions/firmware quirks may require
  follow-up on hardware.

## Real-hardware validation (pending)

1. Boot atto on hardware with xHCI.
2. Attach RTL8153 or AX88179 (directly or behind a hub).
3. Confirm serial log shows:
   - `atto: usb nic rtl8153 ...` or `atto: usb nic ax88179 ...`
   - `atto: net diag ...`
4. In shell:
   - `dhcp usb0`
   - `dns <name>`
   - `ping <gateway>`
5. Unplug the adapter and confirm no panic/leak; replug and confirm
   re-enumeration.

Register values/constants are taken from the OpenBSD reference headers in
`drivers/third_party/openbsd-ure/` and `drivers/third_party/openbsd-axen/`.
