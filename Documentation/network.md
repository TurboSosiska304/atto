# Network plan

This document records the agreed first network milestone. The code will be
added incrementally; this is the design and test plan.

## Current status

Implemented and merged:

- `net_device` registry, Ethernet receive dispatch, loopback;
- ARP, IPv4 with checksums and local delivery, ICMP echo, UDP;
- POSIX subset syscalls 23-29 (`socket`, `bind`, `connect`, `sendto`,
  `recvfrom`, `send`, `recv`), `FILE_SOCKET`, libc wrappers;
- static configuration 10.0.2.15/24 with gateway 10.0.2.2;
- `ping` and `udpecho`, loopback and remote modes;
- **virtio-net** (`eth0`, modern PCI, split virtqueues, 12-byte modern RX
  header, polling) and **e1000** (`eth1`, 82540EM, RX/TX descriptor rings,
  polling);
- QEMU user-mode checks for both drivers: ARP, gateway ICMP, and UDP echo;
- tap/bridge L2 checks for both drivers;
- TCP over IPv4 with `SOCK_STREAM`, `listen`/`accept`, `tcpecho`;
- DHCPv4 client and DNS A resolver with `dhcp`, `nslookup`, `dnstest`;
- IPv6, Neighbor Discovery, ICMPv6, UDPv6, `ping6`, `udpecho6`, with
  user-mode and L2 checks for both drivers.

Commands:

```sh
./tools/net-check.sh build/x86_64-debug/atto.iso
./tools/net-virtio-check.sh build/x86_64-debug/atto.iso
./tools/net-e1000-check.sh build/x86_64-debug/atto.iso
./tools/tcp-check.sh build/x86_64-debug/atto.iso
./tools/dhcp-check.sh build/x86_64-debug/atto.iso
./tools/dns-check.sh build/x86_64-debug/atto.iso
./tools/net6-virtio-check.sh build/x86_64-debug/atto.iso
./tools/net6-e1000-check.sh build/x86_64-debug/atto.iso
./tools/msi-check.sh build/x86_64-debug/atto.iso
ATTO_SUDO_PASSWORD_FILE=/path/to/pass \
  ./tools/l2-check.sh build/x86_64-debug/atto.iso virtio
ATTO_SUDO_PASSWORD_FILE=/path/to/pass \
  ./tools/l2-check6.sh build/x86_64-debug/atto.iso virtio
ATTO_SUDO_PASSWORD_FILE=/path/to/pass \
  ./tools/dhcp-renew-check.sh build/x86_64-debug/atto.iso
```

TCPv6 remains the next network step. See `Documentation/ipv6.md`,
`Documentation/tcp.md`, and `Documentation/dhcp-dns.md`.

## Agreed scope

- Drivers: **virtio-net** and **e1000** from the start.
- Link and network layers: Ethernet, ARP, IPv4, ICMP, UDP.
- Loopback interface and loopback sockets.
- POSIX subset: `socket`, `bind`, `connect`, `send`, `recv`, `sendto`,
  `recvfrom`, `close`; `AF_INET`, `SOCK_DGRAM`, plus a ping socket for ICMP.
- Static configuration first: `10.0.2.15/24`, gateway `10.0.2.2`, MAC from
  the device. No DHCP or DNS in the first stage.
- IPv4 only. IPv6 is deferred.
- Userland: `ping` and a UDP echo program.
- First tests use QEMU user-mode networking; a dedicated tap/bridge harness
  covers the real L2 path.

This was the original first-stage scope. TCP, DHCP, DNS, and IPv6 were added
later and are documented in `tcp.md`, `dhcp-dns.md`, and `ipv6.md`.

TCP, DHCP, DNS, IPv6, and raw packet sockets are later milestones.

## Layers

```text
user programs (ping, udpecho)
        |
        v
POSIX socket layer (AF_INET, SOCK_DGRAM, ping socket)
        |
        v
UDP / ICMP / ARP / IPv4
        |
        v
Ethernet
        |
        +-- loopback
        +-- virtio-net
        +-- e1000
        |
        v
PCI + MSI/MSI-X or polling
```

## Device layer

A `struct net_device` describes a NIC: name, MAC address, MTU, transmit and
receive operations, and a private pointer. Drivers allocate receive and
transmit buffers with `dma_alloc()`, publish the device to the network core,
and deliver received frames to it.

