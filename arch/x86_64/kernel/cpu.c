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

ATTO_NORETURN void cpu_halt_forever(void) {
  for (;;) {
    __asm__ volatile("cli; hlt" : : : "memory");
  }
}
