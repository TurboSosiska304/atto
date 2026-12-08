# USB Ethernet tethering (CDC-ECM / CDC-NCM / RNDIS)

atto can use a USB Ethernet gadget as a normal network interface. The target
use case is an Android phone (Pixel 7 Pro, USB ID `18d1:4eeb`) in USB tethering
mode, which Linux exposes as `cdc_ncm`.

## Supported classes

- **CDC-ECM** (`02/06/00`, data `0a/00/00`): Ethernet frames are carried
  directly over bulk endpoints.
- **CDC-NCM** (`02/0d/00`, data `0a/00/00`): Ethernet frames are carried in
  NTH16/NDP16 NTBs (Network Transfer Blocks). This is the path used by modern
  Android USB tethering.
- **RNDIS** (`02/02/ff`, data `0a/00/00`): Microsoft Remote NDIS. Control uses
  encapsulated RNDIS messages over USB control transfers; Ethernet frames are
  carried in RNDIS packet messages over bulk endpoints. QEMU `usb-net` presents
  this class.

All are implemented from public USB CDC/NCM/RNDIS specifications. No Linux/GPL
code was copied.

## Descriptor / setup flow

The xHCI port enumerator reads the device descriptor, configuration descriptor,
and (when present) string descriptors. `drivers/usb/usb_cdc.c` walks the
configuration descriptor and records:

- communication interface (CDC subclass/protocol, Ethernet/NCM functional
  descriptors for CDC ECM/NCM);
- data interface and the alternate setting that exposes bulk endpoints (CDC
  ECM/NCM usually use alt 1; RNDIS uses alt 0);
- bulk IN/OUT endpoints (and interrupt notification endpoint, if present);
- MAC address string index (`iMACAddress`) for CDC ECM/NCM.

CDC-ECM/NCM setup:

1. `SET_CONFIGURATION`.
2. `SET_INTERFACE` for the CDC data interface to the bulk-endpoint alternate
   setting (usually 1).
3. Reads the MAC string descriptor (UTF-16LE hex, e.g. `020000000001`). If it
   is missing or malformed, a locally administered fallback MAC is used.
4. For NCM, reads `GET_NTB_PARAMETERS` and issues `SET_NTB_INPUT_SIZE`
   (bounded to 16 KiB). NDP alignment/divisor/remainder/max-datagram values are
   taken from the functional descriptor and refined by NTB parameters when
   available.
5. Issues `SET_ETHERNET_PACKET_FILTER` for directed, broadcast and multicast
   packets.
6. Configures xHCI bulk IN/OUT endpoint contexts and registers a `net_device`.

RNDIS setup:

1. `SET_CONFIGURATION`.
2. `SEND_ENCAPSULATED_COMMAND` / `GET_ENCAPSULATED_RESPONSE` (class requests
   `0x00`/`0x01` on the communication interface) for RNDIS control messages.
3. `REMOTE_NDIS_INITIALIZE_MSG` (bounded max transfer size) and validation of
   `REMOTE_NDIS_INITIALIZE_CMPLT` (type, length, request id, status, version).
4. `REMOTE_NDIS_QUERY_MSG` / `QUERY_CMPLT` for:
   - `OID_802_3_PERMANENT_ADDRESS` (fallback `OID_802_3_CURRENT_ADDRESS`);
   - `OID_GEN_MAXIMUM_FRAME_SIZE`;
   - `OID_GEN_LINK_SPEED`;
   - `OID_GEN_MEDIA_CONNECT_STATUS`.
5. `REMOTE_NDIS_SET_MSG` / `SET_CMPLT` for
   `OID_GEN_CURRENT_PACKET_FILTER` (directed + broadcast + multicast).
6. Configures xHCI bulk IN/OUT endpoint contexts and registers a `net_device`.

Control responses are polled with a bounded retry count and validated for
message type, message length, request id, and success status.

## Framing

CDC-ECM RX/TX: raw Ethernet frames over bulk IN/OUT.

NCM RX (device -> host): the driver arms a bulk IN transfer up to the
negotiated NTB input size. On completion it validates the NTH16 header
(`NCMH`), the first NDP16 (`NCM0`), block/entry bounds, and then delivers each
datagram to `net_receive()` as a normal Ethernet frame.

NCM TX (host -> device): the driver builds one NTH16 + one NDP16 containing a
single Ethernet datagram, applies NDP alignment and divisor/remainder padding
constraints, and submits one bulk OUT transfer. The NTB size is bounded by the
negotiated output size and the driver's 16 KiB buffer; `wNtbOutMaxDatagrams`
is respected (the current TX path batches one datagram per NTB).

