/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/io.h>
#include <atto/lapic.h>
#include <atto/mmio.h>
#include <atto/pci.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PCI_CONFIG_ADDRESS 0xcf8
#define PCI_CONFIG_DATA 0xcfc

#define PCI_COMMAND_MEMORY 0x0002
#define PCI_COMMAND_BUS_MASTER 0x0004

#define PCI_HEADER_TYPE_MASK 0x7f
#define PCI_HEADER_TYPE_NORMAL 0
#define PCI_HEADER_TYPE_BRIDGE 1

#define PCI_CLASS_BRIDGE 0x06
#define PCI_SUBCLASS_PCI_BRIDGE 0x04

#define PCI_BAR_TYPE_IO 0x1
#define PCI_BAR_TYPE_MASK 0x6
#define PCI_BAR_TYPE_64 0x4

static struct pci_device devices[PCI_MAX_DEVICES];
static uint32_t device_count;
static bool visited_bus[256];

static uint32_t config_address(uint8_t bus, uint8_t slot, uint8_t function,
                               uint8_t offset) {
  return 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
         ((uint32_t)function << 8) | (offset & 0xfc);
}

uint32_t pci_config_read32(uint8_t bus, uint8_t slot, uint8_t function,
                           uint8_t offset) {
  outl(PCI_CONFIG_ADDRESS, config_address(bus, slot, function, offset));
  return inl(PCI_CONFIG_DATA);
}

void pci_config_write32(uint8_t bus, uint8_t slot, uint8_t function,
                        uint8_t offset, uint32_t value) {
  outl(PCI_CONFIG_ADDRESS, config_address(bus, slot, function, offset));
  outl(PCI_CONFIG_DATA, value);
}

static uint16_t pci_config_read16(uint8_t bus, uint8_t slot, uint8_t function,
                                  uint8_t offset) {
  uint32_t value = pci_config_read32(bus, slot, function, offset);

  return (uint16_t)(value >> ((offset & 2) * 8));
}

static uint8_t pci_config_read8(uint8_t bus, uint8_t slot, uint8_t function,
                                uint8_t offset) {
  uint32_t value = pci_config_read32(bus, slot, function, offset);

  return (uint8_t)(value >> ((offset & 3) * 8));
}

static void pci_config_write16(uint8_t bus, uint8_t slot, uint8_t function,
                               uint8_t offset, uint16_t value) {
  uint32_t old = pci_config_read32(bus, slot, function, offset);
  uint32_t shift = (offset & 2) * 8;
  uint32_t mask = 0xffffu << shift;

  old = (old & ~mask) | ((uint32_t)value << shift);
  pci_config_write32(bus, slot, function, offset, old);
}

static void read_bar(const struct pci_device *device, uint8_t index,
                     uint64_t *address, uint64_t *size) {
  uint8_t offset = (uint8_t)(0x10 + index * 4);
  uint32_t original =
      pci_config_read32(device->bus, device->slot, device->function, offset);
  uint32_t type = original & PCI_BAR_TYPE_MASK;

  *address = 0;
  *size = 0;

  if (original == 0 || original == 0xffffffffu)
    return;

  if ((original & PCI_BAR_TYPE_IO) != 0) {
    uint32_t mask;

    pci_config_write32(device->bus, device->slot, device->function, offset,
                       0xffffffffu);
    mask =
        pci_config_read32(device->bus, device->slot, device->function, offset) &
        ~0x3u;
    pci_config_write32(device->bus, device->slot, device->function, offset,
                       original);
    if (mask == 0)
      return;

    *size = (uint32_t)(~mask + 1);
    *address = original & ~0x3u;
    return;
  }

  if (type == PCI_BAR_TYPE_64) {
    uint32_t original_high;
    uint32_t mask_low;
    uint32_t mask_high;
    uint64_t mask;

    if (index >= 5)
      return;

    original_high = pci_config_read32(device->bus, device->slot,
                                      device->function, (uint8_t)(offset + 4));
    pci_config_write32(device->bus, device->slot, device->function, offset,
                       0xffffffffu);
    pci_config_write32(device->bus, device->slot, device->function,
                       (uint8_t)(offset + 4), 0xffffffffu);
    mask_low =
        pci_config_read32(device->bus, device->slot, device->function, offset) &
        ~0xfu;
    mask_high = pci_config_read32(device->bus, device->slot, device->function,
                                  (uint8_t)(offset + 4));
    pci_config_write32(device->bus, device->slot, device->function, offset,
                       original);
    pci_config_write32(device->bus, device->slot, device->function,
                       (uint8_t)(offset + 4), original_high);

    mask = ((uint64_t)mask_high << 32) | mask_low;
    if (mask == 0)
      return;

    *size = ~mask + 1;
    *address = ((uint64_t)original_high << 32) | (original & ~0xfu);
    return;
  }

  {
    uint32_t mask;

    pci_config_write32(device->bus, device->slot, device->function, offset,
                       0xffffffffu);
    mask =
        pci_config_read32(device->bus, device->slot, device->function, offset) &
        ~0xfu;
    pci_config_write32(device->bus, device->slot, device->function, offset,
                       original);
    if (mask == 0)
      return;

    *size = (uint32_t)(~mask + 1);
    *address = original & ~0xfu;
  }
}

