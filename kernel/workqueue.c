/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

/*
 * A deliberately small workqueue: one kernel worker thread and a FIFO of
 * callbacks. It exists so page-cache writeback and deferred freeing have a
 * context that may block, without turning the caller into that context.
 *
 * The worker polls the queue once per tick when idle. A wait queue would be
 * cheaper, but the scheduler does not expose one outside its own file yet;
 * this keeps the mechanism small and easy to audit.
 */

#include <atto/printk.h>
#include <atto/sched.h>
#include <atto/slab.h>
#include <atto/spinlock.h>
#include <atto/workqueue.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct work_item {
  void (*fn)(void *arg);
  void *arg;
  struct work_item *next;
};

static struct spinlock workqueue_lock = SPINLOCK_INIT("workqueue");
static struct work_item *work_head;
static struct work_item *work_tail;
static size_t work_count;
static uint64_t work_done;
static bool workqueue_ready;

static bool dequeue(struct work_item **item) {
  uint64_t flags = spin_lock_irqsave(&workqueue_lock);
  struct work_item *head = work_head;

  if (head == NULL) {
    spin_unlock_irqrestore(&workqueue_lock, flags);
    return false;
  }
  work_head = head->next;
  if (work_head == NULL)
    work_tail = NULL;
  work_count--;
  spin_unlock_irqrestore(&workqueue_lock, flags);
  *item = head;
  return true;
}

static void workqueue_worker(void *arg) {
  (void)arg;

  for (;;) {
    struct work_item *item;

    if (!dequeue(&item)) {
      (void)sched_sleep_until(sched_ticks() + 1);
      continue;
    }
    item->fn(item->arg);
    kfree(item);
    {
      uint64_t flags = spin_lock_irqsave(&workqueue_lock);

      work_done++;
      spin_unlock_irqrestore(&workqueue_lock, flags);
    }
  }
}

bool workqueue_queue(void (*fn)(void *arg), void *arg) {
  struct work_item *item;
  uint64_t flags;

  if (!workqueue_ready || fn == NULL)
    return false;
  item = kmalloc(sizeof(*item));
  if (item == NULL)
    return false;
  item->fn = fn;
  item->arg = arg;
  item->next = NULL;

  flags = spin_lock_irqsave(&workqueue_lock);
  if (work_tail != NULL)
    work_tail->next = item;
  else
    work_head = item;
  work_tail = item;
  work_count++;
  spin_unlock_irqrestore(&workqueue_lock, flags);
  return true;
}

static volatile uint64_t selftest_seen;

static void selftest_item(void *arg) {
  (void)arg;
  selftest_seen = 1;
}

bool workqueue_selftest(void) {
  unsigned int spins = 0;

  selftest_seen = 0;
  if (!workqueue_queue(selftest_item, NULL))
    return false;
  /* The timer may not be running yet, so yield instead of sleeping. */
  while (selftest_seen == 0 && spins < 100000) {
    schedule();
    spins++;
  }
  return selftest_seen != 0;
}

bool workqueue_init(void) {
  struct task *worker;

  if (workqueue_ready)
    return true;
  worker = task_create("kworker", workqueue_worker, NULL, 0);
  if (worker == NULL)
    return false;
  workqueue_ready = true;
  printk("atto: workqueue started\n");
  return true;
}

size_t workqueue_pending(void) {
  size_t count;
  uint64_t flags = spin_lock_irqsave(&workqueue_lock);

  count = work_count;
  spin_unlock_irqrestore(&workqueue_lock, flags);
  return count;
}

uint64_t workqueue_processed(void) {
  uint64_t count;
  uint64_t flags = spin_lock_irqsave(&workqueue_lock);

  count = work_done;
  spin_unlock_irqrestore(&workqueue_lock, flags);
  return count;
}
