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

bool acpi_parse(const struct boot_info *boot, struct acpi_info *out);
