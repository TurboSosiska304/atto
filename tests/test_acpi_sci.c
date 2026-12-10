/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/acpi_sci.h>

#include "test.h"

static void test_gpe_bit_math(void) {
  TEST_ASSERT(acpi_gpe_reg_index(0) == 0);
  TEST_ASSERT(acpi_gpe_reg_index(7) == 0);
  TEST_ASSERT(acpi_gpe_reg_index(8) == 1);
  TEST_ASSERT(acpi_gpe_reg_index(17) == 2);
  TEST_ASSERT(acpi_gpe_bit_mask(0) == 0x01U);
  TEST_ASSERT(acpi_gpe_bit_mask(3) == 0x08U);
  TEST_ASSERT(acpi_gpe_bit_mask(8) == 0x01U);
}

void test_acpi_sci(void) {
  test_gpe_bit_math();
}
