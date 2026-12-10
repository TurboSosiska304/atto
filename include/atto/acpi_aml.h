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
  uint32_t scopes;
  uint32_t methods;
  size_t error_offset;
  uint8_t error_bytes[8];
  size_t error_bytes_len;
};

#define ACPI_AML_MAX_CIDS 4
#define ACPI_AML_CRS_MAX 32

struct acpi_aml_crs {
  bool has_mem32;
  uint32_t mem32_base;
  uint32_t mem32_len;
  bool has_irq;
  uint32_t irq;
  bool has_gpio_int;
  uint16_t gpio_int_pin;
  uint8_t gpio_int_flags;
  bool has_gpio_io;
  uint16_t gpio_io_pin;
  bool has_i2c;
  uint16_t i2c_address;
  uint32_t i2c_speed;
  uint8_t i2c_addr_mode; /* 0=7-bit, 1=10-bit */
};

struct acpi_aml_device_info {
  char path[96];
  char hid[16];
  char cid[16];
  char cids[ACPI_AML_MAX_CIDS][16];
  uint8_t cid_count;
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
  uint8_t crs_data[ACPI_AML_CRS_MAX];
  uint8_t crs_len;
  const char *crs; /* "static", "method", or "none" */
  struct acpi_aml_crs crs_res;
};

typedef void (*acpi_aml_device_cb)(void *ctx,
                                   const struct acpi_aml_device_info *info);

/*
 * Walk one AML blob (DSDT/SSDT) and enumerate Device objects.
 *
 * Only Scope/Device structure and static Name(_HID/_CID/_UID/_ADR/_CRS) values
 * are interpreted. Method-backed _CRS is reported as method. Unknown opcodes
 * are not executed; objects with a valid PkgLength are skipped, otherwise
 * walking stops at the exact offset.
 *
 * Returns true on a complete walk, false if the blob could not be safely
 * parsed. On failure, stats->error_offset/error_bytes describe the stop point.
 */
bool acpi_aml_walk(const uint8_t *aml, size_t len, acpi_aml_device_cb cb,
                   void *ctx, struct acpi_aml_walk_stats *stats);

/*
 * Decode a static AML _CRS resource template buffer.
 *
 * Recognizes Memory32Fixed (0x86), Extended Interrupt (0x89),
 * GpioInt/GpioIo (0x8C/0x8D) and I2CSerialBusV2 (0x8E). Unknown
 * descriptors are skipped by their declared length. Returns true when
 * parsing reaches a valid end tag or buffer end without overrun.
 */
bool acpi_aml_decode_crs(const uint8_t *buf, size_t len,
                         struct acpi_aml_crs *out);
