/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/compiler.h>
#include <atto/console.h>
#include <atto/cpu.h>
#include <atto/errno.h>
#include <atto/gdt.h>
#include <atto/paging.h>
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
#define USER_IO_LIMIT 4096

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
  if (count > USER_IO_LIMIT)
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

static bool copy_user_string(char *destination, const char *source,
                             size_t maximum) {
  size_t index = 0;

  if (source == NULL || (uintptr_t)source >= (1ULL << 47) || maximum == 0)
    return false;

  cpu_stac();
  while (index + 1 < maximum) {
    char value = source[index];

    destination[index] = value;
    index++;
    if (value == '\0')
      break;
  }
  cpu_clac();

  return index > 0 && destination[index - 1] == '\0';
}

static int64_t syscall_read(uint64_t fd, void *buffer, uint64_t count) {
  char value;

  if (fd != 0)
    return -EINVAL;
  if (buffer == NULL || (uintptr_t)buffer >= (1ULL << 47))
    return -EFAULT;
  if (count == 0)
    return 0;
  if (count > USER_IO_LIMIT)
    count = USER_IO_LIMIT;

  cpu_enable_interrupts();
  while (!console_try_read(&value))
    __asm__ volatile("pause");
  cpu_disable_interrupts();

  cpu_stac();
  *(char *)buffer = value;
  cpu_clac();

  return 1;
}

static bool syscall_execve(struct syscall_frame *frame) {
  char path[128];
  uint64_t cr3;
  uint64_t entry;
  uint64_t stack;

  if (!copy_user_string(path, (const char *)frame->arg1, sizeof(path)))
    return false;

  if (!user_load_program(path, &cr3, &entry, &stack))
    return false;

  task_set_current_cr3(cr3);
  paging_switch(cr3);

  frame->user_rip = entry;
  frame->user_rsp = stack;
  frame->user_rflags = 0x202;
  frame->number = 0;
  return true;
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
  case 3:
    frame->number =
        (uint64_t)syscall_read(frame->arg1, (void *)frame->arg2, frame->arg3);
    break;
  case 4:
    if (!syscall_execve(frame))
      frame->number = (uint64_t)(-ENOENT);
    break;
  default:
    frame->number = (uint64_t)(-ENOSYS);
    break;
  }
}
