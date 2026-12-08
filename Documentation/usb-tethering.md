# USB Ethernet tethering (CDC-ECM / CDC-NCM)

atto can use a USB Ethernet gadget as a normal network interface. The target
use case is an Android phone (Pixel 7 Pro, USB ID `18d1:4eeb`) in USB tethering
mode, which Linux exposes as `cdc_ncm`.

## Supported classes

- **CDC-ECM** (`02/06/00`, data `0a/00/00`): Ethernet frames are carried
  directly over bulk endpoints. This is the path exercised by QEMU `usb-net`.
- **CDC-NCM** (`02/0d/00`, data `0a/00/00`): Ethernet frames are carried in
  NTH16/ND16 NTBs (Network Transfer Blocks). This is the path used by modern
  Android USB tethering.

Both are implemented from the USB CDC ECM 1.2 and CDC NCM 1.0 specifications.
No Linux/GPL code was copied.

## Descriptor / setup flow

The xHCI port enumerator reads the device descriptor, configuration descriptor,
and (when present) string descriptors. `drivers/usb/usb_cdc.c` walks the
configuration descriptor and records:

- communication interface (CDC subclass, Ethernet/NCM functional descriptor);
- data interface and the alternate setting that exposes bulk endpoints;
- bulk IN/OUT endpoints (and interrupt notification endpoint, if present);
- MAC address string index (`iMACAddress` from the Ethernet functional
  descriptor).

The driver then:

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

## NCM framing

RX (device -> host): the driver arms a bulk IN transfer up to the negotiated
NTB input size. On completion it validates the NTH16 header (`NCMH`), the first
NDP16 (`NCM0`), block/entry bounds, and then delivers each datagram to
`net_receive()` as a normal Ethernet frame.

TX (host -> device): the driver builds one NTH16 + one NDP16 containing a
single Ethernet datagram, applies NDP alignment and divisor/remainder padding
constraints, and submits one bulk OUT transfer. The NTB size is bounded by the
negotiated output size and the driver's 16 KiB buffer; `wNtbOutMaxDatagrams`
is respected (the current TX path batches one datagram per NTB).

Malformed NTB/NDP lengths are dropped and counted as RX errors; they do not
make the driver trust out-of-range offsets.

## net_device integration

The CDC driver registers `usb0` with `net_register()`. The network stack polls
registered devices from `net_poll()`; `usb0.poll` drains xHCI transfer events
and rearms bulk IN. `usb0.transmit` submits a synchronous bulk OUT transfer and
waits for completion with a bounded timeout.

This means existing `dhcp`, `ping`, DNS and TCP userspace programs work over
`usb0` without protocol-stack changes. The `dhcp` program accepts an optional
device name (`dhcp usb0`).

## QEMU testing

QEMU 11 provides `usb-net` (`-device usb-net`), but on QEMU 11.1.3 this
device presents RNDIS/ACM-style descriptors (`02/02/ff` control, `0a/00/00`
data), not CDC-ECM (`02/06`) or CDC-NCM (`02/0d`). The atto driver intentionally
does not claim RNDIS support, so `usb-net` is not a valid CDC-ECM end-to-end
test on this host.

The check script is still provided for environments with a CDC-ECM USB NIC
model:

```sh
./tools/usb-net-check.sh build/x86_64-debug/atto.iso
```

When a matching CDC-ECM device is present, the check requires xHCI/CDC
enumeration, a `usb0` netcfg, a successful `dhcp usb0`, and a gateway ICMP reply
from `10.0.2.2`. It also tries DNS and records whether a reply was observed.
On this host it reports the QEMU descriptor mismatch precisely and exits
non-zero (no fake pass).

## Real hardware (ThinkPad X1 Carbon Gen6 + Pixel 7 Pro)

This cannot be validated in the current environment; real-hardware validation
is pending.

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

## Limitations

- No USB hotplug after boot (device must be present at boot; post-boot attach is
  not supported).
- The CDC notification interrupt endpoint is not used; link speed/state changes
  are not reported.
- NCM RX accepts the first NDP; multiple NDPs in one NTB are not parsed.
- NCM TX sends one datagram per NTB (no multi-datagram batching).
- No IPv6-specific CDC configuration; IPv6 works only through the existing
  network stack once the link is up.
- Real Pixel 7 Pro / NCM hardware validation is pending.
