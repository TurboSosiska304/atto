/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi_ec.h>

#include "test.h"

#include <stddef.h>
#include <stdint.h>

static void test_ec_crs_decode_two_io_ports(void) {
  /* IO port descriptor: tag 0x47, decode16=1, min=0x62, max=0x62,
   * align=1, len=1. Second: min=0x66. End tag 0x79. */
  static const uint8_t crs[] = {
      0x47U, 0x01U, 0x62U, 0x00U, 0x62U, 0x00U, 0x01U, 0x01U, 0x47U,
      0x01U, 0x66U, 0x00U, 0x66U, 0x00U, 0x01U, 0x01U, 0x79U,
  };
  uint16_t ports[2] = {0, 0};
  size_t count = 0;

  TEST_ASSERT(acpi_ec_decode_crs_io_ports(crs, sizeof(crs), ports, &count) ==
              2);
  TEST_ASSERT(count == 2);
  TEST_ASSERT(ports[0] == 0x62U);
  TEST_ASSERT(ports[1] == 0x66U);
}

static void test_ec_crs_decode_ignores_other_desc(void) {
  static const uint8_t crs[] = {
      0x22U, 0x20U, 0x00U, /* IRQ descriptor, len 2 */
      0x47U, 0x01U, 0x60U, 0x00U, 0x60U, 0x00U, 0x01U, 0x01U, 0x47U,
      0x01U, 0x64U, 0x00U, 0x64U, 0x00U, 0x01U, 0x01U, 0x79U,
  };
  uint16_t ports[2] = {0, 0};
  size_t count = 0;

  TEST_ASSERT(acpi_ec_decode_crs_io_ports(crs, sizeof(crs), ports, &count) ==
              2);
  TEST_ASSERT(ports[0] == 0x60U);
  TEST_ASSERT(ports[1] == 0x64U);
}

static void test_ec_crs_decode_rejects_bad(void) {
  uint16_t ports[2] = {0, 0};
  size_t count = 99;

  TEST_ASSERT(acpi_ec_decode_crs_io_ports(NULL, 0, ports, &count) == 0);
  TEST_ASSERT(count == 0);
  TEST_ASSERT(
      acpi_ec_decode_crs_io_ports((const uint8_t *)"", 0, ports, &count) == 0);
}

void test_acpi_ec(void) {
  test_ec_crs_decode_two_io_ports();
  test_ec_crs_decode_ignores_other_desc();
  test_ec_crs_decode_rejects_bad();
}
