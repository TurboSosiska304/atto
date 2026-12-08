/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/string.h>

#include "test.h"

#include <stddef.h>

void test_strlen_basic(void) {
  TEST_ASSERT_EQ_UINT(0, strlen(""));
  TEST_ASSERT_EQ_UINT(5, strlen("hello"));
  TEST_ASSERT_EQ_UINT(1, strlen("x"));
}

void test_strcmp_ordering(void) {
  TEST_ASSERT_EQ_INT(0, strcmp("abc", "abc"));
  TEST_ASSERT(strcmp("abc", "abd") < 0);
  TEST_ASSERT(strcmp("abd", "abc") > 0);
  TEST_ASSERT(strcmp("", "a") < 0);
  TEST_ASSERT(strcmp("a", "") > 0);
}

void test_memcmp_bytes(void) {
  const unsigned char a[] = {0x00, 0x7f, 0x80, 0xff};
  const unsigned char b[] = {0x00, 0x7f, 0x80, 0xff};
  const unsigned char c[] = {0x00, 0x7f, 0x00, 0xff};

  TEST_ASSERT_EQ_INT(0, memcmp(a, b, sizeof(a)));
  TEST_ASSERT(memcmp(a, c, sizeof(a)) > 0);
  TEST_ASSERT(memcmp(c, a, sizeof(a)) < 0);
  TEST_ASSERT_EQ_INT(0, memcmp(a, c, 2));
}

void test_memcpy_copies(void) {
  char src[] = "hello";
  char dst[8];

  memset(dst, 'X', sizeof(dst));
  memcpy(dst, src, 6);
  TEST_ASSERT_EQ_MEM(src, dst, 6);
  TEST_ASSERT_EQ_INT('X', dst[6]);
}

void test_memmove_overlap(void) {
  char buf[16];

  memset(buf, 0, sizeof(buf));
  memcpy(buf, "abcdef", 7);
  memmove(buf + 2, buf, 5);
  TEST_ASSERT_EQ_INT('a', buf[2]);
  TEST_ASSERT_EQ_INT('b', buf[3]);
  TEST_ASSERT_EQ_INT('c', buf[4]);
  TEST_ASSERT_EQ_INT('d', buf[5]);
  TEST_ASSERT_EQ_INT('e', buf[6]);

  memcpy(buf, "abcdef", 7);
  memmove(buf, buf + 2, 5);
  TEST_ASSERT_EQ_INT('c', buf[0]);
  TEST_ASSERT_EQ_INT('d', buf[1]);
  TEST_ASSERT_EQ_INT('e', buf[2]);
  TEST_ASSERT_EQ_INT('f', buf[3]);
  TEST_ASSERT_EQ_INT('\0', buf[4]);
}

void test_memset_fills(void) {
  unsigned char buf[8];

  memset(buf, 0xab, sizeof(buf));
  for (size_t i = 0; i < sizeof(buf); i++)
    TEST_ASSERT_EQ_UINT(0xab, buf[i]);

  memset(buf, 0, 3);
  TEST_ASSERT_EQ_UINT(0, buf[0]);
  TEST_ASSERT_EQ_UINT(0, buf[2]);
  TEST_ASSERT_EQ_UINT(0xab, buf[3]);
}
