/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/compiler.h>
#include <atto/console.h>
#include <atto/cpu.h>
#include <atto/errno.h>
#include <atto/file.h>
#include <atto/gdt.h>
#include <atto/net.h>
#include <atto/paging.h>
#include <atto/pipe.h>
#include <atto/sched.h>
#include <atto/smp.h>
#include <atto/socket.h>
#include <atto/stat.h>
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
#define IA32_FS_BASE 0xc0000100

#define EFER_SYSCALL_ENABLE (1ULL << 0)
#define SYSCALL_MASK (0x200ULL | 0x400ULL)
#define USER_IO_LIMIT 4096
#define USER_BUFFER_SIZE 256
#define USER_ADDRESS_LIMIT (1ULL << 47)

#define USER_O_ACCMODE 3
#define USER_O_WRONLY 1
#define USER_O_RDWR 2
#define USER_O_CREAT 0x40
#define USER_MSG_DONTWAIT 0x40
#define PATH_BUFFER_SIZE 256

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

static bool normalize_path(const char *input, char *output, size_t size) {
  const char *parts[32];
  size_t lengths[32];
  size_t count = 0;
  const char *cursor = input;
  size_t position = 0;
  size_t index;

  while (*cursor != '\0') {
    const char *start;
    size_t length;

    while (*cursor == '/')
      cursor++;
    if (*cursor == '\0')
      break;

    start = cursor;
    while (*cursor != '\0' && *cursor != '/')
      cursor++;
    length = (size_t)(cursor - start);

    if (length == 1 && start[0] == '.')
      continue;
    if (length == 2 && start[0] == '.' && start[1] == '.') {
      if (count != 0)
        count--;
      continue;
    }
    if (count == 32)
      return false;
    parts[count] = start;
    lengths[count] = length;
    count++;
  }

  if (size < 2)
    return false;

  output[position++] = '/';
  for (index = 0; index < count; index++) {
    if (position > 1) {
      if (position + 1 >= size)
        return false;
      output[position++] = '/';
    }
    if (position + lengths[index] >= size)
      return false;
    memcpy(output + position, parts[index], lengths[index]);
    position += lengths[index];
  }
  output[position] = '\0';
  return true;
}

static bool resolve_path(const char *path, char *output, size_t size) {
  char combined[PATH_BUFFER_SIZE];
  const char *cwd = task_current_cwd();
  size_t cwd_length;
  size_t path_length;
  size_t position;

  if (path == NULL || path[0] == '\0')
    return false;

  path_length = strlen(path);
  if (path[0] == '/') {
    if (path_length + 1 > sizeof(combined))
      return false;
    memcpy(combined, path, path_length + 1);
  } else {
    cwd_length = strlen(cwd);
    if (cwd_length + 1 + path_length + 1 > sizeof(combined))
      return false;
    memcpy(combined, cwd, cwd_length);
    position = cwd_length;
    if (position == 0 || combined[position - 1] != '/')
      combined[position++] = '/';
    memcpy(combined + position, path, path_length + 1);
  }

  return normalize_path(combined, output, size);
}

static bool split_parent(const char *path, char *parent, size_t parent_size,
                         const char **name) {
  const char *last = NULL;
  const char *cursor;
  size_t length;

  for (cursor = path; *cursor != '\0'; cursor++) {
    if (*cursor == '/')
      last = cursor;
  }

  if (last == NULL || last[1] == '\0')
    return false;

  length = (size_t)(last - path);
  if (length == 0) {
    if (parent_size < 2)
      return false;
    parent[0] = '/';
    parent[1] = '\0';
  } else {
    if (length + 1 > parent_size)
      return false;
    memcpy(parent, path, length);
    parent[length] = '\0';
  }

  *name = last + 1;
  return true;
}

