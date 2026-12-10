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

static void test_opregion_field_then_device(void) {
  /*
   * OpRegion(DBG_, SystemIO, 0x10, 0x08)
   * Field(DBG_, AnyAcc, NoLock, Preserve) { }
   * Device(DEV0) { Name(_HID, "ACPI0001") }
   */
  static const uint8_t aml[] = {0x5b, 0x80,             /* OpRegionOp */
                                0x44, 0x42, 0x47, 0x5f, /* DBG_ */
                                0x01,                   /* SystemIO */
                                0x0a, 0x10, /* RegionOffset = ByteConst 0x10 */
                                0x0a, 0x08, /* RegionLen = ByteConst 0x08 */
                                0x5b, 0x81, /* FieldOp */
                                0x06,       /* PkgLength = 6 */
                                0x44, 0x42, 0x47, 0x5f, /* DBG_ */
                                0x00,                   /* FieldFlags */
                                0x5b, 0x82, 0x14, /* DeviceOp, pkglen 20 */
                                0x44, 0x45, 0x56, 0x30,       /* DEV0 */
                                0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
                                0x0d, 'A',  'C',  'P',  'I',
                                '0',  '0',  '0',  '1',  0x00};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].path, "\\DEV0") == 0);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "ACPI0001") == 0);
}

static void test_nested_scope_device_after_opregion(void) {
  static const uint8_t aml[] = {
      0x10, 0x30,                   /* ScopeOp, pkglen 48 */
      0x5c, 0x5f, 0x53, 0x42, 0x5f, /* \_SB_ */
      0x5b, 0x80,                   /* OpRegionOp */
      0x4f, 0x50, 0x52, 0x47,       /* OPRG */
      0x00,                         /* SystemMemory */
      0x0a, 0x00,                   /* offset 0 */
      0x0a, 0x10,                   /* len 0x10 */
      0x5b, 0x81,                   /* FieldOp */
      0x06,                         /* PkgLength */
      0x4f, 0x50, 0x52, 0x47,       /* OPRG */
      0x00,                         /* FieldFlags */
      0x5b, 0x82, 0x15,             /* DeviceOp */
      0x49, 0x32, 0x43, 0x30,       /* I2C0 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0c, 0x41, 0xd0, 0x0c, 0x50, /* EISAID PNP0C50 */
      0x08, 0x5f, 0x41, 0x44, 0x52, /* Name(_ADR) */
      0x00                          /* Zero */
  };
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].path, "\\_SB_.I2C0") == 0);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "PNP0C50") == 0);
}

static void test_create_dword_field_skipped(void) {
  static const uint8_t aml[] = {
      0x5b, 0x80,                   /* OpRegion */
      0x4f, 0x50, 0x52, 0x47,       /* OPRG */
      0x01,                         /* SystemIO */
      0x0a, 0x20,                   /* offset */
      0x0a, 0x04,                   /* len */
      0x8a,                         /* CreateDWordField */
      0x4f, 0x50, 0x52, 0x47,       /* SourceBuff = OPRG (NameString) */
      0x00,                         /* ByteIndex = Zero */
      0x46, 0x4c, 0x44, 0x30,       /* NameString FLD0 */
      0x5b, 0x82, 0x14,             /* DeviceOp */
      0x44, 0x45, 0x56, 0x30,       /* DEV0 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0d, 'A',  'C',  'P',  'I',  '0', '0', '0', '2', 0x00};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "ACPI0002") == 0);
}

static void test_unknown_opcode_after_valid_device(void) {
  static const uint8_t aml[] = {
      0x5b, 0x82, 0x14,             /* DeviceOp */
      0x44, 0x45, 0x56, 0x30,       /* DEV0 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0d, 'A',  'C',  'P',  'I',  '0',
      '0',  '0',  '3',  0x00, 0xcc /* unknown opcode after device */
  };
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(!ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "ACPI0003") == 0);
  TEST_ASSERT(stats.error_bytes_len > 0);
  TEST_ASSERT(stats.error_bytes[0] == 0xccU);
}

static void test_name_cid_package_strings(void) {
  static const uint8_t aml[] = {
      0x5b, 0x82, 0x2f,             /* DeviceOp, pkglen 47 */
      0x44, 0x45, 0x56, 0x30,       /* DEV0 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0d, 'T',  'E',  'S',  'T',  '0', '0', '0', '1', 0x00,
      0x08, 0x5f, 0x43, 0x49, 0x44, /* Name(_CID) */
      0x12, 0x15, 0x02,             /* Package, pkglen 21, 2 elements */
      0x0d, 'A',  'C',  'P',  'I',  '0', '0', '0', '1', 0x00,
      0x0d, 'P',  'N',  'P',  '0',  '0', '0', '1', 0x00};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "TEST0001") == 0);
  TEST_ASSERT(strcmp(cap.devs[0].cid, "ACPI0001") == 0);
  TEST_ASSERT(cap.devs[0].cid_count == 2);
  TEST_ASSERT(strcmp(cap.devs[0].cids[0], "ACPI0001") == 0);
  TEST_ASSERT(strcmp(cap.devs[0].cids[1], "PNP0001") == 0);
}

