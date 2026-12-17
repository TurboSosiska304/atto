# Storage, USB, and ext2

This document describes the storage and input stack: PCI discovery, the block
layer, MBR/GPT partitions, the AHCI and NVMe drivers, xHCI USB mass storage
and HID, the PS/2 keyboard, and the read-write ext2 filesystem.

AHCI, NVMe, and xHCI complete their I/O through MSI or MSI-X interrupts. The
input devices are polled.

## Layers

```text
user program
    |
    v
VFS (/dev/sda1, /mnt/file, ...)
    |
    +-- ext2 mounted at /mnt
    |
    v
struct block_device + block_ops
    |
    +-- AHCI (SATA HDD/SSD)
    +-- NVMe (PCIe SSD)
    +-- xHCI + USB mass storage (BOT/SCSI)
    |
    v
partitions: sda1, nvme0n1p1, usb0p1
```

### PCI, MMIO, and DMA

`pci_init()` enumerates PCI devices with the legacy 0xCF8/0xCFC configuration
mechanism, follows PCI-to-PCI bridges, and records BAR addresses and sizes.
`pci_map_bar()` maps memory BARs with `mmio_map()`; the mapping is uncached
and non-executable. `dma_alloc()` returns a physically contiguous, zeroed
buffer from the buddy allocator and reports its physical address to the
device.

### Interrupts

`irq_alloc()` assigns one of vectors 48-63 and installs a handler. Each vector
has a stub that calls the common dispatcher, which runs the handler and sends
the LAPIC EOI. `pci_msi_enable()` programs MSI or MSI-X, routes a single
vector to the local APIC, and disables INTx.

AHCI and NVMe use interrupt-driven completion. If MSI programming fails or the
device does not expose a capability, both drivers fall back to polling. IOAPIC
and legacy INTx routing are not implemented yet.

### Block layer

A driver fills a `struct block_device` with a name, capacity in sectors,
sector size, read/write operations, and a private pointer. `block_register()`
adds it to the global list. `block_publish_devices()` creates `/dev/<name>`
VFS nodes with mode 0660.

`block_read()` and `block_write()` operate on whole sectors. Byte-oriented
access goes through `block_read_bytes()` and `block_write_bytes()`, which use a
small bounce buffer and read-modify-write for partial sectors. The VFS and the
`read`/`write` syscalls use the byte-oriented helpers, so user programs do not
need sector-aligned offsets.

Block nodes are not regular files: `vfs_stat()` reports `ATTO_STAT_BLOCK`,
`unlink` is refused, and access is checked with the node mode.

### Partitions

`partition_scan_all()` runs before the `/dev` nodes are published and scans
each whole device once.

- MBR: validates the 0x55AA signature and reads the four entries at offset
  446. Empty entries and the 0xEE protective entry are skipped; start and size
  are checked against the parent device.
- GPT: triggered by the protective MBR or by the `EFI PART` signature at LBA
  1. The header and partition entry array are validated with CRC32; entries
  with a non-zero type GUID become partitions.
- Partition block devices forward reads and writes to the parent with
  `start_lba + lba`. They are named `sda1`, `sda2`, `nvme0n1p1`, ... .

### Device names

| Driver | Whole device | Partitions |
| --- | --- | --- |
| AHCI | `sda`, `sdb`, ... | `sda1`, `sda2`, ... |
| NVMe | `nvme0n1` | `nvme0n1p1`, ... |
| USB mass storage | `usb0` | `usb0p1`, ... |

Names are intentionally distinct so more than one transport can be active at
the same time.

## AHCI

`ahci_init()` probes PCI class 0x01 / subclass 0x06 / prog-if 0x01. For every
implemented port with an ATA device attached, it:

1. stops the port and waits for the command and FIS engines to halt;
2. allocates a command list, FIS receive area, command table, and a 64 KiB
   contiguous bounce buffer;
3. starts the port with FIS receive and command processing enabled;
4. installs an MSI or MSI-X vector when available and enables port
   interrupts;
5. sends IDENTIFY DEVICE to read the LBA48 capacity;
6. registers the device as a block device.

Reads and writes use READ DMA EXT and WRITE DMA EXT with a single PRDT entry.
The driver waits for the interrupt, checks `PxIS` and `PxTFD` for errors, and
falls back to polling if the interrupt is not delivered. ATAPI devices (such
as the QEMU CD-ROM) are skipped.

## NVMe

`nvme_init()` probes PCI class 0x01 / subclass 0x08 / prog-if 0x02 and maps
BAR0. It:

1. resets the controller and waits for `CSTS.RDY`;
2. programs `AQA`, `ASQ`, and `ACQ`, then enables the controller;
3. issues Set Features (Number of Queues) for one I/O queue pair;
4. enables MSI or MSI-X and unmasks controller interrupts;
5. creates one I/O completion queue with interrupts enabled and one
   submission queue;
6. issues Identify Controller and Identify Namespace;
7. reads the LBA format, sector size, and namespace capacity;
8. registers `nvme0n1`.

Commands use one 4 KiB PRP1 buffer, which is enough for the block layer's
sector-sized transfers. The driver waits for the I/O interrupt and processes
the completion queue; polling remains as a fallback.

