/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi.h>
#include <atto/acpi_ec.h>
#include <atto/acpi_pm.h>
#include <atto/acpi_power.h>
#include <atto/acpi_sci.h>
#include <atto/cpu.h>
#include <atto/io.h>
#include <atto/ioapic.h>
#include <atto/printk.h>
#include <atto/spinlock.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PM1_STS_PWRBTN (1U << 8)
#define PM1_STS_SLPBTN (1U << 9)
#define PM1_STS_RTC (1U << 10)
#define PM1_STS_SCI_EN (1U << 0)
#define PM1_CNT_SCI_EN (1U << 0)
#define PM1_CNT_SLP_EN (1U << 13)

#define SCI_STORM_LIMIT 1024U
#define SCI_SPURIOUS_STORM_LIMIT 256U

static struct acpi_sci_info g_sci;
static struct spinlock g_sci_lock = SPINLOCK_INIT("acpi_sci");

static uint32_t pm_read(uint32_t port, uint8_t width) {
  if (port == 0)
    return 0;
  if (width >= 4)
    return inl((uint16_t)port);
  if (width >= 2)
    return (uint32_t)inw((uint16_t)port);
  return (uint32_t)inb((uint16_t)port);
}

static void pm_write(uint32_t port, uint8_t width, uint32_t value) {
  if (port == 0)
    return;
  if (width >= 4) {
    outl((uint16_t)port, value);
    return;
  }
  if (width >= 2) {
    outw((uint16_t)port, (uint16_t)value);
    return;
  }
  outb((uint16_t)port, (uint8_t)value);
}

static uint16_t pm1_evt_status_port(void) {
  return (uint16_t)g_sci.pm1a_evt_port;
}

static uint16_t pm1_evt_enable_port(const struct acpi_fadt_info *f) {
  uint16_t half = (uint16_t)(f->pm1_evt_len / 2U);

  return (uint16_t)(g_sci.pm1a_evt_port + half);
}

static uint16_t gpe0_status_port(void) {
  return (uint16_t)g_sci.gpe0_blk;
}

static uint16_t gpe0_enable_port(void) {
  return (uint16_t)(g_sci.gpe0_blk + (g_sci.gpe0_blk_len / 2U));
}

static void acpi_sci_handler(void *ctx) {
  const struct acpi_fadt_info *f = (const struct acpi_fadt_info *)ctx;
  uint32_t pm1_sts = 0;
  uint32_t pm1_en = 0;
  uint32_t pending;
  uint64_t flags;
  bool handled = false;

  flags = spin_lock_irqsave(&g_sci_lock);
  g_sci.sci_count++;

  if (f != NULL && g_sci.pm1a_evt_port != 0 && f->pm1_evt_len >= 4) {
    uint16_t half = (uint16_t)(f->pm1_evt_len / 2U);

    pm1_sts = pm_read(pm1_evt_status_port(), half);
    pm1_en = pm_read(pm1_evt_enable_port(f), half);
    pending = pm1_sts & pm1_en;
    if (pending != 0) {
      handled = true;
      if ((pending & PM1_STS_PWRBTN) != 0)
        acpi_pm_notify_power_button();
      if ((pending & PM1_STS_SLPBTN) != 0)
        printk("atto: acpi sci: sleep button (no suspend trigger)\n");
      if ((pending & PM1_STS_RTC) != 0)
        printk("atto: acpi sci: rtc wake status\n");
      pm_write(pm1_evt_status_port(), half, pending);
    }
  }

  /* GPE0: ack pending bits; dispatch EC query when EC SCI_EVT is set. */
  if (g_sci.gpe0_blk != 0 && g_sci.gpe0_blk_len >= 2) {
    uint16_t half = (uint16_t)(g_sci.gpe0_blk_len / 2U);
    uint16_t i;

    for (i = 0; i < half; i++) {
      uint16_t st_port = (uint16_t)(gpe0_status_port() + i);
      uint16_t en_port = (uint16_t)(gpe0_enable_port() + i);
      uint8_t status = inb(st_port);
      uint8_t enable = inb(en_port);
      uint8_t pend = (uint8_t)(status & enable);
      uint8_t bit;

      if (pend == 0)
        continue;
      handled = true;
      g_sci.last_gpe_status0 = status;
      for (bit = 0; bit < 8; bit++) {
        if ((pend & (uint8_t)(1U << bit)) == 0)
          continue;
        g_sci.gpe_count++;
        printk("atto: acpi sci: gpe0 bit %u fired\n",
               (unsigned int)(i * 8U + bit));
        if (acpi_ec_ready()) {
          acpi_ec_gpe_handler();
        }
      }
      outb(st_port, pend);
    }
  }

  if (!handled) {
    g_sci.spurious_count++;
    if (g_sci.spurious_count >= SCI_SPURIOUS_STORM_LIMIT &&
        g_sci.storm_count == 0) {
      g_sci.storm_count = g_sci.spurious_count;
      printk("atto: acpi sci: spurious storm, masking gsi=%u\n",
             (unsigned int)g_sci.sci_gsi);
      if (g_sci.sci_installed)
        ioapic_mask_gsi(g_sci.sci_gsi, true);
    }
  } else {
    g_sci.spurious_count = 0;
  }

  spin_unlock_irqrestore(&g_sci_lock, flags);
}

