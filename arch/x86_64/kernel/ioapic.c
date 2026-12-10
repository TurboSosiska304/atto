/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi.h>
#include <atto/ioapic.h>
#include <atto/irq.h>
#include <atto/lapic.h>
#include <atto/mmio.h>
#include <atto/printk.h>
#include <atto/spinlock.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define IOAPIC_REG_ID 0x00U
#define IOAPIC_REG_VER 0x01U
#define IOAPIC_REG_REDTBL 0x10U

#define IOAPIC_REDIR_MASK (1U << 16)
#define IOAPIC_REDIR_LEVEL (1U << 15)
#define IOAPIC_REDIR_ACTIVE_LOW (1U << 13)
#define IOAPIC_REDIR_PHYSICAL (0U << 11)
#define IOAPIC_REDIR_FIXED (0U << 8)

#define ISA_BUS 0U
#define ISO_POLARITY_MASK 0x3U
#define ISO_POLARITY_LOW 0x3U
#define ISO_TRIGGER_MASK 0xcU
#define ISO_TRIGGER_LEVEL 0xcU

struct ioapic {
  volatile uint32_t *regs;
  uint32_t gsi_base;
  uint32_t gsi_count;
  uint32_t id;
};

static struct ioapic ioapics[ACPI_MAX_IOAPICS];
static struct acpi_iso_info isos[ACPI_MAX_ISO];
static uint32_t ioapic_count;
static uint32_t iso_count;
static bool ioapic_ready;
static struct spinlock ioapic_lock = SPINLOCK_INIT("ioapic");

static uint32_t ioapic_read(struct ioapic *apic, uint32_t reg) {
  apic->regs[0] = reg;
  return apic->regs[4];
}

static void ioapic_write(struct ioapic *apic, uint32_t reg, uint32_t value) {
  apic->regs[0] = reg;
  apic->regs[4] = value;
}

static struct ioapic *ioapic_for_gsi(uint32_t gsi) {
  uint32_t i;

  for (i = 0; i < ioapic_count; i++) {
    struct ioapic *apic = &ioapics[i];

    if (gsi >= apic->gsi_base && gsi < apic->gsi_base + apic->gsi_count)
      return apic;
  }
  return NULL;
}

static void ioapic_write_redir(struct ioapic *apic, uint32_t gsi, uint32_t low,
                               uint32_t high) {
  uint32_t index = gsi - apic->gsi_base;
  uint32_t reg = IOAPIC_REG_REDTBL + index * 2U;

  ioapic_write(apic, reg, low | IOAPIC_REDIR_MASK);
  ioapic_write(apic, reg + 1U, high);
  ioapic_write(apic, reg, low);
}

static const struct acpi_iso_info *find_iso(uint8_t isa_irq) {
  uint32_t i;

  for (i = 0; i < iso_count; i++) {
    if (isos[i].bus == ISA_BUS && isos[i].source == isa_irq)
      return &isos[i];
  }
  return NULL;
}

bool ioapic_init(const struct boot_info *boot) {
  struct acpi_info acpi;
  uint32_t i;

  if (ioapic_ready)
    return true;
  if (boot == NULL)
    return false;
  if (!acpi_parse(boot, &acpi) || acpi.ioapic_count == 0)
    return false;

  iso_count = acpi.iso_count;
  for (i = 0; i < iso_count; i++)
    isos[i] = acpi.isos[i];

  for (i = 0; i < acpi.ioapic_count && ioapic_count < ACPI_MAX_IOAPICS; i++) {
    const struct acpi_ioapic_info *info = &acpi.ioapics[i];
    struct ioapic *apic = &ioapics[ioapic_count];
    volatile uint32_t *regs;
    uint32_t ver;
    uint32_t max_redir;

    regs = (volatile uint32_t *)mmio_map(info->address, 0x20);
    if (regs == NULL) {
      printk("atto: ioapic%u map failed addr=%p\n", (unsigned int)info->id,
             (void *)(uintptr_t)info->address);
      continue;
    }

    apic->regs = regs;
    apic->id = info->id;
    apic->gsi_base = info->gsi_base;
    ver = ioapic_read(apic, IOAPIC_REG_VER);
    max_redir = (ver >> 16) & 0xffU;
    apic->gsi_count = max_redir + 1U;
    printk("atto: ioapic id=%u addr=%p gsi=%u-%u\n", (unsigned int)apic->id,
           (void *)(uintptr_t)info->address, (unsigned int)apic->gsi_base,
           (unsigned int)(apic->gsi_base + apic->gsi_count - 1U));
    ioapic_count++;
  }

  ioapic_ready = ioapic_count > 0;
  return ioapic_ready;
}

