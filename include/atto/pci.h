/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PCI_MAX_DEVICES 64

struct pci_device {
  uint8_t bus;
  uint8_t slot;
  uint8_t function;
  uint16_t vendor_id;
  uint16_t device_id;
  uint8_t class_code;
  uint8_t subclass;
  uint8_t prog_if;
  uint8_t revision;
  uint8_t header_type;
  uint8_t irq_line;
  uint8_t irq_pin;
  uint64_t bar[6];
  uint64_t bar_size[6];
};

/** Enumerate PCI devices on the legacy configuration mechanism. */
bool pci_init(void);

uint32_t pci_config_read32(uint8_t bus, uint8_t slot, uint8_t function,
                           uint8_t offset);
void pci_config_write32(uint8_t bus, uint8_t slot, uint8_t function,
                        uint8_t offset, uint32_t value);

uint32_t pci_device_count(void);
const struct pci_device *pci_get_device(uint32_t index);
const struct pci_device *pci_find_class(uint8_t class_code, uint8_t subclass,
                                        uint8_t prog_if);

bool pci_enable_memory(const struct pci_device *device);
bool pci_enable_bus_master(const struct pci_device *device);

/**
 * Map a memory BAR into the kernel address space.
 *
 * \param device enumerated device
 * \param index BAR index (0-5)
 * \param size receives the BAR size, may be NULL
 *
 * \returns a kernel pointer to the BAR, or NULL for an I/O or empty BAR
 */
void *pci_map_bar(const struct pci_device *device, uint8_t index, size_t *size);

/**
 * Enable MSI or MSI-X for a device and route it to a LAPIC vector.
 *
 * The caller must allocate the vector with irq_alloc() and register a
 * handler before calling this function. INTx is disabled when MSI is
 * programmed.
 *
 * \returns true if MSI or MSI-X was enabled
 */
bool pci_msi_enable(const struct pci_device *device, uint8_t vector);