static bool acpi_enable_mode(const struct acpi_fadt_info *f) {
  uint32_t i;

  if (f == NULL)
    return false;
  if (f->smi_cmd_port == 0 || f->acpi_enable == 0) {
    printk("atto: acpi sci: smi_cmd/acpi_enable not present\n");
    return false;
  }
  if (g_sci.pm1a_cnt_port == 0 || f->pm1_cnt_len < 2) {
    printk("atto: acpi sci: pm1a_cnt unavailable\n");
    return false;
  }

  /* Already enabled? */
  if ((pm_read((uint16_t)g_sci.pm1a_cnt_port, 2) & PM1_CNT_SCI_EN) != 0) {
    printk("atto: acpi sci: ACPI mode already enabled\n");
    g_sci.acpi_mode = true;
    return true;
  }

  printk("atto: acpi sci: enabling ACPI mode (smi=0x%x cmd=0x%x)\n",
         (unsigned int)f->smi_cmd_port, (unsigned int)f->acpi_enable);
  outb((uint16_t)f->smi_cmd_port, f->acpi_enable);

  for (i = 0; i < 1000000U; i++) {
    if ((pm_read((uint16_t)g_sci.pm1a_cnt_port, 2) & PM1_CNT_SCI_EN) != 0) {
      g_sci.acpi_mode = true;
      printk("atto: acpi sci: ACPI mode enabled\n");
      return true;
    }
    cpu_relax();
  }

  printk("atto: acpi sci: ACPI mode enable timeout\n");
  return false;
}

