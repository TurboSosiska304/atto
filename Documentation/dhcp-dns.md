# DHCP and DNS

atto has a minimal DHCPv4 client and a DNS A-record resolver. Both are
explicitly invoked: the static boot configuration remains the default so
existing tests and offline boots keep working.

## DHCP

`net/dhcp.c` implements a DHCP client over UDP:

```text
DISCOVER  ->  OFFER
REQUEST   ->  ACK
```

It sends from UDP port 68 to `255.255.255.255:67` with broadcast Ethernet and
source address `0.0.0.0`. It parses options 53 (message type), 1 (subnet
mask), 3 (router), 6 (DNS), 50 (requested address), 51 (lease time), 54
(server identifier), and 55 (parameter request list). Retries are bounded.

On success the lease is applied to the first non-loopback device and logged:

```text
atto: netcfg eth0 ip=10.0.2.15 gw=10.0.2.2 dns=10.0.2.3
```

The user program `dhcp` prints the applied values:

```text
dhcp: ip=10.0.2.15 gw=10.0.2.2 dns=10.0.2.3
```

## Renewal and rebind

The client keeps the active lease (`ip`, netmask, gateway, DNS, server id,
lease time, xid) and computes RFC 2131 timers:

- `T1 = lease / 2` (RENEWING)
- `T2 = lease * 7/8` (REBINDING)
- expiry at `lease_time`

Timers are driven by `net_dhcp_tick()` from `net_poll()` (process context),
using LAPIC timer ticks (nominal 100 Hz, the same source used by TCP/socket
timeouts). No busy loop is used.

At `T1` the client sends a unicast DHCPREQUEST to the lease server with
`ciaddr` set and without requested-IP/server-id options. At `T2` it broadcasts
a DHCPREQUEST in REBINDING state. While waiting it retries every 5 seconds and
continues to accept ACKs.

On ACK the lease is updated (address/netmask/gateway/DNS/lease time/server id)
and timers restart without tearing down the working lease. On NAK or lease
expiry the address is deconfigured and the client restarts DISCOVER.

`lease_time=0xffffffff` is treated as infinite (no renew/rebind/expiry).
Zero/very small leases are clamped so timers remain ordered.

The initial bootstrap acquire remains blocking for boot and for the existing
`dhcp` command/syscall.

Not implemented: client IDs, hostnames, multiple leases, and full DHCP option
sets.

## DNS

`net/dns.c` builds a recursive A/IN query, sends it to UDP port 53, and
parses the response. It supports DNS name compression in answers, validates
the transaction id, QR bit, rcode, question name/type/class, and answer
type/class/length, and retries with a bounded timeout.

Kernel API:

```c
int net_dns_resolve(const char *name, uint32_t *address); /* configured DNS */
int net_dns_query(const char *name, uint32_t server, uint32_t *address);
```

The default configured DNS server is `10.0.2.3` (QEMU user-mode), and DHCP
option 6 overrides it.

`nslookup <name> [server]` prints `name -> a.b.c.d`. `dnstest` is a
deterministic loopback test: a forked child answers `atto.test` with
`10.0.2.15` on `127.0.0.1:53`, and the parent resolver verifies the reply.

Not implemented: AAAA/CNAME chasing, caching, `resolv.conf`, TCP fallback,
DNSSEC, and search domains.

## Syscalls

| Number | Call |
| --- | --- |
| 32 | `dhcp(ip, netmask, gateway, dns)` |
| 33 | `dns_resolve(name, address)` |
| 34 | `dns_query(name, server, address)` |

Existing socket calls 23-31 are unchanged.

## Tests

```sh
./tools/dhcp-check.sh build/x86_64-debug/atto.iso
./tools/dns-check.sh build/x86_64-debug/atto.iso
```

`dhcp-check` boots QEMU user-mode with virtio-net, runs `dhcp`, verifies
`10.0.2.15`, and pings the gateway. `dns-check` runs the deterministic
loopback `dnstest`. Neither test needs external internet access.

`dhcp-renew-check` needs a tap/bridge and sudo. dnsmasq clamps lease times to
two minutes, so the check starts a small local DHCP test server
(`tools/dhcp-test-server.py`) with a short lease. The server ignores unicast
RENEWING requests, which forces the client through REBINDING, and answers the
broadcast REQUEST. The check requires `atto: dhcp renewing`,
`atto: dhcp rebinding`, and `atto: dhcp renewed`, plus the matching server
log entries.

Timer units are LAPIC ticks with the same nominal 100 Hz assumption used by
TCP/socket timeouts. The actual rate depends on the platform and QEMU's LAPIC
model, so lease timers can run slower than wall time until the timer is
calibrated. T1/T2/expiry remain correctly ordered because they share the
same clock.
