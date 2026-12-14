/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/errno.h>
#include <atto/fault_inject.h>
#include <atto/page_cache.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/slab.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/vfs.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef CONFIG_ATTO_FAULT_INJECT

struct fault_state {
  uint32_t countdown;
  uint32_t remaining;
  uint64_t hits;
  uint64_t checks;
};

static struct fault_state faults[FAULT_INJECT_COUNT];
static struct spinlock fault_lock = SPINLOCK_INIT("faultinj");
static bool fault_ready;

static const char *fault_name(enum fault_inject_point point) {
  switch (point) {
  case FAULT_INJECT_KMALLOC:
    return "kmalloc";
  case FAULT_INJECT_PHYS:
    return "phys";
  case FAULT_INJECT_PAGE_CACHE:
    return "page_cache";
  case FAULT_INJECT_VFS:
    return "vfs";
  default:
    return "unknown";
  }
}

void fault_inject_init(void) {
  uint64_t flags = spin_lock_irqsave(&fault_lock);

  for (size_t i = 0; i < FAULT_INJECT_COUNT; i++) {
    faults[i].countdown = 0;
    faults[i].remaining = 0;
    faults[i].hits = 0;
    faults[i].checks = 0;
  }
  fault_ready = true;
  spin_unlock_irqrestore(&fault_lock, flags);
  printk("atto: fault injection enabled\n");
}

void fault_inject_set(enum fault_inject_point point, uint32_t countdown,
                      uint32_t hits) {
  uint64_t flags;

  if (!fault_ready || point >= FAULT_INJECT_COUNT) {
    return;
  }
  flags = spin_lock_irqsave(&fault_lock);
  faults[point].countdown = countdown;
  faults[point].remaining = hits;
  spin_unlock_irqrestore(&fault_lock, flags);
}

void fault_inject_clear(enum fault_inject_point point) {
  fault_inject_set(point, 0, 0);
}

bool fault_inject_should_fail(enum fault_inject_point point) {
  uint64_t flags;
  bool fail = false;

  if (!fault_ready || point >= FAULT_INJECT_COUNT) {
    return false;
  }
  flags = spin_lock_irqsave(&fault_lock);
  faults[point].checks++;
  if (faults[point].remaining > 0) {
    if (faults[point].countdown > 0) {
      faults[point].countdown--;
    } else {
      faults[point].remaining--;
      faults[point].hits++;
      fail = true;
    }
  }
  spin_unlock_irqrestore(&fault_lock, flags);
  return fail;
}

uint64_t fault_inject_hits(enum fault_inject_point point) {
  uint64_t flags;
  uint64_t v = 0;

  if (!fault_ready || point >= FAULT_INJECT_COUNT) {
    return 0;
  }
  flags = spin_lock_irqsave(&fault_lock);
  v = faults[point].hits;
  spin_unlock_irqrestore(&fault_lock, flags);
  return v;
}

static size_t append_str(char *buf, size_t size, size_t pos, const char *s) {
  while (s != NULL && *s != '\0' && pos + 1 < size) {
    buf[pos++] = *s++;
  }
  if (size > 0) {
    buf[pos < size ? pos : size - 1] = '\0';
  }
  return pos;
}

static size_t append_u64(char *buf, size_t size, size_t pos, uint64_t value) {
  char tmp[21];
  size_t i = sizeof(tmp) - 1;

  tmp[i] = '\0';
  if (value == 0) {
    tmp[--i] = '0';
  } else {
    while (value > 0 && i > 0) {
      tmp[--i] = (char)('0' + (value % 10));
      value /= 10;
    }
  }
  return append_str(buf, size, pos, tmp + i);
}

