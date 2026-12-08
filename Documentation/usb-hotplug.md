# USB hotplug and hubs

atto supports basic USB hotplug on xHCI and one-tier USB hub enumeration.
The target case is a USB Ethernet adapter or Android phone (RNDIS/NCM/ECM)
attached after boot, including attachment behind a hub.

## Hub support

The xHCI driver recognizes USB hub class devices (`bDeviceClass` 0x09) during
normal enumeration. For a hub it:

1. Reads the device/config descriptors and issues `SET_CONFIGURATION`.
2. Reads the hub descriptor (`GET_DESCRIPTOR` class request, hub descriptor
   type 0x29 / 0x2a for SS hubs) to learn `bNbrPorts`.
3. Powers downstream ports with `SET_FEATURE(PORT_POWER)`.
4. Polls each port with `GET_PORT_STATUS` and clears change bits.
5. Resets connected ports (`SET_FEATURE(PORT_RESET)`), waits for
   `C_PORT_RESET`, enables the port, and enumerates the downstream device.

Downstream devices are addressed with the normal xHCI command ring flow
(`Enable Slot`, `Address Device`, endpoint configuration). Existing class
drivers are reused:

- CDC-ECM / CDC-NCM / RNDIS network devices (`usb_cdc`, `usb_rndis`);
- HID boot keyboard (`hid`);
- USB mass storage BOT (`usb-storage` path in `xhci.c`).

## Topology and route strings

Current support is intentionally one tier:

- root port -> device (direct attach), or
- root port -> hub -> device.

For a direct root-port device the slot context uses `Root Hub Port Number` and
route string 0.

For a device behind a one-tier hub, the slot context uses the hub's root port
as `Root Hub Port Number` and sets route string bits `[3:0]` to the downstream
hub port number. If the downstream device is low/full speed behind a
high-speed hub, the slot context also carries `TT Hub Slot ID` and
`TT Port Number` so the xHCI controller can perform split transactions.

Multi-tier hubs (hub behind hub) are not fully validated. The route-string
layout supports additional tiers (4 bits per tier) but the current enumeration
path is only exercised for one tier.

## Hotplug flow

`xhci_poll()` drains xHCI events and also performs periodic port scans.

- Root ports: the driver checks `PORTSC` for connect status changes (`CSC`).
  On disconnect it tears down the attached slot/device. On connect it resets
  the port and enumerates the new device.
- Hub ports: the driver polls hub port status with `GET_PORT_STATUS` and acts
  on `C_PORT_CONNECTION` / port connection state. This covers devices attached
  behind a hub, where the root port may not change.

Port status change TRBs from the xHCI event ring also trigger an immediate
scan.

## Teardown

On disconnect the driver:

- unregisters the network device (`net_unregister`) for CDC/RNDIS devices;
- unregisters the block device (`block_unregister`) for mass storage;
- disables the xHCI slot and clears the DCBAA entry;
- frees endpoint rings, DMA buffers, and input/output contexts;
- clears slot/port tracking so the same physical port can be re-enumerated.

CDC network devices are named `usb0`, `usb1`, ... by selecting the first free
name at registration time.

## QEMU checks

`tools/usb-hotplug-check.sh` boots atto with:

```sh
-device qemu-xhci,id=xhci -device usb-hub,id=hub,bus=xhci.0,port=1 \
-netdev user,id=usbnet0
```

After the shell prompt it hot-adds devices behind the hub via the QEMU monitor:

```text
device_add usb-net,netdev=usbnet0,id=unet1,bus=hub.0,port=2
device_add usb-kbd,id=ukbd1,bus=hub.0,port=3
```

The check verifies:

- `atto: usb hub ports=...`
- `atto: usb net usb0 mac=...`
- `dhcp usb0` configures the interface
- `ping 10.0.2.2` receives a gateway reply
- `atto: usb hid keyboard configured`
- clean exit

Existing USB checks remain valid:

- `tools/usb-check.sh` (mass storage, boot-time)
- `tools/usb-hid-check.sh` (HID keyboard, boot-time)
- `tools/usb-net-check.sh` (RNDIS/CDC network, boot-time)

## Real X1 Carbon Gen 6 procedure

Real-hardware validation is pending.

1. Boot atto on the X1 Carbon Gen 6.
2. Connect a USB-C hub (one tier) if needed, then connect the Pixel/USB
   Ethernet adapter.
3. On a Pixel phone, enable **USB tethering** after connecting the cable.
4. Watch serial output for hub/device enumeration and `atto: usb net usb0`.
5. In the shell run:

   ```text
   dhcp usb0
   ping <gateway-ip>
   ```

Collect the serial log, the hub model, device VID:PID, and whether the phone
was in tethering mode if it fails.

## Limitations

- One-tier hub topology is the supported/tested path.
- Hotplug detection is polling-based; there is no USB hub interrupt endpoint
  driver.
- Split transactions for FS/LS devices behind a HS hub depend on xHCI
  controller TT handling; only basic QEMU validation is covered.
- USB mass storage hotplug is implemented by the same enumeration/teardown path
  but is not the primary acceptance target.
- Real X1/Pixel validation is pending. The phone must enable USB tethering.