static void test_name_prt_nested_package_and_following_device(void) {
  static const uint8_t aml[] = {
      0x10, 0x34,                   /* ScopeOp, pkglen 52 */
      0x5c, 0x5f, 0x53, 0x42, 0x5f, /* \_SB_ */
      0x08, 0x5f, 0x50, 0x52, 0x54, /* Name(_PRT) */
      0x12, 0x12, 0x02,             /* Package, pkglen 18, 2 elements */
      0x12, 0x0a, 0x02,             /* nested Package, pkglen 10, 2 elems */
      0x0d, 'A',  'B',  'C',  'D',  0x00, 0x0a, 0x01, /* ByteConst 1 */
      0x12, 0x04, 0x01,             /* nested Package, pkglen 4, 1 elem */
      0x0a, 0x02,                   /* ByteConst 2 */
      0x5b, 0x82, 0x14,             /* DeviceOp */
      0x44, 0x45, 0x56, 0x31,       /* DEV1 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0d, 'A',  'C',  'P',  'I',  '0',  '0',  '0',  '4', 0x00};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].path, "\\_SB_.DEV1") == 0);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "ACPI0004") == 0);
}

static void test_truncated_package_fails_safely(void) {
  static const uint8_t aml[] = {
      0x08, 0x5f, 0x43, 0x49, 0x44, /* Name(_CID) */
      0x12, 0x10, 0x02,             /* Package, pkglen 16 but truncated */
      0x0d, 'A',  'C',  'P',  'I',  0x00};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(!ok);
}

static void test_package_length_past_blob_fails_safely(void) {
  static const uint8_t aml[] = {
      0x08, 0x5f, 0x50, 0x52, 0x54, /* Name(_PRT) */
      0x12, 0x20, 0x01,             /* Package, pkglen 32 (past blob) */
      0x00};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(!ok);
}

static void test_varpackage_skipped_and_device_found(void) {
  static const uint8_t aml[] = {
      0x08, 0x5f, 0x50, 0x52, 0x54, /* Name(_PRT) */
      0x13, 0x04, 0x01,             /* VarPackage, pkglen 4, count 1 */
      0x0a, 0x05,                   /* ByteConst 5 */
      0x5b, 0x82, 0x14,             /* DeviceOp */
      0x44, 0x45, 0x56, 0x32,       /* DEV2 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0d, 'A',  'C',  'P',  'I',  '0', '0', '0', '5', 0x00};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "ACPI0005") == 0);
}

static void test_crs_decode_resources(void) {
  static const uint8_t crs[] = {/* Memory32Fixed: base 0xFE100000, len 0x1000 */
                                0x86, 0x09, 0x00,       /* tag, length */
                                0x01,                   /* read-write */
                                0x00, 0x00, 0x10, 0xfe, /* base */
                                0x00, 0x10, 0x00, 0x00, /* length */
                                /* Extended Interrupt: one IRQ 0x2d */
                                0x89, 0x06, 0x00, /* tag, length */
                                0x09, /* flags: consumer, level, active-high */
                                0x01, /* count */
                                0x2d, 0x00, 0x00, 0x00, /* interrupt */
                                /* I2CSerialBusV2: addr 0x2c, speed 400000 */
                                0x8e, 0x0f, 0x00, /* tag, length 15 */
                                0x02,             /* rev */
                                0x00,             /* resource source index */
                                0x01,             /* serial bus type = I2C */
                                0x02,             /* general flags: slave */
                                0x00, 0x00,       /* type-specific flags */
                                0x01,             /* type-specific revision */
                                0x06, 0x00,       /* type data length */
                                0x2c, 0x00,       /* slave address */
                                0x80, 0x1a, 0x06,
                                0x00, /* connection speed 400000 */
                                /* End tag */
                                0x79, 0x00};
  struct acpi_aml_crs res;
  bool ok;

  ok = acpi_aml_decode_crs(crs, sizeof(crs), &res);
  TEST_ASSERT(ok);
  TEST_ASSERT(res.has_mem32);
  TEST_ASSERT(res.mem32_base == 0xfe100000U);
  TEST_ASSERT(res.mem32_len == 0x1000U);
  TEST_ASSERT(res.has_irq);
  TEST_ASSERT(res.irq == 0x2dU);
  TEST_ASSERT(res.has_i2c);
  TEST_ASSERT(res.i2c_address == 0x002cU);
  TEST_ASSERT(res.i2c_speed == 400000U);
}