static int64_t syscall_write(uint64_t fd, const void *buffer, uint64_t count) {
  uint8_t temporary[USER_BUFFER_SIZE];
  uint64_t total = 0;
  struct file *file = task_get_file((int)fd);

  if (!valid_user_pointer(buffer, count))
    return -EFAULT;
  if (count > USER_IO_LIMIT)
    return -EINVAL;
  if (file == NULL || (file->flags & FILE_WRITE) == 0)
    return -EBADF;

  if (file->type == FILE_SOCKET) {
    uint8_t temporary[NET_MAX_PAYLOAD];

    if (count > NET_MAX_PAYLOAD)
      return -EMSGSIZE;

    cpu_stac();
    memcpy(temporary, buffer, (size_t)count);
    cpu_clac();

    return net_socket_sendto(file->socket, 0, NULL, 0, temporary,
                             (size_t)count);
  }

  if (file->type == FILE_CONSOLE) {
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

  while (total < count) {
    uint64_t chunk = count - total;
    int64_t written;

    if (chunk > sizeof(temporary))
      chunk = sizeof(temporary);

    cpu_stac();
    memcpy(temporary, (const uint8_t *)buffer + total, (size_t)chunk);
    cpu_clac();

    if (file->type == FILE_VFS) {
      written =
          vfs_write(file->node, temporary, (size_t)chunk, (size_t)file->offset);
    } else if (file->type == FILE_BLOCK) {
      written = block_write_bytes(file->block, file->offset, temporary,
                                  (size_t)chunk);
    } else if (file->type == FILE_PIPE) {
      written = pipe_write(file->pipe, temporary, (size_t)chunk);
      if (written == -EAGAIN) {
        cpu_enable_interrupts();
        cpu_wait_for_interrupt();
        cpu_disable_interrupts();
        continue;
      }
    } else {
      return -EBADF;
    }

    if (written < 0)
      return written;
    if (written == 0)
      break;

    file->offset += (uint64_t)written;
    total += (uint64_t)written;

    if (file->type == FILE_VFS && (uint64_t)written < chunk)
      break;
  }

  return (int64_t)total;
}

static int64_t syscall_read(uint64_t fd, void *buffer, uint64_t count) {
  uint8_t temporary[USER_BUFFER_SIZE];
  uint64_t total = 0;
  struct file *file = task_get_file((int)fd);

  if (!valid_user_pointer(buffer, count))
    return -EFAULT;
  if (count == 0)
    return 0;
  if (count > USER_IO_LIMIT)
    count = USER_IO_LIMIT;
  if (file == NULL || (file->flags & FILE_READ) == 0)
    return -EBADF;

  if (file->type == FILE_SOCKET) {
    uint8_t temporary[NET_MAX_PAYLOAD];
    uint8_t address[16];
    int family = 0;
    uint16_t port = 0;
    int64_t result;

    if (count > NET_MAX_PAYLOAD)
      count = NET_MAX_PAYLOAD;

    for (;;) {
      result = net_socket_recvfrom(file->socket, temporary, (size_t)count,
                                   &family, address, &port);
      if (result != -EAGAIN)
        break;
      cpu_enable_interrupts();
      net_poll();
      cpu_disable_interrupts();
    }

    if (result < 0)
      return result;

    cpu_stac();
    memcpy(buffer, temporary, (size_t)result);
    cpu_clac();
    return result;
  }

  if (file->type == FILE_CONSOLE) {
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

  while (total < count) {
    uint64_t chunk = count - total;
    int64_t bytes;

    if (chunk > sizeof(temporary))
      chunk = sizeof(temporary);

    if (file->type == FILE_VFS) {
      bytes =
          vfs_read(file->node, temporary, (size_t)chunk, (size_t)file->offset);
    } else if (file->type == FILE_BLOCK) {
      bytes =
          block_read_bytes(file->block, file->offset, temporary, (size_t)chunk);
    } else if (file->type == FILE_PIPE) {
      bytes = pipe_read(file->pipe, temporary, (size_t)chunk);
      if (bytes == -EAGAIN) {
        cpu_enable_interrupts();
        cpu_wait_for_interrupt();
        cpu_disable_interrupts();
        continue;
      }
    } else {
      return -EBADF;
    }

    if (bytes < 0)
      return bytes;
    if (bytes == 0)
      break;

    cpu_stac();
    memcpy((uint8_t *)buffer + total, temporary, (size_t)bytes);
    cpu_clac();

    if (file->type == FILE_VFS || file->type == FILE_BLOCK)
      file->offset += (uint64_t)bytes;
    total += (uint64_t)bytes;

    if (file->type == FILE_VFS && (uint64_t)bytes < chunk)
      break;
  }

  return (int64_t)total;
}

static int64_t syscall_open(const char *path, uint64_t flags) {
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  struct vfs_node *node;
  struct file *file;
  uint32_t mode = (uint32_t)(flags & USER_O_ACCMODE);
  uint32_t access;
  uint32_t file_flags = 0;
  int fd;

  if (!copy_user_string(user_path, path, sizeof(user_path)))
    return -EFAULT;
  if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
    return -ENAMETOOLONG;

  node = vfs_lookup(kernel_path);
  if (node == NULL && (flags & USER_O_CREAT) != 0) {
    node = vfs_create_mode(kernel_path, VFS_FILE, 0644);
    if (node == NULL)
      return -EACCES;
  }
  if (node == NULL)
    return -ENOENT;
  if (vfs_type_of(node) == VFS_DIR)
    return -EISDIR;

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
    file_flags |= FILE_READ;
  if ((access & VFS_ACCESS_WRITE) != 0)
    file_flags |= FILE_WRITE;

  file = vfs_type_of(node) == VFS_BLOCK
             ? file_alloc_block(vfs_block_device(node), file_flags)
             : file_alloc_vfs(node, file_flags);
  if (file == NULL)
    return -ENOMEM;

  fd = task_alloc_file(file);
  if (fd < 0)
    file_unref(file);
  return fd;
}

static int64_t syscall_pipe(int *user_fds) {
  struct pipe *pipe;
  struct file *read_file;
  struct file *write_file;
  int read_fd;
  int write_fd;

  if (!valid_user_pointer(user_fds, 2 * sizeof(int)))
    return -EFAULT;

  pipe = pipe_alloc();
  if (pipe == NULL)
    return -ENOMEM;

  read_file = file_alloc_pipe(pipe, FILE_READ);
  write_file = file_alloc_pipe(pipe, FILE_WRITE);
  if (read_file == NULL || write_file == NULL) {
    file_unref(read_file);
    file_unref(write_file);
    if (read_file == NULL && write_file == NULL)
      pipe_free(pipe);
    return -ENOMEM;
  }

  read_fd = task_alloc_file(read_file);
  if (read_fd < 0) {
    file_unref(read_file);
    file_unref(write_file);
    return read_fd;
  }

  write_fd = task_alloc_file(write_file);
  if (write_fd < 0) {
    task_close_file(read_fd);
    file_unref(write_file);
    return write_fd;
  }

  cpu_stac();
  user_fds[0] = read_fd;
  user_fds[1] = write_fd;
  cpu_clac();
  return 0;
}

static int64_t syscall_dup(uint64_t oldfd) {
  return task_dup_file((int)oldfd);
}

static int64_t syscall_dup2(uint64_t oldfd, uint64_t newfd) {
  return task_dup2_file((int)oldfd, (int)newfd);
}

static int64_t syscall_close(uint64_t fd) {
  struct file *file = task_get_file((int)fd);

  if (file == NULL)
    return -EBADF;
  if (file->type == FILE_SOCKET && file->socket != NULL)
    (void)net_socket_close(file->socket);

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

static bool read_user_pointer(const char *const *array, int index,
                              const char **result) {
  const char *value;

  if (array == NULL || (uintptr_t)array >= USER_ADDRESS_LIMIT)
    return false;

  cpu_stac();
  value = array[index];
  cpu_clac();
  *result = value;
  return true;
}

static bool fill_user_args(struct user_args *args, const char *path,
                           const char *const *argv, const char *const *envp) {
  size_t used = 0;
  int index;

  memset(args, 0, sizeof(*args));

  if (argv != NULL) {
    for (index = 0; index < USER_ARGS_MAX; index++) {
      const char *source;

      if (!read_user_pointer(argv, index, &source))
        return false;
      if (source == NULL)
        break;
      if (used + USER_ARG_STRING > sizeof(args->strings))
        return false;
      if (!copy_user_string(args->strings + used, source, USER_ARG_STRING))
        return false;
      args->argv[args->argc] = args->strings + used;
      args->argc++;
      used += strlen(args->strings + used) + 1;
    }
  }

  if (args->argc == 0) {
    if (strlen(path) + 1 > sizeof(args->strings))
      return false;
    memcpy(args->strings, path, strlen(path) + 1);
    args->argv[0] = args->strings;
    args->argc = 1;
    used = strlen(path) + 1;
  }

  if (envp != NULL) {
    for (index = 0; index < USER_ARGS_MAX; index++) {
      const char *source;

      if (!read_user_pointer(envp, index, &source))
        return false;
      if (source == NULL)
        break;
      if (used + USER_ARG_STRING > sizeof(args->strings))
        return false;
      if (!copy_user_string(args->strings + used, source, USER_ARG_STRING))
        return false;
      args->envp[args->envc] = args->strings + used;
      args->envc++;
      used += strlen(args->strings + used) + 1;
    }
  }

  return true;
}

static int64_t syscall_execve(struct syscall_frame *frame) {
  char user_path[128];
  char path[PATH_BUFFER_SIZE];
  struct user_args args;
  struct vfs_node *node;
  uint64_t old_cr3;
  uint64_t cr3;
  uint64_t entry;
  uint64_t stack;

  if (!copy_user_string(user_path, (const char *)frame->arg1,
                        sizeof(user_path)))
    return -EFAULT;
  if (!resolve_path(user_path, path, sizeof(path)))
    return -ENAMETOOLONG;

  node = vfs_lookup(path);
  if (node == NULL)
    return -ENOENT;

  if (!vfs_access(node, task_current_uid(), task_current_gid(),
                  VFS_ACCESS_EXEC))
    return -EACCES;

  if (!fill_user_args(&args, path, (const char *const *)frame->arg2,
                      (const char *const *)frame->arg3))
    return -E2BIG;
  if (!user_load_program(path, &args, &cr3, &entry, &stack))
    return -ENOENT;

  old_cr3 = task_current_cr3();
  task_set_current_cr3(cr3);
  paging_switch(cr3);
  paging_destroy_address_space(old_cr3);
  task_set_fs_base(0);

  frame->user_rip = entry;
  frame->user_rsp = stack;
  frame->user_rflags = 0x202;
  frame->number = 0;
  return 0;
}

static int64_t syscall_chdir(const char *path) {
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  struct atto_stat info;

  if (!copy_user_string(user_path, path, sizeof(user_path)))
    return -EFAULT;
  if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
    return -ENAMETOOLONG;
  if (!vfs_stat(kernel_path, &info))
    return -ENOENT;
  if (info.type != ATTO_STAT_DIR)
    return -ENOTDIR;

  task_set_cwd(kernel_path);
  return 0;
}

static int64_t syscall_getcwd(char *buffer, uint64_t size) {
  const char *cwd = task_current_cwd();
  size_t length = strlen(cwd) + 1;

  if (!valid_user_pointer(buffer, length))
    return -EFAULT;
  if (size < length)
    return -ERANGE;

  cpu_stac();
  memcpy(buffer, cwd, length);
  cpu_clac();

  return (int64_t)(length - 1);
}

static int64_t syscall_mkdir(const char *path, uint64_t mode) {
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  char parent_path[PATH_BUFFER_SIZE];
  const char *name;
  struct vfs_node *parent;
  struct vfs_node *node;

  if (!copy_user_string(user_path, path, sizeof(user_path)))
    return -EFAULT;
  if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
    return -ENAMETOOLONG;
  if (!split_parent(kernel_path, parent_path, sizeof(parent_path), &name))
    return -EINVAL;
  (void)name;

  parent = vfs_lookup(parent_path);
  if (parent == NULL)
    return -ENOENT;
  if (!vfs_access(parent, task_current_uid(), task_current_gid(),
                  VFS_ACCESS_WRITE | VFS_ACCESS_EXEC))
    return -EACCES;

  node = vfs_create(kernel_path, VFS_DIR);
  if (node == NULL)
    return -EEXIST;

  vfs_set_metadata(node, (uint32_t)(mode & 0777), task_current_uid(),
                   task_current_gid());
  return 0;
}

static int64_t syscall_unlink(const char *path) {
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  char parent_path[PATH_BUFFER_SIZE];
  const char *name;
  struct vfs_node *parent;

  if (!copy_user_string(user_path, path, sizeof(user_path)))
    return -EFAULT;
  if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
    return -ENAMETOOLONG;
  if (!split_parent(kernel_path, parent_path, sizeof(parent_path), &name))
    return -EINVAL;
  (void)name;

  parent = vfs_lookup(parent_path);
  if (parent == NULL)
    return -ENOENT;
  if (!vfs_access(parent, task_current_uid(), task_current_gid(),
                  VFS_ACCESS_WRITE | VFS_ACCESS_EXEC))
    return -EACCES;

  return vfs_unlink(kernel_path);
}

static int64_t syscall_stat(const char *path, struct atto_stat *user_result) {
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  struct atto_stat result;

  if (!copy_user_string(user_path, path, sizeof(user_path)))
    return -EFAULT;
  if (!valid_user_pointer(user_result, sizeof(*user_result)))
    return -EFAULT;
  if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
    return -ENAMETOOLONG;
  if (!vfs_stat(kernel_path, &result))
    return -ENOENT;

  cpu_stac();
  memcpy(user_result, &result, sizeof(result));
  cpu_clac();
  return 0;
}

ATTO_NORETURN static void syscall_exit(uint64_t status) {
  task_exit((int)status);
}

static struct file *socket_file(uint64_t fd) {
  struct file *file = task_get_file((int)fd);

  if (file == NULL || file->type != FILE_SOCKET || file->socket == NULL)
    return NULL;

  return file;
}

static bool read_sockaddr(const void *user, uint64_t length, int *family,
                          void *address, uint16_t *port) {
  uint16_t family_value;

  if (user == NULL || length < 2)
    return false;
  if (!valid_user_pointer(user, length))
    return false;

  cpu_stac();
  memcpy(&family_value, user, sizeof(family_value));
  cpu_clac();

  if (family_value == AF_INET) {
    struct sockaddr_in value;

    if (length < sizeof(value))
      return false;
    cpu_stac();
    memcpy(&value, user, sizeof(value));
    cpu_clac();
    *family = AF_INET;
    memcpy(address, &value.sin_addr, sizeof(value.sin_addr));
    *port = net_ntohs(value.sin_port);
    return true;
  }

  if (family_value == AF_INET6) {
    struct sockaddr_in6 value;

    if (length < sizeof(value))
      return false;
    cpu_stac();
    memcpy(&value, user, sizeof(value));
    cpu_clac();
    *family = AF_INET6;
    memcpy(address, value.sin6_addr, 16);
    *port = net_ntohs(value.sin6_port);
    return true;
  }

  return false;
}

static bool write_sockaddr(void *user, uint64_t user_length_ptr, int family,
                           const void *address, uint16_t port) {
  if (user == NULL)
    return true;

  if (family == AF_INET) {
    struct sockaddr_in value;
    uint32_t result_length = sizeof(value);

    if (!valid_user_pointer(user, sizeof(value)))
      return false;
    memset(&value, 0, sizeof(value));
    value.sin_family = AF_INET;
    value.sin_port = net_htons(port);
    memcpy(&value.sin_addr, address, sizeof(value.sin_addr));
    cpu_stac();
    memcpy(user, &value, sizeof(value));
    if (user_length_ptr != 0)
      memcpy((void *)user_length_ptr, &result_length, sizeof(result_length));
    cpu_clac();
    return true;
  }

  if (family == AF_INET6) {
    struct sockaddr_in6 value;
    uint32_t result_length = sizeof(value);

    if (!valid_user_pointer(user, sizeof(value)))
      return false;
    memset(&value, 0, sizeof(value));
    value.sin6_family = AF_INET6;
    value.sin6_port = net_htons(port);
    memcpy(value.sin6_addr, address, 16);
    cpu_stac();
    memcpy(user, &value, sizeof(value));
    if (user_length_ptr != 0)
      memcpy((void *)user_length_ptr, &result_length, sizeof(result_length));
    cpu_clac();
    return true;
  }

  return false;
}

static int64_t syscall_socket(uint64_t domain, uint64_t type,
                              uint64_t protocol) {
  struct net_socket *socket;
  struct file *file;
  int fd;

  if (domain != AF_INET && domain != AF_INET6)
    return -EAFNOSUPPORT;
  if (type != SOCK_DGRAM && type != SOCK_STREAM)
    return -EPROTONOSUPPORT;

  socket = net_socket_alloc((int)domain, (int)type, (int)protocol);
  if (socket == NULL)
    return -EPROTONOSUPPORT;

  file = file_alloc_socket(socket, FILE_READ | FILE_WRITE);
  if (file == NULL) {
    net_socket_free(socket);
    return -ENOMEM;
  }

  fd = task_alloc_file(file);
  if (fd < 0)
    file_unref(file);
  return fd;
}

static int64_t syscall_bind(uint64_t fd, const void *user, uint64_t length) {
  struct file *file = socket_file(fd);
  int family = 0;
  uint8_t address[16];
  uint16_t port = 0;

  if (file == NULL)
    return -ENOTSOCK;
  if (!read_sockaddr(user, length, &family, address, &port))
    return -EINVAL;

  return net_socket_bind(file->socket, family, address, port);
}

static int64_t syscall_connect(uint64_t fd, const void *user, uint64_t length) {
  struct file *file = socket_file(fd);
  int family = 0;
  uint8_t address[16];
  uint16_t port = 0;

  if (file == NULL)
    return -ENOTSOCK;
  if (!read_sockaddr(user, length, &family, address, &port))
    return -EINVAL;

  return net_socket_connect(file->socket, family, address, port);
}

static int64_t syscall_sendto(uint64_t fd, const void *buffer, uint64_t length,
                              uint64_t flags, const void *user,
                              uint64_t address_length) {
  struct file *file = socket_file(fd);
  uint8_t temporary[NET_MAX_PAYLOAD];
  int family = 0;
  uint8_t address[16];
  uint16_t port = 0;

  if (file == NULL)
    return -ENOTSOCK;
  if (flags != 0)
    return -EINVAL;
  if (!valid_user_pointer(buffer, length))
    return -EFAULT;
  if (length > NET_MAX_PAYLOAD)
    return -EMSGSIZE;

  memset(address, 0, sizeof(address));
  if (user != NULL) {
    if (!read_sockaddr(user, address_length, &family, address, &port))
      return -EINVAL;
  }

  cpu_stac();
  memcpy(temporary, buffer, (size_t)length);
  cpu_clac();

  return net_socket_sendto(file->socket, family, user != NULL ? address : NULL,
                           port, temporary, (size_t)length);
}

static int64_t syscall_recvfrom(uint64_t fd, void *buffer, uint64_t length,
                                uint64_t flags, void *user,
                                uint64_t address_length) {
  struct file *file = socket_file(fd);
  uint8_t temporary[NET_MAX_PAYLOAD];
  uint8_t address[16];
  int family = AF_INET;
  uint16_t port = 0;
  uint32_t user_length = 0;
  int64_t result;

  if (file == NULL)
    return -ENOTSOCK;
  if ((flags & ~(uint64_t)USER_MSG_DONTWAIT) != 0)
    return -EINVAL;
  if (!valid_user_pointer(buffer, length))
    return -EFAULT;
  if (user != NULL) {
    if (!valid_user_pointer((const void *)address_length, sizeof(user_length)))
      return -EFAULT;
    cpu_stac();
    memcpy(&user_length, (const void *)address_length, sizeof(user_length));
    cpu_clac();
    if (user_length < sizeof(struct sockaddr_in))
      return -EINVAL;
  }
  if (length > NET_MAX_PAYLOAD)
    length = NET_MAX_PAYLOAD;

  memset(address, 0, sizeof(address));
  for (;;) {
    result = net_socket_recvfrom(file->socket, temporary, (size_t)length,
                                 &family, address, &port);
    if (result != -EAGAIN)
      break;
    cpu_enable_interrupts();
    net_poll();
    if ((flags & USER_MSG_DONTWAIT) != 0) {
      cpu_disable_interrupts();
      return -EAGAIN;
    }
    /* Yield to the scheduler: a tight EAGAIN loop can otherwise starve a
     * peer process on this single CPU, especially in optimized builds. */
    cpu_wait_for_interrupt();
    cpu_disable_interrupts();
  }

  if (result < 0)
    return result;

  cpu_stac();
  memcpy(buffer, temporary, (size_t)result);
  cpu_clac();

  if (user != NULL) {
    uint32_t needed = (family == AF_INET6) ? sizeof(struct sockaddr_in6)
                                           : sizeof(struct sockaddr_in);

    if (user_length < needed)
      return -EINVAL;
    if (!write_sockaddr(user, address_length, family, address, port))
      return -EFAULT;
  }

  return result;
}

static int64_t syscall_send(uint64_t fd, const void *buffer, uint64_t length,
                            uint64_t flags) {
  return syscall_sendto(fd, buffer, length, flags, NULL, 0);
}

static int64_t syscall_recv(uint64_t fd, void *buffer, uint64_t length,
                            uint64_t flags) {
  return syscall_recvfrom(fd, buffer, length, flags, NULL, 0);
}

static int64_t syscall_listen(uint64_t fd, uint64_t backlog) {
  struct file *file = socket_file(fd);

  if (file == NULL)
    return -ENOTSOCK;

  return net_socket_listen(file->socket, (int)backlog);
}

static int64_t syscall_accept(uint64_t fd, void *user,
                              uint64_t address_length) {
  struct file *file = socket_file(fd);
  struct net_socket *accepted;
  struct file *accepted_file;
  uint8_t address[16];
  int family = AF_INET;
  uint16_t port = 0;
  uint32_t user_length = 0;
  int new_fd;

  if (file == NULL)
    return -ENOTSOCK;

  if (user != NULL) {
    if (!valid_user_pointer((const void *)address_length, sizeof(user_length)))
      return -EFAULT;
    cpu_stac();
    memcpy(&user_length, (const void *)address_length, sizeof(user_length));
    cpu_clac();
    if (user_length < sizeof(struct sockaddr_in))
      return -EINVAL;
  }

  memset(address, 0, sizeof(address));
  accepted = net_socket_accept(file->socket, &family, address, &port);
  if (accepted == NULL)
    return -EINVAL;

  accepted_file = file_alloc_socket(accepted, FILE_READ | FILE_WRITE);
  if (accepted_file == NULL) {
    net_socket_free(accepted);
    return -ENOMEM;
  }

  new_fd = task_alloc_file(accepted_file);
  if (new_fd < 0) {
    file_unref(accepted_file);
    return new_fd;
  }

  if (user != NULL) {
    if (!write_sockaddr(user, address_length, family, address, port)) {
      task_close_file(new_fd);
      return -EFAULT;
    }
  }

  return new_fd;
}

static int64_t syscall_dhcp(void *user_ip, void *user_netmask,
                            void *user_gateway, void *user_dns) {
  uint32_t ip = 0;
  uint32_t netmask = 0;
  uint32_t gateway = 0;
  uint32_t dns = 0;
  int result;

  if (user_ip != NULL && !valid_user_pointer(user_ip, sizeof(uint32_t)))
    return -EFAULT;
  if (user_netmask != NULL &&
      !valid_user_pointer(user_netmask, sizeof(uint32_t)))
    return -EFAULT;
  if (user_gateway != NULL &&
      !valid_user_pointer(user_gateway, sizeof(uint32_t)))
    return -EFAULT;
  if (user_dns != NULL && !valid_user_pointer(user_dns, sizeof(uint32_t)))
    return -EFAULT;

  result = net_dhcp_configure(NULL, &ip, &netmask, &gateway, &dns);
  if (result < 0)
    return result;

  cpu_stac();
  if (user_ip != NULL)
    *(uint32_t *)user_ip = ip;
  if (user_netmask != NULL)
    *(uint32_t *)user_netmask = netmask;
  if (user_gateway != NULL)
    *(uint32_t *)user_gateway = gateway;
  if (user_dns != NULL)
    *(uint32_t *)user_dns = dns;
  cpu_clac();
  return 0;
}

static int64_t syscall_dns_resolve(const char *name, uint32_t *user_address) {
  char kernel_name[256];
  uint32_t address = 0;
  int result;

  if (!copy_user_string(kernel_name, name, sizeof(kernel_name)))
    return -EFAULT;
  if (user_address == NULL ||
      !valid_user_pointer(user_address, sizeof(*user_address)))
    return -EFAULT;

  result = net_dns_resolve(kernel_name, &address);
  if (result < 0)
    return result;

  cpu_stac();
  *user_address = address;
  cpu_clac();
  return 0;
}

static int64_t syscall_dns_query(const char *name, uint32_t server,
                                 uint32_t *user_address) {
  char kernel_name[256];
  uint32_t address = 0;
  int result;

  if (!copy_user_string(kernel_name, name, sizeof(kernel_name)))
    return -EFAULT;
  if (user_address == NULL ||
      !valid_user_pointer(user_address, sizeof(*user_address)))
    return -EFAULT;

  result = net_dns_query(kernel_name, server, &address);
  if (result < 0)
    return result;

  cpu_stac();
  *user_address = address;
  cpu_clac();
  return 0;
}

static int64_t syscall_clone(uint64_t entry, uint64_t stack, uint64_t arg,
                             uint64_t tls_base, uint64_t ctid) {
  struct task *thread;

  if (entry == 0 || stack == 0)
    return -EINVAL;
  if (entry >= USER_ADDRESS_LIMIT || stack >= USER_ADDRESS_LIMIT)
    return -EINVAL;
  if (ctid != 0) {
    if ((ctid & 3U) != 0 || ctid >= USER_ADDRESS_LIMIT)
      return -EFAULT;
  }

  thread = task_clone_current(stack, entry, arg, tls_base,
                              (uint32_t *)(uintptr_t)ctid);
  if (thread == NULL)
    return -ENOMEM;

  return (int64_t)task_tid(thread);
}

static int64_t syscall_thread_exit(uint64_t status) {
  task_exit_thread((int)status);
  __builtin_unreachable();
}

static int64_t syscall_set_fs_base(uint64_t base) {
  if (base >= USER_ADDRESS_LIMIT)
    return -EINVAL;
  task_set_fs_base(base);
  return 0;
}

static int64_t syscall_futex(uint64_t uaddr, uint64_t op, uint64_t val) {
  if ((uaddr & 3U) != 0 || uaddr >= USER_ADDRESS_LIMIT)
    return -EFAULT;

  switch (op) {
  case FUTEX_WAIT:
    return task_futex_wait((uint32_t *)uaddr, (uint32_t)val);
  case FUTEX_WAKE:
    return task_futex_wake((uint32_t *)uaddr, (uint32_t)val);
  default:
    return -ENOSYS;
  }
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
  case 12:
    frame->number = (uint64_t)syscall_pipe((int *)frame->arg1);
    break;
  case 13:
    frame->number = (uint64_t)syscall_dup(frame->arg1);
    break;
  case 14:
    frame->number = (uint64_t)syscall_dup2(frame->arg1, frame->arg2);
    break;
  case 15:
    frame->number = (uint64_t)syscall_chdir((const char *)frame->arg1);
    break;
  case 16:
    frame->number = (uint64_t)syscall_getcwd((char *)frame->arg1, frame->arg2);
    break;
  case 17:
    frame->number =
        (uint64_t)syscall_mkdir((const char *)frame->arg1, frame->arg2);
    break;
  case 18:
    frame->number = (uint64_t)syscall_unlink((const char *)frame->arg1);
    break;
  case 19:
    frame->number = (uint64_t)syscall_stat((const char *)frame->arg1,
                                           (struct atto_stat *)frame->arg2);
    break;
  case 20:
    frame->number =
        (uint64_t)task_send_signal((int)frame->arg1, (int)frame->arg2);
    break;
  case 21:
    frame->number =
        (uint64_t)task_set_signal_handler((int)frame->arg1, frame->arg2);
    break;
  case 22:
    frame->number = (uint64_t)vfs_sync();
    break;
  case 23:
    frame->number =
        (uint64_t)syscall_socket(frame->arg1, frame->arg2, frame->arg3);
    break;
  case 24:
    frame->number = (uint64_t)syscall_bind(
        frame->arg1, (const void *)frame->arg2, frame->arg3);
    break;
  case 25:
    frame->number = (uint64_t)syscall_connect(
        frame->arg1, (const void *)frame->arg2, frame->arg3);
    break;
  case 26:
    frame->number = (uint64_t)syscall_sendto(
        frame->arg1, (const void *)frame->arg2, frame->arg3, frame->arg4,
        (const void *)frame->arg5, frame->arg6);
    break;
  case 27:
    frame->number = (uint64_t)syscall_recvfrom(
        frame->arg1, (void *)frame->arg2, frame->arg3, frame->arg4,
        (void *)frame->arg5, frame->arg6);
    break;
  case 28:
    frame->number = (uint64_t)syscall_send(
        frame->arg1, (const void *)frame->arg2, frame->arg3, frame->arg4);
    break;
  case 29:
    frame->number = (uint64_t)syscall_recv(frame->arg1, (void *)frame->arg2,
                                           frame->arg3, frame->arg4);
    break;
  case 30:
    frame->number = (uint64_t)syscall_listen(frame->arg1, frame->arg2);
    break;
  case 31:
    frame->number =
        (uint64_t)syscall_accept(frame->arg1, (void *)frame->arg2, frame->arg3);
    break;
  case 32:
    frame->number =
        (uint64_t)syscall_dhcp((void *)frame->arg1, (void *)frame->arg2,
                               (void *)frame->arg3, (void *)frame->arg4);
    break;
  case 33:
    frame->number = (uint64_t)syscall_dns_resolve((const char *)frame->arg1,
                                                  (uint32_t *)frame->arg2);
    break;
  case 34:
    frame->number = (uint64_t)syscall_dns_query((const char *)frame->arg1,
                                                (uint32_t)frame->arg2,
                                                (uint32_t *)frame->arg3);
    break;
  case 44:
    frame->number = (uint64_t)syscall_clone(
        frame->arg1, frame->arg2, frame->arg3, frame->arg4, frame->arg5);
    break;
  case 45:
    frame->number =
        (uint64_t)syscall_futex(frame->arg1, frame->arg2, frame->arg3);
    break;
  case 46:
    frame->number = (uint64_t)syscall_thread_exit(frame->arg1);
    break;
  case 47:
    frame->number = (uint64_t)syscall_set_fs_base(frame->arg1);
    break;
  default:
    frame->number = (uint64_t)(-ENOSYS);
    break;
  }
}
