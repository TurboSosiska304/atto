/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/irq.h>
#include <atto/lapic.h>

#include <stddef.h>
#include <stdint.h>

static void (*handlers[IRQ_COUNT])(void *);
static void *contexts[IRQ_COUNT];

int irq_alloc(void (*handler)(void *), void *context) {
  int index;

  if (handler == NULL)
    return -1;

  for (index = 0; index < IRQ_COUNT; index++) {
    if (handlers[index] != NULL)
      continue;

    handlers[index] = handler;
    contexts[index] = context;
    return IRQ_BASE_VECTOR + index;
  }

  return -1;
}

void irq_free(int vector) {
  int index = vector - IRQ_BASE_VECTOR;

  if (index < 0 || index >= IRQ_COUNT)
    return;

  handlers[index] = NULL;
  contexts[index] = NULL;
}

void irq_handler(uint64_t vector) {
  int index = (int)vector - IRQ_BASE_VECTOR;

  if (index >= 0 && index < IRQ_COUNT && handlers[index] != NULL)
    handlers[index](contexts[index]);

  lapic_eoi();
}
