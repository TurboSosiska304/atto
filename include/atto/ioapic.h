/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/boot.h>

#include <stdbool.h>
#include <stdint.h>

/**
 * Initialize the IOAPIC from ACPI MADT information.
 *
 * \returns true if at least one IOAPIC was mapped.
 */
bool ioapic_init(const struct boot_info *boot);

/** Returns true when IOAPIC routing is available. */
bool ioapic_available(void);

/**
 * Route a legacy ISA IRQ through the IOAPIC to a LAPIC vector.
 *
 * The helper resolves ISA IRQ overrides, allocates a vector with irq_alloc(),
 * programs the IOAPIC redirection entry (fixed delivery, physical destination,
 * edge/level and polarity from the MADT override or ISA defaults), unmasks it,
 * and returns the allocated vector.
 *
 * \returns the allocated vector, or -1 on failure.
 */
int ioapic_route_isa_irq(uint8_t isa_irq, void (*handler)(void *),
                         void *context);

/**
 * Route a GSI through the IOAPIC to a LAPIC vector.
 *
 * \returns the allocated vector, or -1 on failure.
 */
int ioapic_route_gsi(uint32_t gsi, bool level, bool active_low,
                     void (*handler)(void *), void *context);

/** Mask or unmask a routed GSI. */
void ioapic_mask_gsi(uint32_t gsi, bool masked);
