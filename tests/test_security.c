/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/capability.h>
#include <atto/rlimit.h>

#include "test.h"

#include <stdint.h>

void test_cap_bits(void) {
  TEST_ASSERT_EQ_UINT(1U, (unsigned int)ATTO_CAP_BIT(0));
  TEST_ASSERT(atto_cap_has(ATTO_CAP_MASK_SETUID, ATTO_CAP_SETUID));
  TEST_ASSERT(atto_cap_has(ATTO_CAP_MASK_DAC_OVERRIDE, ATTO_CAP_DAC_OVERRIDE));
  TEST_ASSERT(!atto_cap_has(0, ATTO_CAP_SETUID));
  TEST_ASSERT(atto_cap_has(ATTO_CAP_ALL, ATTO_CAP_SYS_ADMIN));
}

void test_cap_bounding_set(void) {
  uint64_t b = atto_cap_bounding_set();

  TEST_ASSERT((b & ATTO_CAP_MASK_SETUID) != 0);
  TEST_ASSERT((b & ATTO_CAP_MASK_SETGID) != 0);
  TEST_ASSERT((b & ATTO_CAP_MASK_SYS_RESOURCE) != 0);
  TEST_ASSERT((b & ATTO_CAP_MASK_NET_ADMIN) != 0);
  TEST_ASSERT((b & ATTO_CAP_MASK_KILL) != 0);
}

void test_rlimit_constants(void) {
  struct atto_rlimit lim;

  lim.rlim_cur = 16;
  lim.rlim_max = 16;
  TEST_ASSERT_EQ_UINT(16U, (unsigned int)lim.rlim_cur);
  TEST_ASSERT(RLIM_INFINITY == (uint64_t)~0ULL);
  TEST_ASSERT_EQ_INT(7, RLIMIT_NOFILE);
  TEST_ASSERT_EQ_INT(6, RLIMIT_NPROC);
  TEST_ASSERT_EQ_INT(9, RLIMIT_AS);
  TEST_ASSERT_EQ_INT(0, RLIMIT_CPU);
}
