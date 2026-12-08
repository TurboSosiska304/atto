/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define LAPIC_TIMER_HZ 100U

bool lapic_init(void);
void lapic_init_ap(void);
bool lapic_available(void);
uint32_t lapic_id(void);
uint32_t lapic_version(void);

uint32_t lapic_timer_calibrate(void);
uint32_t lapic_timer_initial_count(void);
uint32_t lapic_timer_bus_hz(void);
void lapic_timer_start(uint32_t initial_count);
void lapic_timer_stop(void);
uint64_t lapic_timer_ticks(void);

void lapic_eoi(void);

void lapic_send_ipi(uint32_t apic_id, uint8_t vector);
void lapic_send_init(uint32_t apic_id);
void lapic_send_sipi(uint32_t apic_id, uint8_t vector);
