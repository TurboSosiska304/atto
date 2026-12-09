/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi_aml.h>

#include "test.h"

#include <stdint.h>
#include <string.h>

struct dev_capture {
  struct acpi_aml_device_info devs[8];
  size_t count;
};

static void capture_dev(void *ctx, const struct acpi_aml_device_info *info) {
  struct dev_capture *cap = (struct dev_capture *)ctx;

  if (cap == NULL || info == NULL || cap->count >= 8)
    return;
  cap->devs[cap->count++] = *info;
}

static void test_nested_scope_device_static_hid(void) {
  /*
   * Scope(\_SB_) {
   *   Device(I2C0) { Name(_HID, EISAID("PNP0C50")) Name(_ADR, Zero) }
   *   Device(I2C1) { Name(_HID, "INT344B") Name(_CID, "ACPI0004") }
   * }
   */
  static const uint8_t aml[] = {
      0x10, 0x42, 0x04,             /* ScopeOp, pkglen 66 (2-byte) */
      0x5c, 0x5f, 0x53, 0x42, 0x5f, /* \_SB_ */
      0x5b, 0x82, 0x15,             /* DeviceOp, pkglen 21 */
      0x49, 0x32, 0x43, 0x30,       /* I2C0 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0c, 0x41, 0xd0, 0x0c, 0x50, /* DWordConst EISAID PNP0C50 */
      0x08, 0x5f, 0x41, 0x44, 0x52, /* Name(_ADR) */
      0x00,                         /* Zero */
      0x5b, 0x82, 0x22,             /* DeviceOp, pkglen 34 */
      0x49, 0x32, 0x43, 0x31,       /* I2C1 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0d, 'I',  'N',  'T',  '3',  '4', '4', 'B', 0x00, 0x08,
      0x5f, 0x43, 0x49, 0x44, /* Name(_CID) */
      0x0d, 'A',  'C',  'P',  'I',  '0', '0', '0', '4',  0x00};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 2);
  TEST_ASSERT(strcmp(cap.devs[0].path, "\\_SB_.I2C0") == 0);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "PNP0C50") == 0);
  TEST_ASSERT(cap.devs[0].has_adr);
  TEST_ASSERT(cap.devs[0].adr == 0);
  TEST_ASSERT(strcmp(cap.devs[0].crs, "none") == 0);
  TEST_ASSERT(strcmp(cap.devs[1].path, "\\_SB_.I2C1") == 0);
  TEST_ASSERT(strcmp(cap.devs[1].hid, "INT344B") == 0);
  TEST_ASSERT(strcmp(cap.devs[1].cid, "ACPI0004") == 0);
}

static void test_method_backed_crs_reported(void) {
  static const uint8_t aml[] = {
      0x10, 0x24,                   /* ScopeOp */
      0x5c, 0x5f, 0x53, 0x42, 0x5f, /* \_SB_ */
      0x5b, 0x82, 0x1c,             /* DeviceOp */
      0x54, 0x50, 0x44, 0x30,       /* TPD0 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0d, 'P',  'N',  'P',  '0',  'C',  '5',
      '0',  0x00, 0x14, 0x08,                  /* Method(_CRS, 0) */
      0x5f, 0x43, 0x52, 0x53, 0x00, 0xa4, 0x00 /* Return(Zero) */
  };
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "PNP0C50") == 0);
  TEST_ASSERT(strcmp(cap.devs[0].crs, "method") == 0);
}

static void test_truncated_blob_fails_safely(void) {
  static const uint8_t aml[] = {0x10, 0x20, 0x5c, 0x5f};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(!ok);
}

static void test_unknown_opcode_stops_safely(void) {
  /*
   * Device(XDEV) { 0xCC }
   * 0xCC is not a handled opcode; walker must stop at it and report bytes.
   */
  static const uint8_t aml[] = {0x5b, 0x82, 0x06, 'X', 'D', 'E', 'V', 0xcc};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(!ok);
  TEST_ASSERT(stats.error_offset == 7);
  TEST_ASSERT(stats.error_bytes_len > 0);
  TEST_ASSERT(stats.error_bytes[0] == 0xccU);
}

static void test_static_crs_buffer_reported(void) {
  static const uint8_t aml[] = {
      0x5b, 0x82, 0x1f,             /* DeviceOp, pkglen 31 */
      0x44, 0x45, 0x56, 0x30,       /* DEV0 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0d, 'A',  'C',  'P',  'I',  '0',  '0',  '0',
      '1',  0x00, 0x08, 0x5f, 0x43, 0x52, 0x53, /* Name(_CRS) */
      0x11, 0x05, 0x0a, 0x02, 0x79, 0x00        /* Buffer(2){79 00} */
  };
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].crs, "static") == 0);
}

void test_acpi_aml(void) {
  test_nested_scope_device_static_hid();
  test_method_backed_crs_reported();
  test_truncated_blob_fails_safely();
  test_unknown_opcode_stops_safely();
  test_static_crs_buffer_reported();
}