bool acpi_sci_init(void) {
  const struct acpi_power_info *pi = acpi_power_get();
  const struct acpi_fadt_info *f;
  int vec;

  if (g_sci.enabled)
    return g_sci.sci_installed;
  if (pi == NULL || !pi->fadt.valid) {
    printk("atto: acpi sci: no FADT\n");
    return false;
  }
  f = &pi->fadt;
  g_sci.enabled = true;
  g_sci.sci_gsi = f->sci_int;
  g_sci.pm1a_evt_port = (uint32_t)acpi_power_pick_u64(
      f->pm1a_evt_blk, f->x_pm1a_evt_blk, f->has_x_pm1a_evt);
  g_sci.pm1a_cnt_port = (uint32_t)acpi_power_pick_u64(
      f->pm1a_cnt_blk, f->x_pm1a_cnt_blk, f->has_x_pm1a_cnt);
  g_sci.gpe0_blk =
      (uint32_t)acpi_power_pick_u64(f->gpe0_blk, f->x_gpe0_blk, f->has_x_gpe0);
  g_sci.gpe0_blk_len = f->gpe0_blk_len;

  printk(
      "atto: acpi sci: gsi=%u pm1a_evt=0x%x pm1a_cnt=0x%x gpe0=0x%x len=%u\n",
      (unsigned int)g_sci.sci_gsi, (unsigned int)g_sci.pm1a_evt_port,
      (unsigned int)g_sci.pm1a_cnt_port, (unsigned int)g_sci.gpe0_blk,
      (unsigned int)g_sci.gpe0_blk_len);

  if (!acpi_enable_mode(f)) {
    /* Continue: on QEMU ACPI mode may already be active or not needed. */
    printk("atto: acpi sci: continuing without confirmed ACPI mode\n");
  }

  /* Clear pending PM1 status before enabling. */
  if (g_sci.pm1a_evt_port != 0 && f->pm1_evt_len >= 4) {
    uint16_t half = (uint16_t)(f->pm1_evt_len / 2U);
    uint32_t sts = pm_read(pm1_evt_status_port(), half);

    if (sts != 0)
      pm_write(pm1_evt_status_port(), half, sts);
    /* Disable PM1 enables for now (no suspend/wake handlers). */
    pm_write(pm1_evt_enable_port(f), half, 0);
  }

  /* Clear pending GPE0 status; preserve firmware-enabled GPEs and log them.
   * We do not guess which GPE is the EC GPE without _GPE. */
  if (g_sci.gpe0_blk != 0 && g_sci.gpe0_blk_len >= 2) {
    uint16_t half = (uint16_t)(g_sci.gpe0_blk_len / 2U);
    uint16_t j;

    for (j = 0; j < half; j++) {
      uint8_t st = inb((uint16_t)(gpe0_status_port() + j));
      uint8_t en = inb((uint16_t)(gpe0_enable_port() + j));

      if (en != 0)
        printk("atto: acpi sci: gpe0 enabled[%u]=0x%x (firmware)\n",
               (unsigned int)j, (unsigned int)en);
      if (st != 0) {
        printk("atto: acpi sci: gpe0 pending[%u]=0x%x (clearing)\n",
               (unsigned int)j, (unsigned int)st);
        outb((uint16_t)(gpe0_status_port() + j), st);
      }
    }
  }

  if (!ioapic_available()) {
    printk("atto: acpi sci: no ioapic, cannot install SCI handler\n");
    return false;
  }

  /* SCI is level, active-low per ACPI spec. Route as ISA IRQ if < 16
   * so MADT ISO override applies; otherwise route GSI directly. */
  if (g_sci.sci_gsi < 16)
    vec = ioapic_route_isa_irq((uint8_t)g_sci.sci_gsi, acpi_sci_handler,
                               (void *)f);
  else
    vec = ioapic_route_gsi(g_sci.sci_gsi, true, true, acpi_sci_handler,
                           (void *)f);
  if (vec < 0) {
    printk("atto: acpi sci: failed to route SCI GSI %u\n",
           (unsigned int)g_sci.sci_gsi);
    return false;
  }

  g_sci.sci_vector = vec;
  g_sci.sci_installed = true;
  printk("atto: acpi sci: handler installed vec=%d\n", vec);
  return true;
}

const struct acpi_sci_info *acpi_sci_get(void) {
  return &g_sci;
}

void acpi_sci_mask_gpe(uint8_t gpe, bool masked) {
  uint16_t half;
  uint16_t reg;
  uint8_t bit;
  uint8_t val;
  uint64_t flags;

  if (g_sci.gpe0_blk == 0 || g_sci.gpe0_blk_len < 2)
    return;
  half = (uint16_t)(g_sci.gpe0_blk_len / 2U);
  if (gpe / 8U >= half)
    return;
  reg = (uint16_t)(gpe0_enable_port() + (gpe / 8U));
  bit = (uint8_t)(1U << (gpe % 8U));
  flags = spin_lock_irqsave(&g_sci_lock);
  val = inb(reg);
  if (masked)
    val = (uint8_t)(val & (uint8_t)~bit);
  else
    val = (uint8_t)(val | bit);
  outb(reg, val);
  spin_unlock_irqrestore(&g_sci_lock, flags);
}
