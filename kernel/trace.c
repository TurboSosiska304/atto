/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/printk.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/trace.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef CONFIG_ATTO_TRACE

#define TRACE_RING_SIZE 256

struct trace_event {
  uint64_t seq;
  enum trace_kind kind;
  uint32_t id;
  uint64_t arg0;
  uint64_t arg1;
};

static struct trace_event ring[TRACE_RING_SIZE];
static size_t ring_head;
static uint64_t ring_seq;
static uint64_t counts[TRACE_KIND_COUNT];
static struct spinlock trace_lock = SPINLOCK_INIT("trace");
static bool trace_ready;

static const char *kind_name(enum trace_kind kind) {
  switch (kind) {
  case TRACE_SYSCALL:
    return "syscall";
  case TRACE_PAGE_CACHE:
    return "page_cache";
  case TRACE_SCHED:
    return "sched";
  case TRACE_BLOCK_IO:
    return "block_io";
  default:
    return "unknown";
  }
}

void trace_init(void) {
  uint64_t flags = spin_lock_irqsave(&trace_lock);

  ring_head = 0;
  ring_seq = 0;
  for (size_t i = 0; i < TRACE_KIND_COUNT; i++) {
    counts[i] = 0;
  }
  for (size_t i = 0; i < TRACE_RING_SIZE; i++) {
    ring[i].seq = 0;
    ring[i].kind = TRACE_SYSCALL;
    ring[i].id = 0;
    ring[i].arg0 = 0;
    ring[i].arg1 = 0;
  }
  trace_ready = true;
  spin_unlock_irqrestore(&trace_lock, flags);
  printk("atto: trace enabled (ring=%u)\n", (unsigned int)TRACE_RING_SIZE);
}

void trace_point(enum trace_kind kind, uint32_t id, uint64_t arg0,
                 uint64_t arg1) {
  uint64_t flags;
  struct trace_event *e;

  if (!trace_ready || kind >= TRACE_KIND_COUNT) {
    return;
  }
  flags = spin_lock_irqsave(&trace_lock);
  e = &ring[ring_head % TRACE_RING_SIZE];
  e->seq = ++ring_seq;
  e->kind = kind;
  e->id = id;
  e->arg0 = arg0;
  e->arg1 = arg1;
  ring_head = (ring_head + 1) % TRACE_RING_SIZE;
  counts[kind]++;
  spin_unlock_irqrestore(&trace_lock, flags);
}

uint64_t trace_count(enum trace_kind kind) {
  uint64_t flags;
  uint64_t v = 0;

  if (!trace_ready || kind >= TRACE_KIND_COUNT) {
    return 0;
  }
  flags = spin_lock_irqsave(&trace_lock);
  v = counts[kind];
  spin_unlock_irqrestore(&trace_lock, flags);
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

size_t trace_dump(char *buf, size_t size) {
  uint64_t flags;
  size_t pos = 0;
  uint64_t total = 0;

  if (buf == NULL || size == 0) {
    return 0;
  }
  buf[0] = '\0';
  if (!trace_ready) {
    return append_str(buf, size, 0, "trace: disabled\n");
  }

  flags = spin_lock_irqsave(&trace_lock);
  pos = append_str(buf, size, pos, "trace counters:\n");
  for (size_t i = 0; i < TRACE_KIND_COUNT; i++) {
    pos = append_str(buf, size, pos, kind_name((enum trace_kind)i));
    pos = append_str(buf, size, pos, "=");
    pos = append_u64(buf, size, pos, counts[i]);
    pos = append_str(buf, size, pos, "\n");
    total += counts[i];
  }
  pos = append_str(buf, size, pos, "total=");
  pos = append_u64(buf, size, pos, total);
  pos = append_str(buf, size, pos, " seq=");
  pos = append_u64(buf, size, pos, ring_seq);
  pos = append_str(buf, size, pos, "\n");

  /* Dump last up to 32 events. */
  pos = append_str(buf, size, pos, "recent:\n");
  {
    size_t count = ring_seq < 32 ? (size_t)ring_seq : 32;
    size_t start = (ring_head + TRACE_RING_SIZE - count) % TRACE_RING_SIZE;
    for (size_t i = 0; i < count; i++) {
      struct trace_event *e = &ring[(start + i) % TRACE_RING_SIZE];
      pos = append_str(buf, size, pos, "seq=");
      pos = append_u64(buf, size, pos, e->seq);
      pos = append_str(buf, size, pos, " kind=");
      pos = append_str(buf, size, pos, kind_name(e->kind));
      pos = append_str(buf, size, pos, " id=");
      pos = append_u64(buf, size, pos, e->id);
      pos = append_str(buf, size, pos, " a0=");
      pos = append_u64(buf, size, pos, e->arg0);
      pos = append_str(buf, size, pos, " a1=");
      pos = append_u64(buf, size, pos, e->arg1);
      pos = append_str(buf, size, pos, "\n");
    }
  }
  spin_unlock_irqrestore(&trace_lock, flags);
  return pos;
}

bool trace_selftest(void) {
  uint64_t before;
  uint64_t after;

  if (!trace_ready) {
    printk("atto: trace selftest skipped (disabled)\n");
    return true;
  }
  before = trace_count(TRACE_SYSCALL);
  trace_point(TRACE_SYSCALL, 999, 1, 2);
  after = trace_count(TRACE_SYSCALL);
  if (after != before + 1) {
    printk("atto: trace selftest FAILED before=%lu after=%lu\n",
           (unsigned long)before, (unsigned long)after);
    return false;
  }
  printk("atto: trace selftest ok\n");
  return true;
}

#endif

#ifndef ATTO_EMPTY_TU
#define ATTO_EMPTY_TU
#endif
typedef int atto_empty_translation_unit;
