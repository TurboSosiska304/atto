/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi.h>
#include <atto/acpi_ec.h>
#include <atto/acpi_pm.h>
#include <atto/acpi_power.h>
#include <atto/acpi_sci.h>
#include <atto/ioapic.h>
#include <atto/lapic.h>
#include <atto/pci.h>
#include <atto/printk.h>
#include <atto/spinlock.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ACPI_PM_MAX_HOOKS 8
#define ACPI_PM_MAX_PCI_SNAP 16

struct pci_snap {
  bool used;
  uint8_t bus;
  uint8_t slot;
  uint8_t function;
  uint32_t dwords[64];
};

static struct acpi_pm_info g_pm;
static struct acpi_pm_hook g_hooks[ACPI_PM_MAX_HOOKS];
static struct spinlock g_pm_lock = SPINLOCK_INIT("acpi_pm");
static uint32_t g_saved_lapic_timer_count;
static bool g_lapic_saved;
static struct pci_snap g_pci_snaps[ACPI_PM_MAX_PCI_SNAP];

static bool pm_save_lapic(void *ctx) {
  (void)ctx;
  g_saved_lapic_timer_count = lapic_timer_initial_count();
  g_lapic_saved = true;
  printk("atto: acpi pm: saved lapic timer count=%u\n",
         (unsigned int)g_saved_lapic_timer_count);
  return g_saved_lapic_timer_count != 0;
}

static bool pm_restore_lapic(void *ctx) {
  (void)ctx;
  if (!g_lapic_saved || g_saved_lapic_timer_count == 0) {
    printk("atto: acpi pm: lapic timer restore skipped (no saved count)\n");
    return false;
  }
  lapic_timer_start(g_saved_lapic_timer_count);
  printk("atto: acpi pm: restored lapic timer count=%u\n",
         (unsigned int)g_saved_lapic_timer_count);
  return true;
}

static bool pm_save_ioapic(void *ctx) {
  (void)ctx;
  /* IOAPIC redirection snapshot/restore is not yet exposed as an API.
   * Register the hook so the dependency is explicit. */
  printk("atto: acpi pm: ioapic redir snapshot not implemented\n");
  return false;
}

static bool pm_restore_ioapic(void *ctx) {
  (void)ctx;
  printk("atto: acpi pm: ioapic redir restore not implemented\n");
  return false;
}

static bool pm_save_pci(void *ctx) {
  uint32_t count;
  uint32_t i;
  uint32_t saved = 0;

  (void)ctx;
  count = pci_device_count();
  for (i = 0; i < count && saved < ACPI_PM_MAX_PCI_SNAP; i++) {
    const struct pci_device *dev = pci_get_device(i);
    uint32_t d;

    if (dev == NULL)
      continue;
    g_pci_snaps[saved].used = true;
    g_pci_snaps[saved].bus = dev->bus;
    g_pci_snaps[saved].slot = dev->slot;
    g_pci_snaps[saved].function = dev->function;
    for (d = 0; d < 64; d++) {
      g_pci_snaps[saved].dwords[d] = pci_config_read32(
          dev->bus, dev->slot, dev->function, (uint8_t)(d * 4U));
    }
    saved++;
  }
  printk("atto: acpi pm: saved pci config snapshots=%u\n", (unsigned int)saved);
  return saved > 0;
}

static bool pm_restore_pci(void *ctx) {
  uint32_t i;
  uint32_t restored = 0;

  (void)ctx;
  for (i = 0; i < ACPI_PM_MAX_PCI_SNAP; i++) {
    uint32_t d;

    if (!g_pci_snaps[i].used)
      continue;
    for (d = 0; d < 64; d++) {
      pci_config_write32(g_pci_snaps[i].bus, g_pci_snaps[i].slot,
                         g_pci_snaps[i].function, (uint8_t)(d * 4U),
                         g_pci_snaps[i].dwords[d]);
    }
    restored++;
  }
  printk("atto: acpi pm: restored pci config snapshots=%u\n",
         (unsigned int)restored);
  return restored > 0;
}

int acpi_pm_register_hook(const struct acpi_pm_hook *hook) {
  uint64_t flags;
  size_t i;

  if (hook == NULL || hook->name == NULL)
    return -1;
  flags = spin_lock_irqsave(&g_pm_lock);
  for (i = 0; i < ACPI_PM_MAX_HOOKS; i++) {
    if (g_hooks[i].registered)
      continue;
    g_hooks[i] = *hook;
    g_hooks[i].registered = true;
    g_pm.hook_count++;
    spin_unlock_irqrestore(&g_pm_lock, flags);
    return 0;
  }
  spin_unlock_irqrestore(&g_pm_lock, flags);
  return -1;
}

