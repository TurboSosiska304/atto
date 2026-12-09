/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static inline uint64_t acpi_power_pick_u64(uint32_t lo, uint64_t x64,
                                           bool has_x64) {
  if (has_x64 && x64 != 0)
    return x64;
  return (uint64_t)lo;
}

static inline bool acpi_power_hid_eq(const char *a, const char *b) {
  size_t i = 0;

  if (a == NULL || b == NULL)
    return false;
  while (a[i] != '\0' && b[i] != '\0') {
    if (a[i] != b[i])
      return false;
    i++;
  }
  return a[i] == b[i];
}

/*
 * Classify a device by HID/CID. Returns a static string kind name, or NULL
 * when the device is not in the power-management surface.
 */
static inline const char *acpi_power_classify(const char *hid,
                                              const char *cid) {
  const char *ids[2];
  size_t n = 0;
  size_t i;

  if (hid != NULL && hid[0] != '\0')
    ids[n++] = hid;
  if (cid != NULL && cid[0] != '\0')
    ids[n++] = cid;

  for (i = 0; i < n; i++) {
    const char *id = ids[i];

    if (acpi_power_hid_eq(id, "ACPI0003"))
      return "ac-adapter";
    if (acpi_power_hid_eq(id, "PNP0C0A"))
      return "battery";
    if (acpi_power_hid_eq(id, "PNP0C0D"))
      return "lid";
    if (acpi_power_hid_eq(id, "PNP0C0C"))
      return "power-button";
    if (acpi_power_hid_eq(id, "PNP0C0E"))
      return "sleep-button";
    if (acpi_power_hid_eq(id, "PNP0C09"))
      return "ec";
    if (acpi_power_hid_eq(id, "PNP0C0B"))
      return "fan";
    if (acpi_power_hid_eq(id, "LNXTHERM") || acpi_power_hid_eq(id, "ACPI000E"))
      return "thermal";
  }
  return NULL;
}

static inline bool acpi_power_s3_possible(const void *fadt_valid,
                                          uint32_t pm1a_cnt_blk,
                                          uint64_t x_pm1a_cnt_blk,
                                          bool has_x_pm1a_cnt,
                                          uint8_t pm1_cnt_len) {
  uint64_t cnt;

  if (fadt_valid == NULL)
    return false;
  cnt = acpi_power_pick_u64(pm1a_cnt_blk, x_pm1a_cnt_blk, has_x_pm1a_cnt);
  /* S3 requires PM1 control block; SLP_TYP values come from \_S3 in DSDT
   * (AML method). We can only report "possible if \_S3 exists" later. */
  return cnt != 0 && pm1_cnt_len >= 2;
}