size_t fault_inject_dump(char *buf, size_t size) {
  uint64_t flags;
  size_t pos = 0;

  if (buf == NULL || size == 0) {
    return 0;
  }
  buf[0] = '\0';
  if (!fault_ready) {
    return append_str(buf, size, 0,
                      "point countdown remaining hits checks\n"
                      "kmalloc 0 0 0 0\n"
                      "phys 0 0 0 0\n"
                      "page_cache 0 0 0 0\n"
                      "vfs 0 0 0 0\n");
  }
  flags = spin_lock_irqsave(&fault_lock);
  pos = append_str(buf, size, pos, "point countdown remaining hits checks\n");
  for (size_t i = 0; i < FAULT_INJECT_COUNT; i++) {
    pos = append_str(buf, size, pos, fault_name((enum fault_inject_point)i));
    pos = append_str(buf, size, pos, " ");
    pos = append_u64(buf, size, pos, faults[i].countdown);
    pos = append_str(buf, size, pos, " ");
    pos = append_u64(buf, size, pos, faults[i].remaining);
    pos = append_str(buf, size, pos, " ");
    pos = append_u64(buf, size, pos, faults[i].hits);
    pos = append_str(buf, size, pos, " ");
    pos = append_u64(buf, size, pos, faults[i].checks);
    pos = append_str(buf, size, pos, "\n");
  }
  spin_unlock_irqrestore(&fault_lock, flags);
  return pos;
}

static int fault_load(void *context, const void *owner, uint64_t index,
                      void *page) {
  (void)context;
  (void)owner;
  (void)index;
  memset(page, 0x5a, ATTO_PAGE_SIZE);
  return 0;
}

bool fault_inject_selftest(void) {
  struct page_cache *cache;
  uint64_t before;
  uint64_t after;
  void *p;
  struct page_cache_page *page;
  int err = 0;

  if (!fault_ready) {
    printk("atto: fault inject selftest skipped (disabled)\n");
    return true;
  }
  printk("atto: fault inject selftest start\n");

  /* kmalloc failure injection. */
  before = fault_inject_hits(FAULT_INJECT_KMALLOC);
  fault_inject_set(FAULT_INJECT_KMALLOC, 0, 1);
  p = kmalloc(64);
  after = fault_inject_hits(FAULT_INJECT_KMALLOC);
  fault_inject_clear(FAULT_INJECT_KMALLOC);
  if (p != NULL) {
    kfree(p);
    printk("atto: fault inject kmalloc NOT triggered\n");
    return false;
  }
  if (after != before + 1) {
    printk("atto: fault inject kmalloc hit count wrong\n");
    return false;
  }
  printk("atto: fault inject kmalloc ok\n");

  /* page cache allocation failure injection. */
  cache = page_cache_kernel();
  if (cache != NULL) {
    before = fault_inject_hits(FAULT_INJECT_PAGE_CACHE);
    fault_inject_set(FAULT_INJECT_PAGE_CACHE, 0, 1);
    page = page_cache_get_page(cache, (const void *)0xdeadbeefULL, 999999,
                               fault_load, NULL, &err);
    after = fault_inject_hits(FAULT_INJECT_PAGE_CACHE);
    fault_inject_clear(FAULT_INJECT_PAGE_CACHE);
    if (page != NULL) {
      page_cache_put(cache, page);
      page_cache_invalidate(cache, (const void *)0xdeadbeefULL, 999999);
      printk("atto: fault inject page_cache NOT triggered\n");
      return false;
    }
    if (err != -ENOMEM) {
      printk("atto: fault inject page_cache wrong err=%d\n", err);
      return false;
    }
    if (after != before + 1) {
      printk("atto: fault inject page_cache hit count wrong\n");
      return false;
    }
    printk("atto: fault inject page_cache ok\n");
  } else {
    printk("atto: fault inject page_cache skipped (no cache)\n");
  }

  printk("atto: fault inject selftest ok\n");
  return true;
}

#endif

#ifndef ATTO_EMPTY_TU
#define ATTO_EMPTY_TU
#endif
typedef int atto_empty_translation_unit;
