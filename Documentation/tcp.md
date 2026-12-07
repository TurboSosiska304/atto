# TCP

atto has a first TCP implementation over IPv4. It is intentionally small:
enough for a client and a server to exchange a stream on loopback, in QEMU
user-mode networking, and over a tap/bridge L2 segment.

## Scope

- IPv4 only in this milestone; TCPv6 is deferred until the IPv6 socket layer
  is merged.
- Segment parsing/building with the TCP pseudo-header checksum.
- `SYN`, `ACK`, `FIN`, `RST`, and `PSH`; the MSS option (1460) is sent on
  `SYN`.
- Three-way handshake, in-order data, cumulative ACKs, duplicate/out-of-order
  segments dropped, FIN exchange, and reset handling.
- States: `CLOSED`, `LISTEN`, `SYN_SENT`, `SYN_RECEIVED`, `ESTABLISHED`,
  `FIN_WAIT_1`, `FIN_WAIT_2`, `CLOSE_WAIT`, `CLOSING`, `LAST_ACK`,
  `TIME_WAIT`.
- Fixed receive window of 8192 bytes and a 4096-byte receive queue.
- Stop-and-wait sending: one in-flight segment, fixed ~1 second retransmit
  timer, at most five retries.
- `listen()` with a backlog of up to four pending connections.
- Blocking `connect`, `accept`, `send`, and `recv` using the existing network
  polling loop.
- `close()` sends FIN and waits a bounded time for the peer, then releases the
  connection. A peer FIN makes `recv` return 0.

Not implemented: window scaling, SACK, timestamps, RTT estimation, congestion
control, selective retransmission, out-of-order reassembly, urgent data, and
nonblocking `accept`. The send path is stop-and-wait, so throughput is not a
goal yet.

## Socket ABI

`SOCK_STREAM` sockets use the existing socket syscalls plus two new calls:

| Number | Call |
| --- | --- |
| 30 | `listen(fd, backlog)` |
| 31 | `accept(fd, addr, addrlen)` |

`connect`, `send`, `recv`, `sendto`, `recvfrom`, and `close` work as for UDP.
`accept` returns a new descriptor and writes the peer address in
`struct sockaddr_in`. Existing syscall numbers 22-29 are unchanged.

## Userland and test

`user/tcpecho.c` has two modes:

- `tcpecho` runs a deterministic loopback test. A forked child listens on
  `127.0.0.1:12345`, accepts, echoes one message, and exits; the parent
  connects, sends, verifies the echo, and closes. It prints `tcp echo ok`.
- `tcpecho <ip>` connects to `<ip>:12345`, sends, verifies the echo, and prints
  `tcp echo ok`.

`tools/tcp-check.sh` boots QEMU with virtio-net, starts a host Python TCP echo
server on `0.0.0.0:12345`, runs both modes, and checks the markers:

```sh
./tools/tcp-check.sh build/x86_64-debug/atto.iso
```

## Limitations and next steps

- TCP over IPv6.
- Proper receive buffering and out-of-order reassembly.
- Sliding window and congestion control.
- Request/response performance and connection teardown hardening.
- Socket options, nonblocking accept, and `shutdown`.
