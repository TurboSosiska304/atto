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
#include <atto/smp.h>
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

  {
    struct cpu_local *cpu = cpu_local();
    uint32_t cpu_idx = cpu != NULL ? cpu->cpu_index : 0xFFFFFFFFU;
    uint32_t pid = task_current_pid();
    uint32_t tid = task_current_tid();
    const char *name_str = task_current_name();
    uint64_t *sp = (uint64_t *)frame->rsp;

    printk("atto: cpu=%u pid=%u tid=%u name=%s rsp=%p cs=%p\n", cpu_idx, pid,
           tid, name_str != NULL ? name_str : "?", (void *)frame->rsp,
           (void *)frame->cs);
    printk("atto: handler=%p\n", (void *)exception_handler);
    if (((uint64_t)sp & 0x7) == 0 && frame->rsp != 0) {
      printk("atto: stack[0]=%p [1]=%p [2]=%p [3]=%p\n", (void *)sp[0],
             (void *)sp[1], (void *)sp[2], (void *)sp[3]);
      printk("atto: stack[4]=%p [5]=%p [6]=%p [7]=%p\n", (void *)sp[4],
             (void *)sp[5], (void *)sp[6], (void *)sp[7]);
    }
  }
  panic("exception %u (%s) error=0x%x rip=%p", vector, name,
        (unsigned int)frame->error_code, (void *)frame->rip);
}