RNDIS RX: bulk IN payload is a `REMOTE_NDIS_PACKET_MSG` (type 1). The driver
validates message type/length and DataOffset/DataLength (offsets are relative
to the start of the 8-byte generic RNDIS header, i.e. the DataOffset field),
then strips the 44-byte packet header and delivers the Ethernet frame.

RNDIS TX: the driver prepends a 44-byte `REMOTE_NDIS_PACKET_MSG` header with
DataOffset/DataLength for the Ethernet frame and submits one bulk OUT transfer.

Malformed NTB/NDP/RNDIS lengths are dropped and counted as RX errors; they do
not make the driver trust out-of-range offsets.

## net_device integration

The CDC driver registers `usb0` with `net_register()`. The network stack polls
registered devices from `net_poll()`; `usb0.poll` drains xHCI transfer events
and rearms bulk IN. `usb0.transmit` submits a synchronous bulk OUT transfer and
waits for completion with a bounded timeout.

This means existing `dhcp`, `ping`, DNS and TCP userspace programs work over
`usb0` without protocol-stack changes. The `dhcp` program accepts an optional
device name (`dhcp usb0`).

## QEMU testing

`tools/usb-net-check.sh` boots with:

```sh
-device qemu-xhci -device usb-net,netdev=usbnet0 -netdev user,id=usbnet0
```

QEMU `usb-net` presents RNDIS descriptors (`02/02/ff` control, `0a/00/00`
data), so the automated QEMU check validates the RNDIS path end-to-end:

- `atto: usb cdc rndis ...`
- `atto: usb net usb0 mac=...`
- `dhcp usb0` configures `usb0`
- gateway ICMP reply from `10.0.2.2`
- DNS is attempted and reported (non-fatal if no reply)

This confirms USB enumeration, RNDIS control messages, bulk data framing, DHCP,
and ICMP over `usb0` in QEMU. It does not validate CDC-ECM or CDC-NCM on real
hardware.

## Real hardware (ThinkPad X1 Carbon Gen 6 + Pixel 7 Pro)

CDC-NCM real-hardware validation is pending (requires physical access).

Procedure:

1. Boot atto on the X1 Carbon Gen 6 from USB.
2. On the Pixel 7 Pro, enable **Settings -> Network & internet -> Hotspot &
   tethering -> USB tethering** after connecting the USB cable.
3. The Pixel should enumerate as `18d1:4eeb` (Google/Pixel, NCM tethering
   configuration). atto logs `atto: usb cdc ncm ...` and
   `atto: usb net usb0 mac=...`.
4. In the atto shell run:

   ```text
   dhcp usb0
   ping <gateway-ip>
   nslookup example.com
   ```

5. Expected markers: `atto: usb net usb0 mac=...`, `atto: netcfg usb0 ip=...`,
   `dhcp: ip=...`, `ping reply from ...`.

Diagnostics to collect if it fails: the full serial log (including the CDC
descriptor dump lines), the phone's USB mode, whether Linux on the same machine
sees `cdc_ncm`, and the `lsusb -v` descriptor dump.

## Hotplug and hubs

See [usb-hotplug.md](usb-hotplug.md) for hub topology, hotplug polling,
teardown, and QEMU checks.

Hotplug is supported by polling xHCI root-port status change bits and hub port
status. A CDC/RNDIS device attached after boot is enumerated and registered as
`usb0` (or the next free `usbN` name). When it is disconnected, the net device
is unregistered and xHCI resources are released so the device can be replugged.

## Limitations

- Hotplug is polling-based (xHCI port status change events/polling and hub
  GetPortStatus). The CDC/RNDIS notification interrupt endpoint is not used.
- USB hub support is one tier (a hub attached to a root port, and devices
  attached behind that hub). Multi-tier hub topologies are not fully validated.
- Full-speed/low-speed devices behind a high-speed hub are configured with TT
  hub/port fields, but split-transaction behavior is only lightly validated in
  QEMU; real X1 hub + mixed-speed validation is pending.
- NCM RX accepts the first NDP; multiple NDPs in one NTB are not parsed.
- NCM TX sends one datagram per NTB (no multi-datagram batching).
- RNDIS control/query coverage is minimal (initialization, MAC, frame size, link
  speed/status, packet filter). No RNDIS keepalive/remote-reset/halt handling.
- RNDIS data path assumes one packet message per bulk transfer.
- No IPv6-specific CDC configuration; IPv6 works only through the existing
  network stack once the link is up.
- Real Pixel 7 Pro / NCM hardware validation is pending. The phone must enable
  USB tethering after connecting the cable.
