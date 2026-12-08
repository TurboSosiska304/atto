# Release criteria

The first public release is **atto v0.1.0**. It is a milestone, not a claim
that the kernel is production-ready.

## Scope

v0.1.0 ships the current `mainline`:

- x86_64 boot through Limine, KASLR, GDT/IDT, LAPIC timer, scheduling;
- VFS, initramfs, pipes, processes, COW fork, signals, ext2;
- PCI, AHCI, NVMe, xHCI mass storage, USB HID keyboard, PS/2 keyboard;
- framebuffer text console;
- virtio-net and e1000, Ethernet, ARP, IPv4, ICMP, UDP, TCP;
- DHCPv4 client, DNS A resolver;
- IPv6, Neighbor Discovery, ICMPv6, UDPv6;
- PS/2 AUX pointer and Intel HDA output;
- userland shell, `ping`, `udpecho`, `tcpecho`, `dhcp`, `nslookup`,
  `dnstest`, `ping6`, `udpecho6`, and the existing test programs.

## Required gate

A release is cut only when all of the following pass on the release commit:

1. Full Debug matrix: smoke, KASLR, shell, disk, partition, NVMe, USB,
   USB HID, ext2, PS/2, framebuffer, pointer, audio, IPv4 loopback,
   virtio-net, e1000, TCP, DHCP, DNS, IPv6 virtio-net, IPv6 e1000.
2. Release build and smoke.
3. Release network checks: IPv4 loopback, both drivers, TCP, DHCP, DNS,
   IPv6 for both drivers.
4. Panic and page-fault self-tests.
5. Tap/bridge L2: IPv4 and IPv6 for virtio-net and e1000.
6. Clean working tree, updated `STATE.md`, and no known release-blocking
   defect.

## Tagging

- Tag format: `v0.1.0`.
- Default branch: `mainline`.
- The tag points at the commit whose gate passed.
- The repository is public at `https://github.com/TurboSosiska304/atto`.

The next milestones are defined in [release-0.2.0.md](release-0.2.0.md) and
[release-0.3.0.md](release-0.3.0.md).

## Known limitations for v0.1.0

- TCP is IPv4-only and stop-and-wait, with no congestion control, SACK,
  window scaling, or out-of-order reassembly.
- TCPv6 is not implemented.
- IPv6 has no SLAAC, DHCPv6, router discovery, fragmentation, or extension
  headers.
- DHCP has no renewal/rebind; DNS resolves A/IN only.
- Network drivers are polled; there are no RX interrupts or MSI/MSI-X paths.
- No SMP, KPTI, login/multi-user support, or graphics API.
- The PS/2 pointer is a relative mouse, not an absolute touchpad.
- HDA is playback-only and QEMU-targeted.
