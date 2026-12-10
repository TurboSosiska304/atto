/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum acpi_pm_hook_kind {
  ACPI_PM_HOOK_LAPIC = 0,
  ACPI_PM_HOOK_IOAPIC,
  ACPI_PM_HOOK_PCI,
  ACPI_PM_HOOK_MAX
};

struct acpi_pm_hook {
  const char *name;
  bool (*save)(void *ctx);
  bool (*restore)(void *ctx);
  void *ctx;
  bool registered;
  bool saved;
};

struct acpi_pm_info {
  bool s3_supported;
  bool s3_slp_typ_known;
  uint8_t s3_slp_typ_a;
  uint8_t s3_slp_typ_b;
  bool ec_ready;
  bool pm1a_cnt_valid;
  bool pm1b_cnt_valid;
  bool hooks_ready;
  bool can_enter_s3;
  size_t hook_count;
};

bool acpi_pm_init(void);
const struct acpi_pm_info *acpi_pm_get(void);
int acpi_pm_register_hook(const struct acpi_pm_hook *hook);
int acpi_pm_suspend_s3(void);
void acpi_pm_diag(void);
