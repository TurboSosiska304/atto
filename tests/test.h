/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#ifndef ATTO_TEST_H
#define ATTO_TEST_H

#include <stdio.h>
#include <string.h>

extern int atto_test_failures;
extern int atto_test_passes;
extern int atto_test_count;

#define TEST_ASSERT(cond)                                                      \
  do {                                                                         \
    if (!(cond)) {                                                             \
      printf("  FAIL: %s:%d: %s\n", __FILE__, __LINE__, #cond);                \
      atto_test_failures++;                                                    \
      return;                                                                  \
    }                                                                          \
  } while (0)

#define TEST_ASSERT_EQ_INT(expected, actual)                                   \
  do {                                                                         \
    long long _e = (long long)(expected);                                      \
    long long _a = (long long)(actual);                                        \
    if (_e != _a) {                                                            \
      printf("  FAIL: %s:%d: expected %lld got %lld (%s == %s)\n", __FILE__,   \
             __LINE__, _e, _a, #expected, #actual);                            \
      atto_test_failures++;                                                    \
      return;                                                                  \
    }                                                                          \
  } while (0)

#define TEST_ASSERT_EQ_UINT(expected, actual)                                  \
  do {                                                                         \
    unsigned long long _e = (unsigned long long)(expected);                    \
    unsigned long long _a = (unsigned long long)(actual);                      \
    if (_e != _a) {                                                            \
      printf("  FAIL: %s:%d: expected %llu got %llu (%s == %s)\n", __FILE__,   \
             __LINE__, _e, _a, #expected, #actual);                            \
      atto_test_failures++;                                                    \
      return;                                                                  \
    }                                                                          \
  } while (0)

#define TEST_ASSERT_EQ_MEM(expected, actual, size)                             \
  do {                                                                         \
    if (memcmp((expected), (actual), (size)) != 0) {                           \
      printf("  FAIL: %s:%d: memory mismatch (%s == %s, %s)\n", __FILE__,      \
             __LINE__, #expected, #actual, #size);                             \
      atto_test_failures++;                                                    \
      return;                                                                  \
    }                                                                          \
  } while (0)

#define RUN_TEST(fn)                                                           \
  do {                                                                         \
    int _before = atto_test_failures;                                          \
    printf("[ RUN ] %s\n", #fn);                                               \
    fn();                                                                      \
    if (atto_test_failures == _before) {                                       \
      printf("[  OK ] %s\n", #fn);                                             \
      atto_test_passes++;                                                      \
    } else {                                                                   \
      printf("[FAIL] %s\n", #fn);                                              \
    }                                                                          \
    atto_test_count++;                                                         \
  } while (0)

#endif
