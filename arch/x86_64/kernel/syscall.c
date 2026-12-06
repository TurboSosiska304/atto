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
#include <atto/string.h>
#include <atto/syscall.h>
#include <atto/user.h>
#include <atto/vfs.h>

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
#define USER_BUFFER_SIZE 256
#define USER_ADDRESS_LIMIT (1ULL << 47)

#define USER_O_ACCMODE 3
#define USER_O_WRONLY 1
#define USER_O_RDWR 2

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
  uint64_t rbx;
  uint64_t rbp;
  uint64_t r12;
  uint64_t r13;
  uint64_t r14;
  uint64_t r15;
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

static bool valid_user_pointer(const void *pointer, uint64_t count) {
  uintptr_t address = (uintptr_t)pointer;

  if (pointer == NULL || address >= USER_ADDRESS_LIMIT)
    return false;

  return count <= USER_ADDRESS_LIMIT - address;
}

static bool copy_user_string(char *destination, const char *source,
                             size_t maximum) {
  size_t index = 0;

  if (source == NULL || (uintptr_t)source >= USER_ADDRESS_LIMIT || maximum == 0)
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

static int64_t syscall_write(uint64_t fd, const void *buffer, uint64_t count) {
  uint8_t temporary[USER_BUFFER_SIZE];
  uint64_t total = 0;
  struct task_file *file;

  if (!valid_user_pointer(buffer, count))
    return -EFAULT;
  if (count > USER_IO_LIMIT)
    return -EINVAL;

  if (fd == 1 || fd == 2) {
    uint64_t index;

    for (index = 0; index < count; index++) {
      char value;

      cpu_stac();
      value = ((const char *)buffer)[index];
      cpu_clac();
      console_putc(value);
    }

    return (int64_t)count;
  }

  file = task_get_file((int)fd);
  if (file == NULL || file->node == NULL || (file->flags & TASK_FD_WRITE) == 0)
    return -EBADF;

  while (total < count) {
    uint64_t chunk = count - total;
    int64_t written;

    if (chunk > sizeof(temporary))
      chunk = sizeof(temporary);

    cpu_stac();
    memcpy(temporary, (const uint8_t *)buffer + total, (size_t)chunk);
    cpu_clac();

    written =
        vfs_write(file->node, temporary, (size_t)chunk, (size_t)file->offset);
    if (written < 0)
      return written;
    if (written == 0)
      break;

    file->offset += (uint64_t)written;
    total += (uint64_t)written;

    if ((uint64_t)written < chunk)
      break;
  }

  return (int64_t)total;
}

static int64_t syscall_read(uint64_t fd, void *buffer, uint64_t count) {
  uint8_t temporary[USER_BUFFER_SIZE];
  uint64_t total = 0;
  struct task_file *file;

  if (!valid_user_pointer(buffer, count))
    return -EFAULT;
  if (count == 0)
    return 0;
  if (count > USER_IO_LIMIT)
    count = USER_IO_LIMIT;

  if (fd == 0) {
    char value;

    cpu_enable_interrupts();
    while (!console_try_read(&value))
      __asm__ volatile("pause");
    cpu_disable_interrupts();

    cpu_stac();
    *(char *)buffer = value;
    cpu_clac();

    return 1;
  }

  file = task_get_file((int)fd);
  if (file == NULL || file->node == NULL || (file->flags & TASK_FD_READ) == 0)
    return -EBADF;

  while (total < count) {
    uint64_t chunk = count - total;
    int64_t bytes;

    if (chunk > sizeof(temporary))
      chunk = sizeof(temporary);

    bytes =
        vfs_read(file->node, temporary, (size_t)chunk, (size_t)file->offset);
    if (bytes < 0)
      return bytes;
    if (bytes == 0)
      break;

    cpu_stac();
    memcpy((uint8_t *)buffer + total, temporary, (size_t)bytes);
    cpu_clac();

    file->offset += (uint64_t)bytes;
    total += (uint64_t)bytes;

    if ((uint64_t)bytes < chunk)
      break;
  }

  return (int64_t)total;
}

static int64_t syscall_open(const char *path, uint64_t flags) {
  char kernel_path[128];
  struct vfs_node *node;
  uint32_t mode = (uint32_t)(flags & USER_O_ACCMODE);
  uint32_t access;
  uint32_t file_flags = 0;

  if (!copy_user_string(kernel_path, path, sizeof(kernel_path)))
    return -EFAULT;

  node = vfs_lookup(kernel_path);
  if (node == NULL)
    return -ENOENT;

  if (mode == 0)
    access = VFS_ACCESS_READ;
  else if (mode == USER_O_WRONLY)
    access = VFS_ACCESS_WRITE;
  else if (mode == USER_O_RDWR)
    access = VFS_ACCESS_READ | VFS_ACCESS_WRITE;
  else
    return -EINVAL;

  if (!vfs_access(node, task_current_uid(), task_current_gid(), access))
    return -EACCES;

  if ((access & VFS_ACCESS_READ) != 0)
    file_flags |= TASK_FD_READ;
  if ((access & VFS_ACCESS_WRITE) != 0)
    file_flags |= TASK_FD_WRITE;

  return task_alloc_file(node, file_flags);
}

static int64_t syscall_close(uint64_t fd) {
  return task_close_file((int)fd);
}

static int64_t syscall_fork(struct syscall_frame *frame) {
  uint64_t child_cr3 = paging_copy_address_space(task_current_cr3());
  struct user_context context;
  struct task *child;

  if (child_cr3 == 0)
    return -ENOMEM;

  context.rip = frame->user_rip;
  context.rsp = frame->user_rsp;
  context.rflags = 0x202;
  context.rax = 0;
  context.rbx = frame->rbx;
  context.rbp = frame->rbp;
  context.r12 = frame->r12;
  context.r13 = frame->r13;
  context.r14 = frame->r14;
  context.r15 = frame->r15;

  child = task_fork_current(child_cr3, &context);
  if (child == NULL)
    return -ENOMEM;

  return (int64_t)task_pid(child);
}

static int64_t syscall_wait(int *status) {
  int kernel_status;
  int pid;

  if (status != NULL && (uintptr_t)status >= USER_ADDRESS_LIMIT)
    return -EFAULT;

  pid = task_wait_for_child(&kernel_status);
  if (pid < 0)
    return pid;

  if (status != NULL) {
    cpu_stac();
    *status = kernel_status;
    cpu_clac();
  }

  return pid;
}

static int64_t syscall_execve(struct syscall_frame *frame) {
  char path[128];
  struct vfs_node *node;
  uint64_t cr3;
  uint64_t entry;
  uint64_t stack;

  if (!copy_user_string(path, (const char *)frame->arg1, sizeof(path)))
    return -EFAULT;

  node = vfs_lookup(path);
  if (node == NULL)
    return -ENOENT;

  if (!vfs_access(node, task_current_uid(), task_current_gid(),
                  VFS_ACCESS_EXEC))
    return -EACCES;

  if (!user_load_program(path, &cr3, &entry, &stack))
    return -ENOENT;

  task_set_current_cr3(cr3);
  paging_switch(cr3);

  frame->user_rip = entry;
  frame->user_rsp = stack;
  frame->user_rflags = 0x202;
  frame->number = 0;
  return 0;
}

ATTO_NORETURN static void syscall_exit(uint64_t status) {
  task_exit((int)status);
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
  case 4: {
    int64_t result = syscall_execve(frame);

    if (result < 0)
      frame->number = (uint64_t)result;
    break;
  }
  case 5:
    frame->number =
        (uint64_t)syscall_open((const char *)frame->arg1, frame->arg2);
    break;
  case 6:
    frame->number = (uint64_t)syscall_close(frame->arg1);
    break;
  case 7:
    frame->number = (uint64_t)syscall_fork(frame);
    break;
  case 8:
    frame->number = (uint64_t)syscall_wait((int *)frame->arg1);
    break;
  case 9:
    frame->number = task_current_pid();
    break;
  case 10:
    frame->number = task_current_uid();
    break;
  case 11:
    frame->number =
        (uint64_t)(int64_t)task_current_setuid((uint32_t)frame->arg1);
    break;
  default:
    frame->number = (uint64_t)(-ENOSYS);
    break;
  }
}
