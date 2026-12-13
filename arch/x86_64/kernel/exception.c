/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/compiler.h>
#include <atto/errno.h>
#include <atto/exception.h>
#include <atto/paging.h>
#include <atto/panic.h>
#include <atto/printk.h>
#include <atto/sched.h>
#include <atto/signal.h>
#include <atto/vma.h>

#include <stdint.h>

static const char *const exception_names[32] = {
    "divide error",
    "debug",
    "non-maskable interrupt",
    "breakpoint",
    "overflow",
    "bound range exceeded",
    "invalid opcode",
    "device not available",
    "double fault",
    "coprocessor segment overrun",
    "invalid TSS",
    "segment not present",
    "stack-segment fault",
    "general protection fault",
    "page fault",
    "reserved",
    "x87 floating-point exception",
    "alignment check",
    "machine check",
    "SIMD floating-point exception",
    "virtualization exception",
    "control protection exception",
    "reserved",
    "reserved",
    "reserved",
    "reserved",
    "reserved",
    "reserved",
    "hypervisor injection exception",
    "VMM communication exception",
    "security exception",
    "reserved",
};

static uint64_t read_cr2(void) {
  uint64_t value;

  __asm__ volatile("mov %%cr2, %0" : "=r"(value));
  return value;
}

bool exception_handler(struct interrupt_frame *frame) {
  const char *name;
  uint32_t vector = (uint32_t)frame->vector;

  name = vector < 32 ? exception_names[vector] : "unknown";

  if (vector == 14) {
    uint64_t address = read_cr2();
    bool user = (frame->cs & 3) == 3;

    if (paging_handle_cow(address))
      return true;

    {
      struct task_mm *mm = task_current_mm();
      int rc = vma_handle_fault(mm, address, frame->error_code);

      if (rc == 0)
        return true;

      printk("atto: page fault address=%p error=0x%x%s\n", (void *)address,
             (unsigned int)frame->error_code, rc == -EFAULT ? " (no vma)" : "");
      if (user)
        task_exit(SIGSEGV);
    }
  } else if ((frame->cs & 3) == 3) {
    printk("atto: user exception %u (%s) error=0x%x rip=%p\n", vector, name,
           (unsigned int)frame->error_code, (void *)frame->rip);
    task_exit(SIGSEGV);
  }

  panic("exception %u (%s) error=0x%x rip=%p", vector, name,
        (unsigned int)frame->error_code, (void *)frame->rip);
}