## xHCI, USB mass storage, and HID

`xhci_init()` probes PCI class 0x0C / subclass 0x03 / prog-if 0x30 and maps
BAR0. It resets the controller, sets up the device context base address array,
scratchpad buffers when required, the command ring, the event ring, and the
event ring segment table.

A connected port is reset, a slot is enabled, and the device is addressed.
The driver reads the device and configuration descriptors over EP0.

- USB mass storage (class 0x08, subclass 0x06, protocol 0x50) uses the
  bulk-only transport with a 31-byte CBW, a data stage, and a 13-byte CSW.
  SCSI INQUIRY, READ CAPACITY(10), READ(10), and WRITE(10) are implemented;
  the device is registered as `usb0`.
- USB HID boot keyboards (class 0x03, subclass 0x01, protocol 0x01) use an
  interrupt IN endpoint. SET_PROTOCOL (boot) and SET_IDLE are issued, the
  8-byte boot report is decoded with Shift and Caps Lock, and US-layout ASCII
  is injected into the console input ring.

The event ring uses MSI or MSI-X: the handler clears IMAN.IP and wakes the
event waiters. If MSI programming fails, the console input path and the
transfer waiters fall back to polling. Port status change events are ignored,
and there is no hub, hotplug, disconnect, or mouse support yet.

## PS/2 keyboard

`ps2_init()` programs the i8042 controller at ports 0x60/0x64, flushes the
output buffer, enables the keyboard port, and leaves IRQ1 disabled.
`ps2_poll()` reads the output buffer without blocking, ignores mouse bytes,
decodes scancode set 1 (including the 0xE0 prefix), tracks Shift and Caps
Lock, and injects US-layout ASCII into the console input ring.

Serial input remains available: `console_try_read()` polls PS/2 and USB HID,
drains the injected ring, and only then reads COM1.

## ext2

`ext2_mount()` reads the superblock at byte offset 1024, verifies the 0xEF53
magic, loads the group descriptor table, and mounts inode 2 at `/mnt`. Block
sizes 1024, 2048, and 4096 are supported. The driver rejects incompatible
features such as extents, 64-bit block numbers, journals, and inline data.

The VFS operations implement:

- directory lookup and directory entry creation/removal;
- file and directory creation with `.` and `..` entries;
- unlink of files and empty directories;
- stat from the inode;
- read and write through direct, single-indirect, and double-indirect block
  mapping;
- block and inode allocation with bitmap, group descriptor, and superblock
  free-count updates;
- atime/mtime/ctime/dtime updates from the CMOS RTC;
- a `sync` operation that rewrites the group descriptors and superblock.

New blocks are zeroed. The VFS exposes a `sync()` syscall and the shell has a
`sync` builtin. There is no unmount API.

## Testing

The scripts create small raw images, attach them to QEMU, boot atto, and run
user programs that exercise the device or filesystem:

```sh
cmake --preset x86_64-debug
cmake --build --preset x86_64-debug

./tools/disk-check.sh build/x86_64-debug/atto.iso
./tools/nvme-check.sh build/x86_64-debug/atto.iso
./tools/usb-check.sh build/x86_64-debug/atto.iso
./tools/partition-check.sh build/x86_64-debug/atto.iso
./tools/ext2-check.sh build/x86_64-debug/atto.iso
./tools/ps2-check.sh build/x86_64-debug/atto.iso
./tools/usb-hid-check.sh build/x86_64-debug/atto.iso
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
HID:   -device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
```

The ext2 check also runs `e2fsck -fn` and `debugfs -R "cat /hello.txt"` on the
host image. The PS/2 check drives `sendkey` through the QEMU monitor and
verifies that `pwd` reaches the shell.

## Limitations

- AHCI/NVMe/xHCI use interrupts when MSI is available; the input devices are
  polled.
- AHCI: one command at a time per port; no NCQ, hotplug, or ATAPI.
- NVMe: one controller and one namespace; PRP1 only; no admin error recovery
  or controller shutdown.
- USB: one controller and one mass storage device; no hubs, hotplug, multiple
  LUNs, or non-512-byte sectors. EP0 starts with the speed default and is not
  re-evaluated from the device descriptor yet.
- PS/2: US layout, scancode set 1, no mouse or IRQ1 routing.
- ext2: minimal feature set; no journal, extents, 64-bit block numbers,
  symlinks, xattrs, timestamps, unmount, or sync. Metadata is written through
  as operations occur.
- ext3: classic ext3 only with a clean journal; no JBD2 replay/transactions,
  htree, 64-bit numbers, or extent trees. See [ext3.md](ext3.md).
- ext4: extent depth 0/1 only with a clean journal; no journal replay or
  transactions, metadata checksums, htree, inline data, encryption, or
  casefolding. See [ext4.md](ext4.md).
- No backup-GPT validation/repair and no extended MBR support.

## Licensing

The drivers and the filesystem are original code written from public
hardware and on-disk-format documentation. Linux source is not copied. If a
permissive third-party driver is ported later, follow
[third-party.md](third-party.md).