static void pm_log_battery_ac(void);

bool acpi_pm_init(void) {
  const struct acpi_power_info *pi = acpi_power_get();
  const struct acpi_fadt_info *f;
  struct acpi_pm_hook hook;

  if (pi == NULL || !pi->fadt.valid) {
    printk("atto: acpi pm: no FADT\n");
    return false;
  }
  f = &pi->fadt;
  g_pm.ec_ready = acpi_ec_ready();
  g_pm.pm1a_cnt_valid = acpi_power_pick_u64(f->pm1a_cnt_blk, f->x_pm1a_cnt_blk,
                                            f->has_x_pm1a_cnt) != 0 &&
                        f->pm1_cnt_len >= 2;
  g_pm.pm1b_cnt_valid = acpi_power_pick_u64(f->pm1b_cnt_blk, f->x_pm1b_cnt_blk,
                                            f->has_x_pm1b_cnt) != 0 &&
                        f->pm1_cnt_len >= 2;
  g_pm.s3_slp_typ_known = false;
  g_pm.s3_supported = false;
  g_pm.can_enter_s3 = false;

  hook.name = "lapic";
  hook.save = pm_save_lapic;
  hook.restore = pm_restore_lapic;
  hook.ctx = NULL;
  hook.registered = false;
  hook.saved = false;
  (void)acpi_pm_register_hook(&hook);

  hook.name = "ioapic";
  hook.save = pm_save_ioapic;
  hook.restore = pm_restore_ioapic;
  hook.ctx = NULL;
  hook.registered = false;
  hook.saved = false;
  (void)acpi_pm_register_hook(&hook);

  hook.name = "pci";
  hook.save = pm_save_pci;
  hook.restore = pm_restore_pci;
  hook.ctx = NULL;
  hook.registered = false;
  hook.saved = false;
  (void)acpi_pm_register_hook(&hook);

  g_pm.hooks_ready = (g_pm.hook_count >= 3);
  g_pm.lid_state = ACPI_LID_UNKNOWN;
  g_pm.lid_source_known = false;
  g_pm.power_button_source_known = (f->sci_int != 0);
  printk("atto: acpi pm: hooks registered=%u\n", (unsigned int)g_pm.hook_count);
  printk("atto: acpi pm: s3 refused (\\_S3 SLP_TYP unknown; no AML exec)\n");
  if (!g_pm.lid_source_known)
    printk("atto: acpi pm: lid state unknown (no _LID eval, no EC GPE/GPIO)\n");
  if (g_pm.power_button_source_known)
    printk(
        "atto: acpi pm: power button via SCI/PM1_STS (debounce: event log)\n");
  else
    printk("atto: acpi pm: power button source unknown\n");
  pm_log_battery_ac();
  return true;
}

const struct acpi_pm_info *acpi_pm_get(void) {
  return &g_pm;
}

static void pm_log_battery_ac(void) {
  const struct acpi_power_info *pi = acpi_power_get();
  size_t i;

  if (pi == NULL)
    return;
  for (i = 0; i < pi->device_count; i++) {
    const struct acpi_power_device *d = &pi->devices[i];

    if (d->kind == NULL)
      continue;
    if (!acpi_power_hid_eq(d->kind, "battery") &&
        !acpi_power_hid_eq(d->kind, "ac-adapter"))
      continue;
    printk("atto: power %s path=%s sta=%s\n", d->kind, d->path,
           d->has_sta
               ? (d->sta != 0 ? "present-static" : "absent-static")
               : (d->sta_method ? "method-backed, not executed" : "unknown"));
    if (acpi_ec_ready()) {
      uint8_t v0 = 0;
      uint8_t v1 = 0;
      bool r0 = acpi_ec_read(0x00, &v0);
      bool r1 = acpi_ec_read(0x01, &v1);

      printk("atto: power %s ec_raw[0]=%s0x%x [1]=%s0x%x "
             "(vendor-specific, not interpreted)\n",
             d->kind, r0 ? "" : "err:", (unsigned int)v0,
             r1 ? "" : "err:", (unsigned int)v1);
    } else {
      printk("atto: power %s: no EC raw bytes (EC not ready)\n", d->kind);
    }
  }
}

static uint32_t g_last_power_button_sci;

void acpi_pm_notify_power_button(void) {
  const struct acpi_sci_info *sci = acpi_sci_get();
  uint32_t now = (sci != NULL) ? sci->sci_count : g_pm.power_button_events;

  if (g_pm.power_button_events != 0 && (now - g_last_power_button_sci) < 8U) {
    printk("atto: acpi pm: power button debounce (ignored)\n");
    return;
  }
  g_last_power_button_sci = now;
  g_pm.power_button_events++;
  printk("atto: acpi pm: power button event #%u (debounced)\n",
         (unsigned int)g_pm.power_button_events);
}

