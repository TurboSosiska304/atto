/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/string.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct rsdp {
  char signature[8];
  uint8_t checksum;
  char oem_id[6];
  uint8_t revision;
  uint32_t rsdt_address;
  uint32_t length;
  uint64_t xsdt_address;
  uint8_t extended_checksum;
  uint8_t reserved[3];
} __attribute__((packed));

struct acpi_sdt_header {
  char signature[4];
  uint32_t length;
  uint8_t revision;
  uint8_t checksum;
  char oem_id[6];
  char oem_table_id[8];
  uint32_t oem_revision;
  uint32_t creator_id;
  uint32_t creator_revision;
} __attribute__((packed));

struct madt {
  struct acpi_sdt_header header;
  uint32_t lapic_address;
  uint32_t flags;
} __attribute__((packed));

struct madt_entry_header {
  uint8_t type;
  uint8_t length;
} __attribute__((packed));

struct madt_lapic {
  struct madt_entry_header header;
  uint8_t processor_id;
  uint8_t apic_id;
  uint32_t flags;
} __attribute__((packed));

struct madt_ioapic {
  struct madt_entry_header header;
  uint8_t ioapic_id;
  uint8_t reserved;
  uint32_t ioapic_address;
  uint32_t gsi_base;
} __attribute__((packed));

struct madt_iso {
  struct madt_entry_header header;
  uint8_t bus;
  uint8_t source;
  uint32_t gsi;
  uint16_t flags;
} __attribute__((packed));

struct madt_lapic64 {
  struct madt_entry_header header;
  uint16_t reserved;
  uint64_t lapic_address;
} __attribute__((packed));

static uint8_t checksum_sum(const void *data, size_t length) {
  const uint8_t *bytes = data;
  uint8_t sum = 0;
  size_t index;

  for (index = 0; index < length; index++)
    sum = (uint8_t)(sum + bytes[index]);

  return sum;
}

static bool validate_sdt(const struct acpi_sdt_header *header,
                         const char *signature) {
  if (header == NULL)
    return false;
  if (memcmp(header->signature, signature, 4) != 0)
    return false;
  if (header->length < sizeof(*header))
    return false;
  if (checksum_sum(header, header->length) != 0)
    return false;
  return true;
}

static void *phys_to_ptr(uint64_t phys) {
  uint8_t *virt = phys_to_virt(phys);
  uint64_t virt_page = (uint64_t)(uintptr_t)virt & ~(ATTO_PAGE_SIZE - 1ULL);

  if (paging_virt_to_phys(virt_page) == 0) {
    (void)paging_map_page(virt_page, phys & ~(ATTO_PAGE_SIZE - 1ULL),
                          PAGING_WRITABLE | PAGING_NO_EXECUTE);
  }

  return virt;
}

static bool parse_madt(const struct madt *madt, struct acpi_info *out) {
  const uint8_t *ptr = (const uint8_t *)(madt + 1);
  const uint8_t *end = (const uint8_t *)madt + madt->header.length;

  out->lapic_address = madt->lapic_address;

  while (ptr + sizeof(struct madt_entry_header) <= end) {
    const struct madt_entry_header *entry =
        (const struct madt_entry_header *)ptr;

    if (entry->length < sizeof(*entry) || ptr + entry->length > end)
      return false;

    if (entry->type == 0 && entry->length >= sizeof(struct madt_lapic)) {
      const struct madt_lapic *lapic = (const struct madt_lapic *)ptr;

      if ((lapic->flags & 1U) != 0 && out->cpu_count < ACPI_MAX_CPUS) {
        struct acpi_cpu_info *cpu = &out->cpus[out->cpu_count++];

        cpu->apic_id = lapic->apic_id;
        cpu->processor_id = lapic->processor_id;
        cpu->enabled = true;
        cpu->bsp = false;
      }
    } else if (entry->type == 1 &&
               entry->length >= sizeof(struct madt_ioapic)) {
      const struct madt_ioapic *ioapic = (const struct madt_ioapic *)ptr;

      if (out->ioapic_count < ACPI_MAX_IOAPICS) {
        struct acpi_ioapic_info *io = &out->ioapics[out->ioapic_count++];

        io->id = ioapic->ioapic_id;
        io->address = ioapic->ioapic_address;
        io->gsi_base = ioapic->gsi_base;
      }
    } else if (entry->type == 2 && entry->length >= sizeof(struct madt_iso)) {
      const struct madt_iso *iso = (const struct madt_iso *)ptr;

      if (out->iso_count < ACPI_MAX_ISO) {
        struct acpi_iso_info *o = &out->isos[out->iso_count++];

        o->bus = iso->bus;
        o->source = iso->source;
        o->gsi = iso->gsi;
        o->flags = iso->flags;
      }
    } else if (entry->type == 5 &&
               entry->length >= sizeof(struct madt_lapic64)) {
      const struct madt_lapic64 *lapic64 = (const struct madt_lapic64 *)ptr;

      out->lapic_address = (uint32_t)lapic64->lapic_address;
    }

    ptr += entry->length;
  }

  return true;
}

