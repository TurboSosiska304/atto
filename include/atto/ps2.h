/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>

/**
 * Initialize the i8042 PS/2 controller and keyboard.
 *
 * The driver is polled (no IRQ routing). It is safe to call when no
 * controller is present.
 */
void ps2_init(void);

/** Poll the PS/2 keyboard and inject decoded ASCII into the console. */
void ps2_poll(void);

/**
 * Route PS/2 keyboard/mouse IRQs through the IOAPIC.
 *
 * Enables controller IRQ1/IRQ12 bits when routing succeeds. Polling remains
 * active as a fallback when routing is unavailable.
 */
void ps2_enable_irqs(void);

/** Returns true when PS/2 keyboard input is interrupt-driven. */
bool ps2_irq_active(void);