void acpi_pm_notify_lid(bool closed) {
  enum acpi_lid_state next = closed ? ACPI_LID_CLOSED : ACPI_LID_OPEN;

  if (g_pm.lid_state == next)
    return;
  g_pm.lid_state = next;
  g_pm.lid_events++;
  printk("atto: acpi pm: lid %s event #%u (debounced)\n",
         closed ? "closed" : "open", (unsigned int)g_pm.lid_events);
}

int acpi_pm_suspend_s3(void) {
  const struct acpi_sci_info *sci = acpi_sci_get();
  size_t i;

  if (!g_pm.pm1a_cnt_valid) {
    printk("atto: acpi pm: suspend refused: PM1a_CNT invalid\n");
    return -1;
  }
  if (!g_pm.pm1b_cnt_valid) {
    /* PM1b may be absent; log but do not hard-fail only on it. */
    printk("atto: acpi pm: note: PM1b_CNT not present\n");
  }
  if (!g_pm.ec_ready) {
    printk("atto: acpi pm: suspend refused: EC not ready\n");
    return -1;
  }
  if (sci == NULL || !sci->sci_installed) {
    printk("atto: acpi pm: suspend refused: SCI handler not installed\n");
    return -1;
  }
  if (!g_pm.s3_slp_typ_known) {
    printk("atto: acpi pm: suspend refused: \\_S3 SLP_TYP unknown "
           "(needs AML execution)\n");
    return -1;
  }
  if (!g_pm.hooks_ready) {
    printk("atto: acpi pm: suspend refused: restore hooks incomplete\n");
    return -1;
  }

  /* Hooks exist but S3 entry is not implemented until SLP_TYP is known
   * and the full wake/resume path is wired. Do not enter S3. */
  for (i = 0; i < ACPI_PM_MAX_HOOKS; i++) {
    if (!g_hooks[i].registered)
      continue;
    if (g_hooks[i].save == NULL || g_hooks[i].restore == NULL) {
      printk("atto: acpi pm: suspend refused: hook %s missing save/restore\n",
             g_hooks[i].name);
      return -1;
    }
  }

  printk("atto: acpi pm: suspend refused: S3 entry path not armed\n");
  return -1;
}

void acpi_pm_diag(void) {
  const struct acpi_sci_info *sci = acpi_sci_get();
  size_t i;

  printk("atto: power ec ready=%s\n", g_pm.ec_ready ? "yes" : "no");
  printk("atto: power sci installed=%s acpi_mode=%s\n",
         (sci != NULL && sci->sci_installed) ? "yes" : "no",
         (sci != NULL && sci->acpi_mode) ? "yes" : "no");
  printk("atto: power s3 supported=%s slp_typ=%s pm1a_cnt=%s pm1b_cnt=%s\n",
         g_pm.s3_supported ? "yes" : "no",
         g_pm.s3_slp_typ_known ? "known" : "unknown",
         g_pm.pm1a_cnt_valid ? "valid" : "invalid",
         g_pm.pm1b_cnt_valid ? "valid" : "absent");
  printk("atto: power hooks registered=%u ready=%s\n",
         (unsigned int)g_pm.hook_count, g_pm.hooks_ready ? "yes" : "no");
  for (i = 0; i < ACPI_PM_MAX_HOOKS; i++) {
    if (!g_hooks[i].registered)
      continue;
    printk("atto: power hook[%u] %s save=%s restore=%s\n", (unsigned int)i,
           g_hooks[i].name, g_hooks[i].save != NULL ? "yes" : "no",
           g_hooks[i].restore != NULL ? "yes" : "no");
  }
  printk("atto: power lid=%s source=%s events=%u\n",
         g_pm.lid_state == ACPI_LID_OPEN
             ? "open"
             : (g_pm.lid_state == ACPI_LID_CLOSED ? "closed" : "unknown"),
         g_pm.lid_source_known ? "known" : "missing(no _LID/GPE/GPIO)",
         (unsigned int)g_pm.lid_events);
  printk("atto: power button events=%u source=%s\n",
         (unsigned int)g_pm.power_button_events,
         g_pm.power_button_source_known ? "pm1/sci" : "unknown");
  printk("atto: power suspend: refused (blocked by: %s%s%s%s%s)\n",
         !g_pm.ec_ready ? "ec " : "",
         (sci == NULL || !sci->sci_installed) ? "sci " : "",
         !g_pm.s3_slp_typ_known ? "slp_typ " : "",
         !g_pm.pm1a_cnt_valid ? "pm1a_cnt " : "",
         !g_pm.hooks_ready ? "hooks " : "");
}
