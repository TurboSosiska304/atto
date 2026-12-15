/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef CONFIG_ATTO_KASAN

#define KASAN_REDZONE_SIZE 16
#define KASAN_POISON_FREE 0xfb
#define KASAN_POISON_REDZONE 0xfa
#define KASAN_POISON_ALLOC 0x00

void kasan_init(void);
void kasan_poison(void *ptr, size_t size, uint8_t value);
bool kasan_check_redzones(const void *ptr, size_t size);
bool kasan_check_poison(const void *ptr, size_t size, uint8_t value);
void kasan_quarantine_push(void *ptr, size_t size);
void *kasan_quarantine_pop(void);
size_t kasan_quarantine_size(void);
void kasan_record_alloc(void *ptr, size_t size);
void kasan_record_free(void *ptr);
bool kasan_was_freed(const void *ptr);
void kasan_report(const char *kind, const void *ptr, size_t size);
bool kasan_enabled(void);
uint64_t kasan_errors(void);
bool kasan_selftest(void);
bool kasan_test_slab(void);
bool kasan_test_page(void);

#else

static inline void kasan_init(void) {
}
static inline void kasan_poison(void *ptr, size_t size, uint8_t value) {
  (void)ptr;
  (void)size;
  (void)value;
}
static inline bool kasan_check_redzones(const void *ptr, size_t size) {
  (void)ptr;
  (void)size;
  return true;
}
static inline bool kasan_check_poison(const void *ptr, size_t size,
                                      uint8_t value) {
  (void)ptr;
  (void)size;
  (void)value;
  return true;
}
static inline void kasan_quarantine_push(void *ptr, size_t size) {
  (void)ptr;
  (void)size;
}
static inline void *kasan_quarantine_pop(void) {
  return NULL;
}
static inline size_t kasan_quarantine_size(void) {
  return 0;
}
static inline void kasan_record_alloc(void *ptr, size_t size) {
  (void)ptr;
  (void)size;
}
static inline void kasan_record_free(void *ptr) {
  (void)ptr;
}
static inline bool kasan_was_freed(const void *ptr) {
  (void)ptr;
  return false;
}
static inline void kasan_report(const char *kind, const void *ptr,
                                size_t size) {
  (void)kind;
  (void)ptr;
  (void)size;
}
static inline bool kasan_enabled(void) {
  return false;
}
static inline bool kasan_selftest(void) {
  return true;
}
static inline bool kasan_test_page(void) {
  return true;
}

#endif