bool ioapic_available(void) {
  return ioapic_ready;
}

int ioapic_route_gsi(uint32_t gsi, bool level, bool active_low,
                     void (*handler)(void *), void *context) {
  struct ioapic *apic;
  uint32_t low;
  uint32_t high;
  int vector;
  uint64_t flags;

  if (!ioapic_ready || handler == NULL)
    return -1;

  apic = ioapic_for_gsi(gsi);
  if (apic == NULL) {
    printk("atto: ioapic no route for gsi=%u\n", (unsigned int)gsi);
    return -1;
  }

  vector = irq_alloc(handler, context);
  if (vector < 0)
    return -1;

  low = (uint32_t)vector | IOAPIC_REDIR_FIXED | IOAPIC_REDIR_PHYSICAL;
  if (active_low)
    low |= IOAPIC_REDIR_ACTIVE_LOW;
  if (level)
    low |= IOAPIC_REDIR_LEVEL;
  high = lapic_id() << 24;

  flags = spin_lock_irqsave(&ioapic_lock);
  ioapic_write_redir(apic, gsi, low, high);
  spin_unlock_irqrestore(&ioapic_lock, flags);

  printk("atto: ioapic gsi=%u vec=%d %s %s\n", (unsigned int)gsi, vector,
         level ? "level" : "edge", active_low ? "low" : "high");
  return vector;
}

int ioapic_route_isa_irq(uint8_t isa_irq, void (*handler)(void *),
                         void *context) {
  const struct acpi_iso_info *iso;
  struct ioapic *apic;
  uint32_t gsi;
  uint32_t low;
  uint32_t high;
  int vector;
  uint64_t flags;
  bool level = false;
  bool active_low = false;

  if (!ioapic_ready || handler == NULL)
    return -1;

  gsi = isa_irq;
  iso = find_iso(isa_irq);
  if (iso != NULL) {
    gsi = iso->gsi;
    if ((iso->flags & ISO_POLARITY_MASK) == ISO_POLARITY_LOW)
      active_low = true;
    if ((iso->flags & ISO_TRIGGER_MASK) == ISO_TRIGGER_LEVEL)
      level = true;
  }

  apic = ioapic_for_gsi(gsi);
  if (apic == NULL) {
    printk("atto: ioapic no route for isa irq%u gsi=%u\n",
           (unsigned int)isa_irq, (unsigned int)gsi);
    return -1;
  }

  vector = irq_alloc(handler, context);
  if (vector < 0)
    return -1;

  low = (uint32_t)vector | IOAPIC_REDIR_FIXED | IOAPIC_REDIR_PHYSICAL;
  if (active_low)
    low |= IOAPIC_REDIR_ACTIVE_LOW;
  if (level)
    low |= IOAPIC_REDIR_LEVEL;
  high = lapic_id() << 24;

  flags = spin_lock_irqsave(&ioapic_lock);
  ioapic_write_redir(apic, gsi, low, high);
  spin_unlock_irqrestore(&ioapic_lock, flags);

  printk("atto: ioapic isa irq%u -> gsi=%u vec=%d %s %s\n",
         (unsigned int)isa_irq, (unsigned int)gsi, vector,
         level ? "level" : "edge", active_low ? "low" : "high");
  return vector;
}

void ioapic_mask_gsi(uint32_t gsi, bool masked) {
  struct ioapic *apic;
  uint64_t flags;
  uint32_t reg;
  uint32_t low;

  if (!ioapic_ready)
    return;
  apic = ioapic_for_gsi(gsi);
  if (apic == NULL)
    return;

  reg = IOAPIC_REG_REDTBL + (gsi - apic->gsi_base) * 2U;
  flags = spin_lock_irqsave(&ioapic_lock);
  low = ioapic_read(apic, reg);
  if (masked)
    low |= IOAPIC_REDIR_MASK;
  else
    low &= ~IOAPIC_REDIR_MASK;
  ioapic_write(apic, reg, low);
  spin_unlock_irqrestore(&ioapic_lock, flags);
}
