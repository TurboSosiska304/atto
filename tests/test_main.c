/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "test.h"

#include <stdio.h>

int atto_test_failures = 0;
int atto_test_passes = 0;
int atto_test_count = 0;

void test_strlen_basic(void);
void test_strcmp_ordering(void);
void test_memcmp_bytes(void);
void test_memcpy_copies(void);
void test_memmove_overlap(void);
void test_memset_fills(void);

void test_page_ref_set_get(void);
void test_page_ref_inc_dec(void);
void test_page_ref_dec_to_zero(void);
void test_page_ref_out_of_range(void);

void test_checksum_empty(void);
void test_checksum_known(void);
void test_checksum_odd_length(void);
void test_checksum_parts_match_contiguous(void);

void test_hid_report_touchpad_descriptor(void);
void test_hid_report_rejects_empty(void);
void test_acpi_aml(void);
void test_acpi_power(void);

int main(void) {
  RUN_TEST(test_strlen_basic);
  RUN_TEST(test_strcmp_ordering);
  RUN_TEST(test_memcmp_bytes);
  RUN_TEST(test_memcpy_copies);
  RUN_TEST(test_memmove_overlap);
  RUN_TEST(test_memset_fills);

  RUN_TEST(test_page_ref_set_get);
  RUN_TEST(test_page_ref_inc_dec);
  RUN_TEST(test_page_ref_dec_to_zero);
  RUN_TEST(test_page_ref_out_of_range);

  RUN_TEST(test_checksum_empty);
  RUN_TEST(test_checksum_known);
  RUN_TEST(test_checksum_odd_length);
  RUN_TEST(test_checksum_parts_match_contiguous);

  RUN_TEST(test_hid_report_touchpad_descriptor);
  RUN_TEST(test_hid_report_rejects_empty);
  RUN_TEST(test_acpi_aml);
  RUN_TEST(test_acpi_power);

  printf("\n%d/%d tests passed\n", atto_test_passes, atto_test_count);
  if (atto_test_failures != 0) {
    printf("%d failures\n", atto_test_failures);
    return 1;
  }

  return 0;
}