- **virtio-net**: PCI modern virtio, one RX and one TX split virtqueue,
  feature negotiation for `VIRTIO_F_VERSION_1` and the MAC. Queues are enabled
  and RX buffers posted before `DRIVER_OK`. The modern 12-byte RX header is
  consumed before the Ethernet frame.
- **e1000**: PCI class 0x02, BAR0 MMIO, receive and transmit descriptor rings,
  RAL/RAH MAC with an EEPROM fallback.

Both drivers prefer MSI/MSI-X RX interrupts (virtio-net MSI-X, e1000 MSI)
and fall back to polling when MSI cannot be enabled. The interrupt handler only
acknowledges the device and marks RX pending; `net_poll()` drains packets in
process context. See `Documentation/net-interrupts.md`.

## Network core

- `struct net_buf` for a frame with head/tail and length.
- Ethernet receive dispatch by EtherType: ARP, IPv4, loopback.
- ARP table with a small number of entries, request/reply, and a short
  pending-packet queue. IPv4 unicast triggers ARP resolution; the gateway is
  used when the destination is not on-link.
- IPv4: header parsing and checksum validation, local address matching,
  fragmentation is not supported in the first stage, TTL handling, and
  protocol dispatch (ICMP, UDP).
- ICMP: echo request/reply, destination unreachable for unsupported
  protocols.
- UDP: 16-bit ports, checksum (including the pseudo-header), a small bound
  socket table, and a receive queue per socket.
- Loopback: a software device that carries frames between local sockets
  without a NIC. `127.0.0.1/8` is always available.

Initial configuration:

```text
address: 10.0.2.15/24
gateway: 10.0.2.2
MAC:     from the NIC (or a fixed locally administered address)
```

## File layout

```text
include/atto/net.h          net_device, net_buf, protocol entry points
include/atto/socket.h       sockaddr_in, AF_INET, SOCK_*, IPPROTO_*
net/net.c                   device registry and receive dispatch
net/ethernet.c              Ethernet header and EtherType dispatch
net/arp.c                   ARP table, requests/replies, pending queue
net/ipv4.c                  IPv4 header, checksum, local delivery, routing
net/icmp.c                  echo request/reply
net/udp.c                   UDP header, checksum, socket queues
net/socket.c                POSIX socket table and syscall helpers
net/loopback.c              127.0.0.1/8 software device
drivers/net/virtio_net.c    virtio-net PCI driver
drivers/net/e1000.c         e1000 PCI driver
user/ping.c                 ICMP echo utility
user/udpecho.c              UDP echo server/client test
tools/net-check.sh          QEMU network checks
```

## Implementation order

1. `net_device`/`net_buf`, loopback, Ethernet, ARP, IPv4 and checksums.
2. ICMP echo and a loopback ping path.
3. UDP with a small socket table and loopback echo.
4. POSIX socket syscalls, `struct file` integration, libc wrappers.
5. virtio-net with polling and QEMU user-mode tests.
6. e1000 with polling and the same tests.
7. `ping` and `udpecho` programs, `tools/net-check.sh`.
8. Tap/bridge L2 checks, then TCP, DHCP, DNS, and IPv6.

## Sockets

The kernel socket table uses a new `struct file` type so `read`/`write` and
`close` work with existing file descriptors. Syscalls:

| Number | Call |
| --- | --- |
| 23 | `socket(domain, type, protocol)` |
| 24 | `bind(fd, addr, len)` |
| 25 | `connect(fd, addr, len)` |
| 26 | `sendto(fd, buf, len, addr, addr_len)` |
| 27 | `recvfrom(fd, buf, len, addr, addr_len)` |
| 28 | `send(fd, buf, len)` |
| 29 | `recv(fd, buf, len)` |
| 30 | `listen(fd, backlog)` |
| 31 | `accept(fd, addr, len)` |
| 32 | `dhcp(ip, netmask, gateway, dns)` |
| 33 | `dns_resolve(name, address)` |
| 34 | `dns_query(name, server, address)` |

Initial constants and layout:

```c
#define AF_INET 2
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define IPPROTO_ICMP 1
#define IPPROTO_UDP 17

struct sockaddr_in {
  uint16_t sin_family;
  uint16_t sin_port;   /* network byte order */
  uint32_t sin_addr;   /* network byte order */
  uint8_t sin_zero[8];
};
```

