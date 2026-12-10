/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/page_ref.h>

#include "test.h"

void test_page_ref_set_get(void) {
  page_ref_set(0x1000, 3);
  TEST_ASSERT_EQ_UINT(3, page_ref_get(0x1000));
  page_ref_set(0x1000, 0);
  TEST_ASSERT_EQ_UINT(0, page_ref_get(0x1000));
}

void test_page_ref_inc_dec(void) {
  page_ref_set(0x2000, 1);
  page_ref_inc(0x2000);
  TEST_ASSERT_EQ_UINT(2, page_ref_get(0x2000));
  TEST_ASSERT(!page_ref_dec(0x2000));
  TEST_ASSERT_EQ_UINT(1, page_ref_get(0x2000));
}

void test_page_ref_dec_to_zero(void) {
  page_ref_set(0x3000, 1);
  TEST_ASSERT(page_ref_dec(0x3000));
  TEST_ASSERT_EQ_UINT(0, page_ref_get(0x3000));
  TEST_ASSERT(!page_ref_dec(0x3000));
}

void test_page_ref_out_of_range(void) {
  uint64_t far = (uint64_t)1 << 32;

  page_ref_set(far, 5);
  TEST_ASSERT_EQ_UINT(0, page_ref_get(far));
  page_ref_inc(far);
  TEST_ASSERT(!page_ref_dec(far));
}

void test_page_ref_page_alignment(void) {
  page_ref_set(0x4000, 0);
  page_ref_set(0x4abc, 7);
  TEST_ASSERT_EQ_UINT(7, page_ref_get(0x4000));
  TEST_ASSERT_EQ_UINT(7, page_ref_get(0x4fff));
}

void test_page_ref_saturates_at_uint16_max(void) {
  page_ref_set(0x5000, 0xffff);
  page_ref_inc(0x5000);
  TEST_ASSERT_EQ_UINT(0xffff, page_ref_get(0x5000));
}

void test_page_ref_dec_from_zero_stays_zero(void) {
  page_ref_set(0x6000, 0);
  TEST_ASSERT(!page_ref_dec(0x6000));
  TEST_ASSERT_EQ_UINT(0, page_ref_get(0x6000));
}

void test_page_ref_independent_pages(void) {
  page_ref_set(0x7000, 1);
  page_ref_set(0x8000, 2);
  page_ref_inc(0x7000);
  TEST_ASSERT_EQ_UINT(2, page_ref_get(0x7000));
  TEST_ASSERT_EQ_UINT(2, page_ref_get(0x8000));
  page_ref_set(0x7000, 0);
  page_ref_set(0x8000, 0);
}

void test_page_ref_high_boundary(void) {
  uint64_t last = ((uint64_t)((1U << 20) - 1)) << 12;
  uint64_t past = ((uint64_t)(1U << 20)) << 12;

  page_ref_set(last, 9);
  TEST_ASSERT_EQ_UINT(9, page_ref_get(last));
  page_ref_set(last, 0);
  page_ref_set(past, 9);
  TEST_ASSERT_EQ_UINT(0, page_ref_get(past));
}
