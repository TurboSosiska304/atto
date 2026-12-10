/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/boot.h>

#include <stdbool.h>
#include <stdint.h>

#define ACPI_MAX_CPUS 16
#define ACPI_MAX_IOAPICS 4
#define ACPI_MAX_ISO 16

struct acpi_cpu_info {
  uint32_t apic_id;
  uint32_t processor_id;
  bool enabled;
  bool bsp;
};

struct acpi_ioapic_info {
  uint32_t id;
  uint32_t address;
  uint32_t gsi_base;
};

struct acpi_iso_info {
  uint8_t bus;
  uint8_t source;
  uint32_t gsi;
  uint16_t flags;
};

struct acpi_info {
  bool valid;
  uint32_t lapic_address;
  uint32_t cpu_count;
  uint32_t ioapic_count;
  uint32_t iso_count;
  struct acpi_cpu_info cpus[ACPI_MAX_CPUS];
  struct acpi_ioapic_info ioapics[ACPI_MAX_IOAPICS];
  struct acpi_iso_info isos[ACPI_MAX_ISO];
};

struct acpi_i2c_hid_info {
  bool found;
  bool method_backed;
  char acpi_path[96];
  char controller_path[96];
  char hid[16];
  uint16_t i2c_address;
  uint32_t i2c_speed;
  uint16_t hid_desc_reg;
  uint64_t controller_mmio;
  uint32_t controller_mmio_len;
  uint32_t controller_irq;
  bool controller_has_irq;
};

bool acpi_parse(const struct boot_info *boot, struct acpi_info *out);

/*
 * Return the resolved I2C HID touchpad discovered during ACPI AML walk.
 * Returns true when a PNP0C50 device with a usable static _CRS and a
 * controller with static MMIO _CRS was found.  If a candidate was found
 * but its _CRS is method-backed, returns false and sets method_backed.
 */
bool acpi_get_i2c_hid_touchpad(struct acpi_i2c_hid_info *out);