Helper functions `htons`, `htonl`, `ntohs`, and `ntohl` live in libc.
`sendto` and `recvfrom` accept a NULL address for connected sockets.

Ping uses `socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP)` as a Linux-style ping
socket, restricted to root. This avoids a raw-packet API in the first stage.
UDP echo uses `SOCK_DGRAM` and `bind`/`recvfrom`/`sendto`.

A socket read blocks until a datagram is queued or the socket is closed.
The first implementation can use the existing interrupt/poll wait pattern;
proper wait queues are a later improvement.

## Userland

- `ping`: resolves a numeric IPv4 address, sends ICMP echo requests, prints
  round-trip information and loss, exits after a small count.
- `udpecho`: binds a UDP port, prints received datagrams, and echoes them
  back. A client mode sends a few datagrams and verifies the echo.
- Shell commands are not required; the programs are invoked from `/bin/sh`.

## Testing

Phase 1, QEMU user-mode:

```text
-netdev user,id=net0 -device virtio-net-pci,netdev=net0
-netdev user,id=net1 -device e1000,netdev=net1
```

- ARP resolution of `10.0.2.2`.
- ICMP echo to the QEMU gateway; `ping` reports replies.
- Loopback UDP echo between two local sockets.
- UDP echo over the emulated NIC when QEMU user-mode can forward it; if not,
  use the loopback test and add a host-side UDP test with tap later.

Phase 2, after TCP/DHCP/DNS: tap/bridge with a real L2 segment.

Every driver and protocol test must run in the existing QEMU harness, and the
serial log plus user-program markers are checked. No network test may depend
on external internet access.

## Test matrix

The checks boot one NIC at a time:

```text
virtio: -netdev user,id=net0 -device virtio-net-pci,netdev=net0
e1000:  -netdev user,id=net0 -device e1000,netdev=net0
```

Commands:

```sh
./tools/net-check.sh build/x86_64-debug/atto.iso        # loopback
./tools/net-virtio-check.sh build/x86_64-debug/atto.iso
./tools/net-e1000-check.sh build/x86_64-debug/atto.iso
```

Checks:

- the kernel reports the NIC and its MAC;
- ARP resolves the QEMU gateway `10.0.2.2`;
- `ping 10.0.2.2` reports replies;
- `udpecho` exchanges datagrams over loopback (`127.0.0.1`);
- UDP echo over the emulated NIC is covered by the L2 check below.

QEMU user-mode does answer ICMP to `10.0.2.2` here. The first ping attempt may
need one extra retry while ARP resolves.

## L2 test harness

`tools/l2-setup.sh` creates a dedicated `atto-br0` bridge with
`10.0.2.2/24` and a user-owned `atto-tap0`; `tools/l2-teardown.sh` removes
them. The bridge address is the guest's configured gateway, so the guest can
ARP and ping the host directly.

`tools/l2-check.sh <atto.iso> <virtio|e1000>` boots QEMU with the tap device,
runs `ping 10.0.2.2` and `udpecho 10.0.2.2`, and verifies the driver, ARP,
ICMP, and UDP echo. A small Python UDP echo server binds `10.0.2.2:12345`.

The scripts do not store a password. For non-interactive runs, point
`ATTO_SUDO_PASSWORD_FILE` at a file in `pass:...` format:

```sh
ATTO_SUDO_PASSWORD_FILE=/path/to/pass ./tools/l2-check.sh \
  build/x86_64-debug/atto.iso virtio
```

Without that variable the scripts call `sudo` interactively. The bridge and
tap names are atto-specific; cleanup is always attempted through a trap.

## Security and limitations

- Sockets belong to the creating process; no ambient authority.
- No raw sockets and no packet sniffing.
- Network drivers are polling-only; no MSI/MSI-X for network devices yet.
- No fragmentation, no IP options, no IPv6, no TCP in the first stage.
- UDP checksum is sent as 0 and not validated on receive.
- ARP and UDP tables are small and fixed-size.
- QEMU user-mode is not a full L2 network; the tap/bridge harness is for L2.

## Licensing

All network code will be original, written from the Ethernet, ARP, IPv4,
ICMP, UDP, virtio, and e1000 documentation. Linux source is not copied. Any
permissive third-party helper follows [third-party.md](third-party.md).