static void test_crs_in_device_name(void) {
  /*
   * Device(TPD0) {
   *   Name(_HID, "PNP0C50")
   *   Name(_CRS, Buffer(32) { Memory32Fixed + I2CSerialBusV2 + End })
   * }
   *
   * Device pkglen = 1 (pkglen byte) + 4 (name) + 14 (HID) + 5 (CRS name)
   *               + 4 (buffer hdr) + 32 (buffer data) = 60 => 0x3C.
   * Buffer pkglen = 1 (pkglen) + 2 (size int) + 32 (data) = 35 => 0x23.
   */
  static const uint8_t aml[] = {
      0x5b, 0x82, 0x3c,             /* DeviceOp, pkglen 60 */
      0x54, 0x50, 0x44, 0x30,       /* TPD0 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0d, 'P', 'N', 'P', '0', 'C', '5', '0', 0x00, 0x08, 0x5f, 0x43, 0x52,
      0x53,                   /* Name(_CRS) */
      0x11, 0x23, 0x0a, 0x20, /* Buffer, pkglen 35, size=32 */
      /* Memory32Fixed (12 bytes) */
      0x86, 0x09, 0x00, 0x01, 0x00, 0x00, 0x10, 0xfe, 0x00, 0x10, 0x00, 0x00,
      /* I2CSerialBusV2 (18 bytes) */
      0x8e, 0x0f, 0x00, 0x02, 0x00, 0x01, 0x02, 0x00, 0x00, 0x01, 0x06, 0x00,
      0x2c, 0x00, 0x80, 0x1a, 0x06, 0x00,
      /* End tag (2 bytes) */
      0x79, 0x00};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "PNP0C50") == 0);
  TEST_ASSERT(strcmp(cap.devs[0].crs, "static") == 0);
  TEST_ASSERT(cap.devs[0].crs_res.has_mem32);
  TEST_ASSERT(cap.devs[0].crs_res.mem32_base == 0xfe100000U);
  TEST_ASSERT(cap.devs[0].crs_res.has_i2c);
  TEST_ASSERT(cap.devs[0].crs_res.i2c_address == 0x2cU);
  TEST_ASSERT(cap.devs[0].crs_res.i2c_speed == 400000U);
}

static void test_first_object_device_multibyte_pkglen(void) {
  static const uint8_t aml[] = {
      0x5b, 0x82, 0x45, 0x01,       /* DeviceOp, 2-byte PkgLength=0x15 */
      0x44, 0x30, 0x30, 0x30,       /* D000 */
      0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
      0x0d, 'A',  'C',  'P',  'I',  '0', '0', '0', '1', 0x00};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].path, "\\D000") == 0);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "ACPI0001") == 0);
}

static void test_first_object_scope_sb(void) {
  static const uint8_t aml[] = {0x10, 0x1c, /* ScopeOp, pkglen 28 */
                                0x5c, 0x5f, 0x53, 0x42, 0x5f, /* \_SB_ */
                                0x5b, 0x82, 0x14,             /* DeviceOp */
                                0x44, 0x45, 0x56, 0x30,       /* DEV0 */
                                0x08, 0x5f, 0x48, 0x49, 0x44, /* Name(_HID) */
                                0x0d, 'A',  'C',  'P',  'I',
                                '0',  '0',  '0',  '2',  0x00};
  struct acpi_aml_walk_stats stats;
  struct dev_capture cap;
  bool ok;

  memset(&cap, 0, sizeof(cap));
  ok = acpi_aml_walk(aml, sizeof(aml), capture_dev, &cap, &stats);
  TEST_ASSERT(ok);
  TEST_ASSERT(cap.count == 1);
  TEST_ASSERT(strcmp(cap.devs[0].path, "\\_SB_.DEV0") == 0);
  TEST_ASSERT(strcmp(cap.devs[0].hid, "ACPI0002") == 0);
}

void test_acpi_aml(void) {
  test_nested_scope_device_static_hid();
  test_method_backed_crs_reported();
  test_truncated_blob_fails_safely();
  test_unknown_opcode_stops_safely();
  test_static_crs_buffer_reported();
  test_opregion_field_then_device();
  test_nested_scope_device_after_opregion();
  test_create_dword_field_skipped();
  test_unknown_opcode_after_valid_device();
  test_name_cid_package_strings();
  test_name_prt_nested_package_and_following_device();
  test_truncated_package_fails_safely();
  test_package_length_past_blob_fails_safely();
  test_varpackage_skipped_and_device_found();
  test_crs_decode_resources();
  test_crs_in_device_name();
  test_first_object_device_multibyte_pkglen();
  test_first_object_scope_sb();
}
