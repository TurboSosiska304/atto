/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/compiler.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

ATTO_NORETURN void cpu_halt_forever(void);
void cpu_disable_interrupts(void);
void cpu_enable_interrupts(void);
void cpu_wait_for_interrupt(void);
uint64_t cpu_save_flags(void);
void cpu_restore_flags(uint64_t flags);
void cpu_set_kernel_stack(uint64_t stack_top);
void cpu_enable_hardening(void);
bool cpu_smep_enabled(void);
bool cpu_smap_enabled(void);
bool cpu_has_rdrand(void);
bool cpu_has_rdseed(void);
bool cpu_fill_random(void *buf, size_t len);
void cpu_stac(void);
void cpu_clac(void);

static inline void cpu_relax(void) {
  __asm__ volatile("pause");
}

static inline void cpu_memory_barrier(void) {
  __asm__ volatile("mfence" : : : "memory");
}

static inline void cpu_io_barrier(void) {
  __asm__ volatile("" : : : "memory");
}
