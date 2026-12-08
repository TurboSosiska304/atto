# Network interrupts

This document describes the RX interrupt path for virtio-net and e1000.

## Design

Both drivers prefer message-signaled interrupts and keep polling as a
fallback:

- **virtio-net**: allocates an IDT vector with `irq_alloc()`, enables MSI-X
  (or MSI if MSI-X is unavailable) with `pci_msi_enable()`, programs the RX
  virtqueue (`queue 0`) to use MSI-X table entry 0, and leaves the TX queue
  on `0xffff` (no interrupt). TX completion is reclaimed by the normal poll
  path.
- **e1000**: allocates an IDT vector with `irq_alloc()`, tries MSI with
  `pci_msi_enable()`, masks all causes, reads `ICR` to clear stale state, and
  unmasks `RXT0` in `IMS`. Whether this works depends on the PCI device
  exposing an MSI capability: QEMU's 82540EM model does not, so there the
  driver logs `atto: e1000 msi unavailable, using polling` and keeps the
  polling path. Real e1000e/I219 hardware with MSI is not tested yet.

The interrupt handler runs with interrupts disabled (the common IRQ
dispatcher in `arch/x86_64/kernel/irq.c` calls the handler, then sends LAPIC
EOI). Handlers are intentionally minimal:

- acknowledge the device (`ISR` read for virtio, `ICR` read for e1000);
- increment an RX interrupt counter with an atomic operation;
- set a volatile `irq_pending` flag.

Handlers do not call `net_receive()`, do not take socket/TCP locks, and do
not allocate memory. Packet processing stays in `net_poll()`, which is called
from process context (syscalls, TCP wait loops, DHCP). `net_poll()` drains RX
rings and delivers frames through the existing non-reentrant network stack.

This deferred-drain design avoids taking the network stack from IRQ context
and avoids SMP reentrancy races in the socket/TCP code. It is a
softirq-like handoff: IRQ signals work, process context does the work.

## Fallback

If vector allocation or MSI programming fails, the driver logs nothing about
MSI and continues in the original polling mode. If a virtio device rejects
the MSI-X queue vector (`queue_msix_vector` reads back `0xffff`), the driver
releases the vector and falls back to polling.

## Observability

On successful MSI setup the driver prints one boot marker:

```text
atto: virtio-net msix vector=<n>
atto: e1000 msi vector=<n>
```

When the first RX interrupt is observed by `net_poll()`, it prints once:

```text
atto: virtio-net msix rx-irq=1 vector=<n>
atto: e1000 msi rx-irq=1 vector=<n>
```

Counters are per-driver (`rx_irq_count`) and are not reset after boot.

## Locking and SMP

- `irq_alloc()`/`irq_free()` use a spinlock with IRQ save/restore.
- The LAPIC EOI is issued by the common dispatcher after the handler returns.
- Network state is not protected by a global net lock; RX draining remains
  serialized by the existing process-context poll model. Handlers only touch
  device MMIO and atomics.
- The hybrid poll path remains active even when MSI is enabled, so a missed
  interrupt degrades to polling rather than dropping traffic.

## Limitations

- TX uses polling/completion-reclaim, not TX interrupts.
- No NAPI-style budget; `net_poll()` drains all available RX descriptors.
- No IRQ affinity / per-CPU queues.
- No MSI-X vector spreading across multiple queues.
- e1000 MSI is implemented but only exercised on hardware that exposes the
  capability; QEMU's 82540EM does not.
- The network stack itself is still single-owner by convention (process
  context pollers); this change does not make socket/TCP fully SMP-safe.

## Test

```sh
./tools/msi-check.sh build/atto.iso
```

The check boots QEMU q35 with virtio-net and e1000 and exercises traffic.
virtio-net must report MSI-X plus its first RX interrupt. e1000 must either
report MSI plus its first RX interrupt, or explicitly report that MSI is
unavailable and network traffic then proves the polling fallback. QEMU's
82540EM currently takes the second path; e1000 MSI needs hardware validation.
