/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/cpu.h>
#include <atto/gdt.h>
#include <atto/syscall.h>

#include <stdbool.h>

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

void cpu_set_kernel_stack(uint64_t stack_top) {
  tss_set_kernel_stack(stack_top);
  syscall_set_kernel_stack(stack_top);
}

static bool smep_enabled;
static bool smap_enabled;

static void cpuid(uint32_t leaf, uint32_t subleaf, uint32_t *eax, uint32_t *ebx,
                  uint32_t *ecx, uint32_t *edx) {
  __asm__ volatile("cpuid"
                   : "=a"(*eax), "=b"(*ebx), "=c"(*ecx), "=d"(*edx)
                   : "a"(leaf), "c"(subleaf));
}

void cpu_enable_hardening(void) {
  uint32_t eax;
  uint32_t ebx;
  uint32_t ecx;
  uint32_t edx;
  uint64_t cr0;
  uint64_t cr4;

  __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
  cr0 &= ~(1ULL << 2); /* EM */
  cr0 |= (1ULL << 1);  /* MP */
  __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");

  __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
  cr4 |= (1ULL << 9);  /* OSFXSR */
  cr4 |= (1ULL << 10); /* OSXMMEXCPT */

  cpuid(0, 0, &eax, &ebx, &ecx, &edx);
  if (eax >= 7) {
    cpuid(7, 0, &eax, &ebx, &ecx, &edx);

    if ((ebx & (1U << 7)) != 0) {
      cr4 |= 1ULL << 20;
      smep_enabled = true;
    }

    if ((ebx & (1U << 20)) != 0) {
      cr4 |= 1ULL << 21;
      smap_enabled = true;
    }
  }

  __asm__ volatile("mov %0, %%cr4" : : "r"(cr4) : "memory");
}

bool cpu_smep_enabled(void) {
  return smep_enabled;
}

bool cpu_smap_enabled(void) {
  return smap_enabled;
}

void cpu_stac(void) {
  if (smap_enabled)
    __asm__ volatile("stac" : : : "memory");
}

void cpu_clac(void) {
  if (smap_enabled)
    __asm__ volatile("clac" : : : "memory");
}

ATTO_NORETURN void cpu_halt_forever(void) {
  for (;;) {
    __asm__ volatile("cli; hlt" : : : "memory");
  }
}