static void parse_bars(struct pci_device *device) {
  uint8_t header = device->header_type & PCI_HEADER_TYPE_MASK;
  uint8_t count;
  uint8_t index;

  if (header == PCI_HEADER_TYPE_NORMAL)
    count = 6;
  else if (header == PCI_HEADER_TYPE_BRIDGE)
    count = 2;
  else
    count = 0;

  for (index = 0; index < count; index++) {
    uint32_t raw;
    uint8_t bar_index = index;

    read_bar(device, index, &device->bar[index], &device->bar_size[index]);

    raw = pci_config_read32(device->bus, device->slot, device->function,
                            (uint8_t)(0x10 + index * 4));
    if ((raw & PCI_BAR_TYPE_IO) == 0 &&
        (raw & PCI_BAR_TYPE_MASK) == PCI_BAR_TYPE_64 && index + 1 < count) {
      index++;
      device->bar[bar_index + 1] = 0;
      device->bar_size[bar_index + 1] = 0;
    }
  }
}

static void add_device(uint8_t bus, uint8_t slot, uint8_t function) {
  struct pci_device *device;

  if (device_count >= PCI_MAX_DEVICES)
    return;

  device = &devices[device_count];
  memset(device, 0, sizeof(*device));
  device->bus = bus;
  device->slot = slot;
  device->function = function;
  device->vendor_id = pci_config_read16(bus, slot, function, 0x00);
  device->device_id = pci_config_read16(bus, slot, function, 0x02);
  device->revision = pci_config_read8(bus, slot, function, 0x08);
  device->prog_if = pci_config_read8(bus, slot, function, 0x09);
  device->subclass = pci_config_read8(bus, slot, function, 0x0a);
  device->class_code = pci_config_read8(bus, slot, function, 0x0b);
  device->header_type = pci_config_read8(bus, slot, function, 0x0e);
  device->irq_line = pci_config_read8(bus, slot, function, 0x3c);
  device->irq_pin = pci_config_read8(bus, slot, function, 0x3d);
  parse_bars(device);
  device_count++;
}

static void scan_bus(uint8_t bus) {
  uint8_t slot;

  if (visited_bus[bus])
    return;
  visited_bus[bus] = true;

  for (slot = 0; slot < 32; slot++) {
    uint8_t function;

    for (function = 0; function < 8; function++) {
      const struct pci_device *device = NULL;
      uint16_t vendor;
      uint8_t header;

      vendor = pci_config_read16(bus, slot, function, 0x00);
      if (vendor == 0xffff)
        continue;

      header = pci_config_read8(bus, slot, function, 0x0e);
      if (device_count < PCI_MAX_DEVICES) {
        add_device(bus, slot, function);
        device = &devices[device_count - 1];
      }

      if (device != NULL && device->class_code == PCI_CLASS_BRIDGE &&
          device->subclass == PCI_SUBCLASS_PCI_BRIDGE) {
        uint8_t secondary = pci_config_read8(bus, slot, function, 0x19);

        if (secondary != 0)
          scan_bus(secondary);
      }

      if (function == 0 && (header & 0x80) == 0)
        break;
    }
  }
}

bool pci_init(void) {
  memset(devices, 0, sizeof(devices));
  memset(visited_bus, 0, sizeof(visited_bus));
  device_count = 0;
  scan_bus(0);
  return device_count > 0;
}

uint32_t pci_device_count(void) {
  return device_count;
}

const struct pci_device *pci_get_device(uint32_t index) {
  if (index >= device_count)
    return NULL;

  return &devices[index];
}

const struct pci_device *pci_find_class(uint8_t class_code, uint8_t subclass,
                                        uint8_t prog_if) {
  uint32_t index;

  for (index = 0; index < device_count; index++) {
    const struct pci_device *device = &devices[index];

    if (device->class_code != class_code || device->subclass != subclass)
      continue;
    if (prog_if != 0xff && device->prog_if != prog_if)
      continue;
    return device;
  }

  return NULL;
}

bool pci_enable_memory(const struct pci_device *device) {
  uint16_t command;

  if (device == NULL)
    return false;

  command =
      pci_config_read16(device->bus, device->slot, device->function, 0x04);
  command |= PCI_COMMAND_MEMORY;
  pci_config_write16(device->bus, device->slot, device->function, 0x04,
                     command);
  return true;
}

