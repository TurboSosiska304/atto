/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi_power.h>

#include "test.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static void test_pick_u64_prefers_x64(void) {
  TEST_ASSERT(acpi_power_pick_u64(0x1234U, 0x100000000ULL, true) ==
              0x100000000ULL);
  TEST_ASSERT(acpi_power_pick_u64(0x1234U, 0, true) == 0x1234U);
  TEST_ASSERT(acpi_power_pick_u64(0x1234U, 0x100000000ULL, false) == 0x1234U);
}

static void test_classify_power_hids(void) {
  TEST_ASSERT(
      acpi_power_hid_eq(acpi_power_classify("PNP0C0A", NULL), "battery"));
  TEST_ASSERT(
      acpi_power_hid_eq(acpi_power_classify("ACPI0003", NULL), "ac-adapter"));
  TEST_ASSERT(acpi_power_hid_eq(acpi_power_classify("PNP0C09", NULL), "ec"));
  TEST_ASSERT(acpi_power_hid_eq(acpi_power_classify("PNP0C0D", NULL), "lid"));
  TEST_ASSERT(
      acpi_power_hid_eq(acpi_power_classify("PNP0C0C", NULL), "power-button"));
  TEST_ASSERT(
      acpi_power_hid_eq(acpi_power_classify("PNP0C0E", NULL), "sleep-button"));
  TEST_ASSERT(acpi_power_hid_eq(acpi_power_classify("PNP0C0B", NULL), "fan"));
  TEST_ASSERT(
      acpi_power_hid_eq(acpi_power_classify("LNXTHERM", NULL), "thermal"));
  TEST_ASSERT(
      acpi_power_hid_eq(acpi_power_classify(NULL, "ACPI0003"), "ac-adapter"));
  TEST_ASSERT(acpi_power_classify("PNP0C50", NULL) == NULL);
  TEST_ASSERT(acpi_power_classify(NULL, NULL) == NULL);
}

static void test_s3_possible_needs_pm1_cnt(void) {
  int marker = 1;

  TEST_ASSERT(!acpi_power_s3_possible(NULL, 0x400, 0, false, 2));
  TEST_ASSERT(!acpi_power_s3_possible(&marker, 0, 0, false, 2));
  TEST_ASSERT(!acpi_power_s3_possible(&marker, 0x400, 0, false, 1));
  TEST_ASSERT(acpi_power_s3_possible(&marker, 0x400, 0, false, 2));
  TEST_ASSERT(acpi_power_s3_possible(&marker, 0, 0x100000000ULL, true, 2));
}

void test_acpi_power(void) {
  test_pick_u64_prefers_x64();
  test_classify_power_hids();
  test_s3_possible_needs_pm1_cnt();
}
