/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/irq.h>
#include <atto/lapic.h>
#include <atto/spinlock.h>

#include <stddef.h>
#include <stdint.h>

static void (*handlers[IRQ_COUNT])(void *);
static void *contexts[IRQ_COUNT];
static struct spinlock irq_lock = SPINLOCK_INIT("irq");

int irq_alloc(void (*handler)(void *), void *context) {
  int index;
  uint64_t flags;

  if (handler == NULL)
    return -1;

  flags = spin_lock_irqsave(&irq_lock);
  for (index = 0; index < IRQ_COUNT; index++) {
    if (handlers[index] != NULL)
      continue;

    handlers[index] = handler;
    contexts[index] = context;
    spin_unlock_irqrestore(&irq_lock, flags);
    return IRQ_BASE_VECTOR + index;
  }

  spin_unlock_irqrestore(&irq_lock, flags);
  return -1;
}

void irq_free(int vector) {
  int index = vector - IRQ_BASE_VECTOR;
  uint64_t flags;

  if (index < 0 || index >= IRQ_COUNT)
    return;

  flags = spin_lock_irqsave(&irq_lock);
  handlers[index] = NULL;
  contexts[index] = NULL;
  spin_unlock_irqrestore(&irq_lock, flags);
}

void irq_handler(uint64_t vector) {
  int index = (int)vector - IRQ_BASE_VECTOR;
  void (*handler)(void *) = NULL;
  void *context = NULL;

  if (index >= 0 && index < IRQ_COUNT) {
    uint64_t flags = spin_lock_irqsave(&irq_lock);
    handler = handlers[index];
    context = contexts[index];
    spin_unlock_irqrestore(&irq_lock, flags);
  }

  if (handler != NULL)
    handler(context);

  lapic_eoi();
}
