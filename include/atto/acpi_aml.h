/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct acpi_aml_walk_stats {
  uint32_t objects;
  uint32_t skipped;
  uint32_t devices;
};

struct acpi_aml_device_info {
  char path[96];
  char hid[16];
  char cid[16];
  char uid[16];
  uint64_t adr;
  uint64_t sta;
  bool has_adr;
  bool has_sta;
  bool hid_method;
  bool cid_method;
  bool uid_method;
  bool adr_method;
  bool sta_method;
  bool crs_method;
  bool crs_static;
  const char *crs; /* "static", "method", or "none" */
};

typedef void (*acpi_aml_device_cb)(void *ctx,
                                   const struct acpi_aml_device_info *info);

/*
 * Walk one AML blob (DSDT/SSDT) and enumerate Device objects.
 *
 * Only Scope/Device structure and static Name(_HID/_CID/_UID/_ADR/_CRS) values
 * are interpreted. Method-backed _HID/_CID/_UID/_ADR/_CRS is reported as
 * method. Unknown opcodes are not executed; objects with a valid PkgLength are
 * skipped, otherwise walking stops at the exact offset.
 *
 * Returns true on a complete walk, false if the blob could not be safely
 * parsed. On failure, *error_offset receives the byte offset.
 */
bool acpi_aml_walk(const uint8_t *aml, size_t len, acpi_aml_device_cb cb,
                   void *ctx, struct acpi_aml_walk_stats *stats,
                   size_t *error_offset);
