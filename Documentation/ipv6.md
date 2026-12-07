# IPv6 plan

This document defines the first IPv6 milestone for atto. It is deliberately
smaller than the IPv4 stack: enough to run Neighbor Discovery, ICMPv6 echo,
UDP over IPv6, and loopback, with deterministic QEMU tests.

## Status

Implemented in `mainline`: IPv6 header and dispatch, `::1` loopback, EUI-64
link-local addresses, static `fec0::15/64` + gateway `fec0::2`, Neighbor
Discovery, ICMPv6 echo, UDPv6 with checksums, `AF_INET6` datagram sockets,
`ping6`, `udpecho6`, and user-mode plus tap/bridge checks for both virtio-net
and e1000.

Two interoperability details were required:

- Neighbor Solicitation and Advertisement must carry hop limit 255 (RFC 4861);
  Linux and QEMU slirp silently drop ND with hop limit 64.
- e1000 must enable multicast promiscuous reception, and its transmit path
  must not poll RX. Neighbor Advertisement transmission happens inside ND
  input; re-entering receive there recurses through the IPv6 stack.

The L2 harness assigns an explicit `fe80::2/64` to the bridge, uses `nodad`,
and disables multicast snooping for the dedicated bridge.

## Scope

First stage:

- Ethernet EtherType 0x86dd and the 40-byte IPv6 header.
- Link-local addresses derived from the MAC (EUI-64) on every non-loopback
  device.
- One static global address, `fec0::15/64`, with gateway `fec0::2`, matching
  the IPv4 static setup. No SLAAC and no DHCPv6.
- Neighbor Discovery: Neighbor Solicitation and Advertisement for address
  resolution, plus the solicited-node multicast mapping.
- ICMPv6 echo request/reply with the IPv6 pseudo-header checksum.
- UDP over IPv6 with the mandatory checksum.
- Loopback `::1/128` with the `lo` device.
- `AF_INET6`, `SOCK_DGRAM`, `IPPROTO_UDP`, `IPPROTO_ICMPV6`, and a ping
  socket for ICMPv6, mirroring the IPv4 socket subset.
- Userland `ping6` and `udpecho6`.
- QEMU user-mode IPv6 and tap/bridge L2 tests.

Deferred:

- TCP over IPv6. It is added after TCP over IPv4 lands, by parameterizing the
  TCP endpoint address instead of duplicating the state machine.
- IPv6 fragmentation and extension-header chains. Only the base header and
  the next header directly following it are accepted.
- Router Advertisement, SLAAC, DHCPv6, DNS over IPv6, and multicast groups
  beyond the solicited-node group.
- Multiple global addresses and address lifetimes.

## Addresses

Store IPv6 addresses as 16 bytes in network order:

```c
struct net_ipv6 {
  uint8_t bytes[16];
};
```

Link-local addresses use the standard EUI-64 form: `fe80::` followed by the
MAC with the universal/local bit toggled and `ff:fe` inserted in the middle.
The solicited-node multicast address is `ff02::1:ffXX:XXXX`, where the last
24 bits come from the target address. Its Ethernet destination is
`33:33:ff:XX:XX:XX`.

The loopback address is `::1`. The unspecified address is `::`.

## Packet layout

```text
Ethernet (14)
  EtherType 0x86dd
IPv6 (40)
  version/traffic class/flow label
  payload length
  next header
  hop limit (64)
  source[16]
  destination[16]
payload
```

The IPv6 header has no checksum. ICMPv6 and UDP checksums cover the IPv6
pseudo-header: source, destination, upper-layer length, and next header.

## Input path

`net_receive()` dispatches 0x86dd to `net_ipv6_input()`.

`net_ipv6_input()`:

- validates version 6 and the payload length against the frame;
- accepts packets for a local address, `::1`, or a joined solicited-node
  multicast group;
- dispatches ICMPv6 (58), UDP (17), and TCP (6) when TCPv6 exists;
- drops Hop-by-Hop and other extension headers in the first stage instead of
  silently misparsing them.

## Neighbor Discovery

A small neighbor cache maps IPv6 address to MAC. State is `INCOMPLETE` or
`REACHABLE`; there is no reachability probing yet.

To resolve a neighbor:

1. Look up the cache.
2. If missing, send a Neighbor Solicitation from the link-local address to
   the solicited-node multicast address, with the source link-layer address
   option.
3. Return `-EAGAIN` after sending, exactly like IPv4 ARP. Callers poll and
   retry.
4. On Neighbor Advertisement, fill the cache and let the pending send retry.

Neighbor Advertisement handling also updates an existing cache entry. There
is no router discovery: the static gateway is configured directly.

## Sockets

Add `AF_INET6` and a 28-byte address:

```c
struct sockaddr_in6 {
  uint16_t sin6_family;
  uint16_t sin6_port;      /* network byte order */
  uint32_t sin6_flowinfo;  /* zero */
  uint8_t sin6_addr[16];
  uint32_t sin6_scope_id;  /* zero */
};
```

The socket object stores an address family and a 16-byte local and remote
address. IPv4 sockets keep their existing `uint32_t` fields; a union or a
small family tag avoids changing the IPv4 ABI.

`bind`, `connect`, `sendto`, and `recvfrom` accept either
`struct sockaddr_in` or `struct sockaddr_in6`, validated by the family field
and the supplied length. Mixing families returns `-EAFNOSUPPORT`.

`recvfrom` writes back the address length of the family that actually
received the datagram. Existing IPv4 callers must keep working unchanged.

## ICMPv6 and ping

ICMPv6 echo uses types 128 (request) and 129 (reply), identifier and sequence
in network order, and the IPv6 pseudo-header checksum. The ping socket path
mirrors IPv4: a `SOCK_DGRAM` socket with `IPPROTO_ICMPV6` receives the echo
payload after the 8-byte ICMPv6 header.

`ping6 <address>` prints `ping6 reply from <address>` and `ping6 ok`, using
the same retry loop as `ping`.

`udpecho6` runs a loopback test on `::1` and a remote mode against a host
address. The port is 12345, matching `udpecho`.

## Tests

QEMU user-mode:

```text
-netdev user,id=net0,ipv6=on -device virtio-net-pci,netdev=net0
-netdev user,id=net0,ipv6=on -device e1000,netdev=net0
```

The slirp IPv6 prefix is `fec0::/64` with host `fec0::2`. The guest uses
`fec0::15/64`, so `ping6 fec0::2` exercises Neighbor Discovery and ICMPv6.

L2 harness:

- bridge `atto-br0` with `fec0::2/64`;
- the existing `atto-tap0`;
- a Python UDP6 echo server bound to `[fec0::2]:12345`;
- `ping6 fec0::2` and `udpecho6 fec0::2`.

Test scripts:

```sh
tools/net6-virtio-check.sh <iso>
tools/net6-e1000-check.sh <iso>
tools/l2-check6.sh <iso> <virtio|e1000>
```

Scripts check the driver marker, the IPv6 address, ND/ICMPv6 replies, UDP echo
over IPv6, and a clean halt. Missing hardware or a missing IPv6 route is a
failure, not a skipped test.

## Style and limits

- Original implementation only; no copied Linux or BSD code.
- IPv6 code stays in `net/ipv6.c`, `net/icmpv6.c`, `net/nd.c`, and
  `net/udp6.c`, with shared checksum helpers in `net/ipv6.c`.
- Two-space indentation, `/* */` comments, `snake_case`, 80 columns.
- Fixed-size neighbor and socket tables are acceptable for the first stage.
