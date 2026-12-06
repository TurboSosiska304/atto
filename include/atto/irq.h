/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdint.h>

#define IRQ_BASE_VECTOR 48
#define IRQ_COUNT 16

/**
 * Allocate a device interrupt vector and install a handler.
 *
 * The handler runs with interrupts disabled and must acknowledge the device.
 * The LAPIC EOI is sent by the common dispatcher after the handler returns.
 *
 * \param handler handler to call
 * \param context opaque pointer passed to the handler
 *
 * \returns the vector (IRQ_BASE_VECTOR..IRQ_BASE_VECTOR+IRQ_COUNT-1), or -1
 */
int irq_alloc(void (*handler)(void *), void *context);

/** Release a vector previously returned by irq_alloc(). */
void irq_free(int vector);
