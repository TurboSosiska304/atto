/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/cpu.h>

void cpu_disable_interrupts(void) {
  __asm__ volatile("cli" : : : "memory");
}

void cpu_enable_interrupts(void) {
  __asm__ volatile("sti" : : : "memory");
}

void cpu_wait_for_interrupt(void) {
  __asm__ volatile("hlt" : : : "memory");
}

uint64_t cpu_save_flags(void) {
  uint64_t flags;

  __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) : : "memory");
  return flags;
}

void cpu_restore_flags(uint64_t flags) {
  if ((flags & (1ULL << 9)) != 0)
    __asm__ volatile("sti" : : : "memory");
  else
    __asm__ volatile("cli" : : : "memory");
}

ATTO_NORETURN void cpu_halt_forever(void) {
  for (;;) {
    __asm__ volatile("cli; hlt" : : : "memory");
  }
}