bool pci_enable_bus_master(const struct pci_device *device) {
  uint16_t command;

  if (device == NULL)
    return false;

  command =
      pci_config_read16(device->bus, device->slot, device->function, 0x04);
  command |= PCI_COMMAND_MEMORY | PCI_COMMAND_BUS_MASTER;
  pci_config_write16(device->bus, device->slot, device->function, 0x04,
                     command);
  return true;
}

void *pci_map_bar(const struct pci_device *device, uint8_t index,
                  size_t *size) {
  uint64_t address;
  uint64_t length;
  void *pointer;

  if (device == NULL || index >= 6)
    return NULL;

  address = device->bar[index];
  length = device->bar_size[index];
  if (address == 0 || length == 0)
    return NULL;
  if ((address & PCI_BAR_TYPE_IO) != 0)
    return NULL;

  pointer = mmio_map(address, (size_t)length);
  if (pointer != NULL && size != NULL)
    *size = (size_t)length;
  return pointer;
}

static uint8_t find_capability(const struct pci_device *device, uint8_t id) {
  uint16_t status;
  uint8_t pointer;
  int depth;

  if (device == NULL)
    return 0;

  status = pci_config_read16(device->bus, device->slot, device->function, 0x06);
  if ((status & (1u << 4)) == 0)
    return 0;

  pointer =
      pci_config_read8(device->bus, device->slot, device->function, 0x34) &
      0xfc;

  for (depth = 0; depth < 48 && pointer != 0; depth++) {
    uint8_t capability =
        pci_config_read8(device->bus, device->slot, device->function, pointer);

    if (capability == id)
      return pointer;

    pointer = pci_config_read8(device->bus, device->slot, device->function,
                               (uint8_t)(pointer + 1)) &
              0xfc;
  }

  return 0;
}

static bool msi_enable(const struct pci_device *device, uint8_t capability,
                       uint8_t vector) {
  uint16_t control = pci_config_read16(
      device->bus, device->slot, device->function, (uint8_t)(capability + 2));
  bool address_64 = (control & (1u << 7)) != 0;
  uint32_t address = 0xfee00000u | (lapic_id() << 12);

  pci_config_write32(device->bus, device->slot, device->function,
                     (uint8_t)(capability + 4), address);
  if (address_64)
    pci_config_write32(device->bus, device->slot, device->function,
                       (uint8_t)(capability + 8), 0);

  pci_config_write16(device->bus, device->slot, device->function,
                     (uint8_t)(capability + (address_64 ? 12 : 8)),
                     (uint16_t)vector);

  if ((control & (1u << 8)) != 0) {
    pci_config_write32(device->bus, device->slot, device->function,
                       (uint8_t)(capability + (address_64 ? 16 : 12)), 0);
  }

  control &= ~(7u << 1);
  control |= 1u;
  pci_config_write16(device->bus, device->slot, device->function,
                     (uint8_t)(capability + 2), control);
  return true;
}

static bool msix_enable(const struct pci_device *device, uint8_t capability,
                        uint8_t vector) {
  uint16_t control = pci_config_read16(
      device->bus, device->slot, device->function, (uint8_t)(capability + 2));
  uint32_t table = pci_config_read32(
      device->bus, device->slot, device->function, (uint8_t)(capability + 4));
  uint8_t bar_index = (uint8_t)(table & 0x7);
  uint32_t offset = table & ~0x7u;
  uint16_t count = (uint16_t)((control & 0x7ffu) + 1u);
  size_t bar_size = 0;
  volatile uint32_t *entries;
  uint32_t address = 0xfee00000u | (lapic_id() << 12);
  uint16_t index;
  void *bar = pci_map_bar(device, bar_index, &bar_size);

  if (bar == NULL)
    return false;
  if ((uint64_t)offset + (uint64_t)count * 16u > bar_size)
    return false;

  entries = (volatile uint32_t *)((uint8_t *)bar + offset);
  entries[0] = address;
  entries[1] = 0;
  entries[2] = vector;
  entries[3] = 0;
  for (index = 1; index < count; index++)
    entries[index * 4 + 3] = 1;

  control &= ~(1u << 14);
  control |= (1u << 15);
  pci_config_write16(device->bus, device->slot, device->function,
                     (uint8_t)(capability + 2), control);
  return true;
}

bool pci_msi_enable(const struct pci_device *device, uint8_t vector) {
  uint16_t command;
  uint8_t capability;

  if (device == NULL || !lapic_available())
    return false;

  command =
      pci_config_read16(device->bus, device->slot, device->function, 0x04);
  command |= 1u << 10;
  pci_config_write16(device->bus, device->slot, device->function, 0x04,
                     command);

  capability = find_capability(device, 0x11);
  if (capability != 0 && msix_enable(device, capability, vector))
    return true;

  capability = find_capability(device, 0x05);
  if (capability != 0 && msi_enable(device, capability, vector))
    return true;

  return false;
}