bool acpi_parse(const struct boot_info *boot, struct acpi_info *out) {
  const struct rsdp *rsdp;
  const struct acpi_sdt_header *sdt;
  const struct madt *madt;
  size_t entries;
  size_t index;
  const uint8_t *table_bytes;

  if (out == NULL)
    return false;

  memset(out, 0, sizeof(*out));

  if (boot == NULL || boot->rsdp_address == 0 || !boot->hhdm_available) {
    printk("atto: acpi rsdp unavailable\n");
    return false;
  }

  printk("atto: acpi rsdp=%p\n", (void *)(uintptr_t)boot->rsdp_address);
  if (boot->rsdp_address < 0x100000000ULL)
    rsdp = (const struct rsdp *)phys_to_ptr(boot->rsdp_address);
  else
    rsdp = (const struct rsdp *)(uintptr_t)boot->rsdp_address;
  if (memcmp(rsdp->signature, "RSD PTR ", 8) != 0) {
    printk("atto: acpi bad rsdp signature\n");
    return false;
  }

  if (checksum_sum(rsdp, 20) != 0) {
    printk("atto: acpi bad rsdp checksum\n");
    return false;
  }
  printk("atto: acpi rsdp ok rev=%u\n", (unsigned int)rsdp->revision);

  if (rsdp->revision >= 2 && rsdp->xsdt_address != 0) {
    if (rsdp->length < sizeof(*rsdp) || checksum_sum(rsdp, rsdp->length) != 0) {
      printk("atto: acpi bad rsdp extended checksum\n");
      return false;
    }
    sdt = phys_to_ptr(rsdp->xsdt_address);
    if (!validate_sdt(sdt, "XSDT")) {
      printk("atto: acpi invalid xsdt\n");
      return false;
    }
    entries = (sdt->length - sizeof(*sdt)) / sizeof(uint64_t);
    table_bytes = (const uint8_t *)(sdt + 1);
  } else if (rsdp->rsdt_address != 0) {
    sdt = phys_to_ptr(rsdp->rsdt_address);
    if (!validate_sdt(sdt, "RSDT")) {
      printk("atto: acpi invalid rsdt\n");
      return false;
    }
    entries = (sdt->length - sizeof(*sdt)) / sizeof(uint32_t);
    table_bytes = (const uint8_t *)(sdt + 1);
  } else {
    printk("atto: acpi no sdt\n");
    return false;
  }

  for (index = 0; index < entries; index++) {
    uint64_t phys_addr;
    const struct acpi_sdt_header *header;

    if (rsdp->revision >= 2 && rsdp->xsdt_address != 0) {
      uint64_t value;

      memcpy(&value, table_bytes + index * sizeof(uint64_t), sizeof(value));
      phys_addr = value;
    } else {
      uint32_t value32;

      memcpy(&value32, table_bytes + index * sizeof(uint32_t), sizeof(value32));
      phys_addr = value32;
    }

    header = phys_to_ptr(phys_addr);
    if (!validate_sdt(header, "APIC"))
      continue;

    madt = (const struct madt *)header;
    if (!parse_madt(madt, out)) {
      printk("atto: acpi malformed madt\n");
      return false;
    }

    out->valid = out->cpu_count > 0;
    return out->valid;
  }

  printk("atto: acpi madt not found\n");
  return false;
}
