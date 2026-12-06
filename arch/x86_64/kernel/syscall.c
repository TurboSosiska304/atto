/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/compiler.h>
#include <atto/console.h>
#include <atto/cpu.h>
#include <atto/errno.h>
#include <atto/gdt.h>
#include <atto/sched.h>
#include <atto/syscall.h>
#include <atto/user.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MSR_EFER 0xc0000080
#define MSR_STAR 0xc0000081
#define MSR_LSTAR 0xc0000082
#define MSR_FMASK 0xc0000084

#define EFER_SYSCALL_ENABLE (1ULL << 0)
#define SYSCALL_MASK (0x200ULL | 0x400ULL)
#define USER_WRITE_LIMIT 4096

struct syscall_frame {
  uint64_t number;
  uint64_t arg1;
  uint64_t arg2;
  uint64_t arg3;
  uint64_t arg4;
  uint64_t arg5;
  uint64_t arg6;
  uint64_t user_rsp;
  uint64_t user_rip;
  uint64_t user_rflags;
};

volatile uint64_t syscall_user_rsp;
volatile uint64_t syscall_kernel_stack;

extern void syscall_entry(void);
void syscall_dispatch(struct syscall_frame *frame);

static uint64_t read_msr(uint32_t msr) {
  uint32_t low;
  uint32_t high;

  __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(msr));
  return ((uint64_t)high << 32) | low;
}

static void write_msr(uint32_t msr, uint64_t value) {
  uint32_t low = (uint32_t)value;
  uint32_t high = (uint32_t)(value >> 32);

  __asm__ volatile("wrmsr" : : "c"(msr), "a"(low), "d"(high) : "memory");
}

void syscall_init(void) {
  uint64_t efer = read_msr(MSR_EFER);

  write_msr(MSR_EFER, efer | EFER_SYSCALL_ENABLE);
  write_msr(MSR_STAR, ((uint64_t)(GDT_USER_DATA_SELECTOR - 8) << 48) |
                          ((uint64_t)GDT_KERNEL_CODE_SELECTOR << 32));
  write_msr(MSR_LSTAR, (uint64_t)(uintptr_t)syscall_entry);
  write_msr(MSR_FMASK, SYSCALL_MASK);
}

void syscall_set_kernel_stack(uint64_t stack_top) {
  syscall_kernel_stack = stack_top;
}

static int64_t syscall_write(uint64_t fd, const void *buffer, uint64_t count) {
  const char *text = buffer;
  uint64_t index;

  if (fd != 1 && fd != 2)
    return -EINVAL;
  if (buffer == NULL || (uintptr_t)buffer >= (1ULL << 47))
    return -EFAULT;
  if (count > USER_WRITE_LIMIT)
    return -EINVAL;

  for (index = 0; index < count; index++) {
    char value;

    cpu_stac();
    value = text[index];
    cpu_clac();
    console_putc(value);
  }

  return (int64_t)count;
}

ATTO_NORETURN static void syscall_exit(uint64_t status) {
  (void)status;
  user_note_init_exit();
  task_exit();
}

void syscall_dispatch(struct syscall_frame *frame) {
  switch (frame->number) {
  case 1:
    frame->number = (uint64_t)syscall_write(
        frame->arg1, (const void *)frame->arg2, frame->arg3);
    break;
  case 2:
    syscall_exit(frame->arg1);
  default:
    frame->number = (uint64_t)(-ENOSYS);
    break;
  }
}
