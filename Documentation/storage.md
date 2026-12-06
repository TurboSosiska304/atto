# Storage and USB

This document describes the storage stack: PCI discovery, the block layer,
the AHCI and NVMe drivers, and the xHCI USB mass storage driver.

The drivers poll hardware and do not use MSI, the IOAPIC, or device
interrupts yet. That keeps the first implementation independent of interrupt
routing and makes the data path easy to reason about.

## Layers

```text
user program
    |
    v
VFS block node (/dev/sda, /dev/nvme0n1, /dev/usb0)
    |
    v
struct block_device + block_ops
    |
    +-- AHCI (SATA HDD/SSD)
    +-- NVMe (PCIe SSD)
    +-- xHCI + USB mass storage (BOT/SCSI)
```

### PCI, MMIO, and DMA

`pci_init()` enumerates PCI devices with the legacy 0xCF8/0xCFC configuration
mechanism, follows PCI-to-PCI bridges, and records BAR addresses and sizes.
`pci_map_bar()` maps memory BARs with `mmio_map()`; the mapping is uncached
and non-executable. `dma_alloc()` returns a physically contiguous, zeroed
buffer from the buddy allocator and reports its physical address to the
device.

### Block layer

A driver fills a `struct block_device` with a name, capacity in sectors, sector
size, read/write operations, and a private pointer. `block_register()` adds it
to the global list. `block_publish_devices()` creates `/dev/<name>` VFS nodes
with mode 0660.

`block_read()` and `block_write()` operate on whole sectors. Byte-oriented
access goes through `block_read_bytes()` and `block_write_bytes()`, which use a
small bounce buffer and read-modify-write for partial sectors. The VFS and the
`read`/`write` syscalls use the byte-oriented helpers, so user programs do not
need sector-aligned offsets.

Block nodes are not regular files: `vfs_stat()` reports `ATTO_STAT_BLOCK`,
`unlink` is refused, and access is checked with the node mode.

### Device names

| Driver | Name |
| --- | --- |
| AHCI | `sda`, `sdb`, ... in port order |
| NVMe | `nvme0n1` |
| USB mass storage | `usb0` |

Names are intentionally distinct so more than one transport can be active at
the same time.

## AHCI

`ahci_init()` probes PCI class 0x01 / subclass 0x06 / prog-if 0x01. For every
implemented port with an ATA device attached, it:

1. stops the port and waits for the command and FIS engines to halt;
2. allocates a command list, FIS receive area, command table, and a 64 KiB
   contiguous bounce buffer;
3. starts the port with FIS receive and command processing enabled;
4. sends IDENTIFY DEVICE to read the LBA48 capacity;
5. registers the device as a block device.

Reads and writes use READ DMA EXT and WRITE DMA EXT with a single PRDT entry.
The driver polls `PxCI` and checks `PxIS` and `PxTFD` for errors. ATAPI devices
(such as the QEMU CD-ROM) are skipped.

## NVMe

`nvme_init()` probes PCI class 0x01 / subclass 0x08 / prog-if 0x02 and maps
BAR0. It:

1. resets the controller and waits for `CSTS.RDY`;
2. programs `AQA`, `ASQ`, and `ACQ`, then enables the controller;
3. issues Set Features (Number of Queues) for one I/O queue pair;
4. creates one I/O completion queue and one submission queue;
5. issues Identify Controller and Identify Namespace;
6. reads the LBA format, sector size, and namespace capacity;
7. registers `nvme0n1`.

Commands use one 4 KiB PRP1 buffer, which is enough for the block layer's
sector-sized transfers. The driver polls completion queue entries and tracks
the phase bit; interrupts remain masked.

## xHCI and USB mass storage

`xhci_init()` probes PCI class 0x0C / subclass 0x03 / prog-if 0x30 and maps
BAR0. It resets the controller, sets up the device context base address array,
scratchpad buffers when the controller requires them, the command ring, the
event ring, and the event ring segment table.

A connected port is reset, a slot is enabled, and the device is addressed.
The driver reads the device and configuration descriptors over EP0, selects a
USB mass storage interface (class 0x08, subclass 0x06, protocol 0x50), and
configures the two bulk endpoints.

The bulk-only transport sends a 31-byte CBW, the data stage, and a 13-byte
CSW. The SCSI commands are INQUIRY, READ CAPACITY(10), READ(10), and
WRITE(10). The device is registered as `usb0`.

The event ring is polled. Port status change events are ignored, and there is
no hub, hotplug, or disconnect support yet.

## Testing

The test scripts create a small raw image, attach it to QEMU, boot atto, and
run a user program that reads and writes `/dev/<device>`:

```sh
cmake --preset x86_64-debug
cmake --build --preset x86_64-debug

./tools/disk-check.sh build/x86_64-debug/atto.iso
./tools/nvme-check.sh build/x86_64-debug/atto.iso
./tools/usb-check.sh build/x86_64-debug/atto.iso
```

QEMU devices used by the scripts:

```text
AHCI:  -drive file=IMAGE,format=raw,if=none,id=disk0
       -device ide-hd,drive=disk0,bus=ide.0
NVMe:  -drive file=IMAGE,format=raw,if=none,id=nvme0
       -device nvme,drive=nvme0,serial=atto
USB:   -device qemu-xhci,id=xhci
       -drive file=IMAGE,format=raw,if=none,id=usbdisk
       -device usb-storage,drive=usbdisk,bus=xhci.0
```

Each script verifies that the user program printed the expected markers and
that the marker bytes were written back into the host image.

## Limitations

- Polling only: no MSI/MSI-X, IOAPIC, or legacy IRQ routing.
- AHCI: one command at a time per port; no NCQ, hotplug, or ATAPI.
- NVMe: one controller and one namespace; PRP1 only; no PRP list, admin error
  recovery, or controller shutdown.
- USB: one controller and one mass storage device; no hubs, hotplug, multiple
  LUNs, or non-512-byte sectors. EP0 starts with the speed default and is not
  re-evaluated from the device descriptor yet.
- No partition table parsing and no on-disk filesystem yet. The whole device
  is exposed as one block node.

## Licensing

The drivers are original code written from the public hardware
specifications. Linux source is not copied. If a permissive third-party
driver is ported later, follow [third-party.md](third-party.md).
