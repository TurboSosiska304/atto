/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/block.h>
#include <atto/capability.h>
#include <atto/compiler.h>
#include <atto/console.h>
#include <atto/cpu.h>
#include <atto/epoll.h>
#include <atto/errno.h>
#include <atto/eventfd.h>
#include <atto/file.h>
#include <atto/gdt.h>
#include <atto/lapic.h>
#include <atto/namespace.h>
#include <atto/net.h>
#include <atto/page_cache.h>
#include <atto/page_ref.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/pipe.h>
#include <atto/printk.h>
#include <atto/procfs.h>
#include <atto/rlimit.h>
#include <atto/sched.h>
#include <atto/signal.h>
#include <atto/smp.h>
#include <atto/socket.h>
#include <atto/stat.h>
#include <atto/string.h>
#include <atto/syscall.h>
#include <atto/syscall_abi.h>
#include <atto/time.h>
#include <atto/timerfd.h>
#include <atto/trace.h>
#include <atto/user.h>
#include <atto/vfs.h>
#include <atto/virtio_gpu.h>
#include <atto/vma.h>
#include <atto/wait.h>

#ifdef CONFIG_ATTO_IWLWIFI
#include <atto/iwl8265.h>
#endif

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
#define USER_O_NOFOLLOW 0x20000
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
  size_t limit;

  if (source == NULL || (uintptr_t)source >= USER_ADDRESS_LIMIT || maximum == 0)
    return false;

  limit = (size_t)(USER_ADDRESS_LIMIT - (uintptr_t)source);
  if (limit > maximum)
    limit = maximum;

  cpu_stac();
  while (index + 1 < limit) {
    char value = source[index];

    destination[index] = value;
    index++;
    if (value == '\0') {
      cpu_clac();
      return true;
    }
  }
  cpu_clac();

  return false;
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
    count = USER_IO_LIMIT;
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

  if (file->type == FILE_EVENTFD) {
    uint64_t value = 0;

    if (count < sizeof(value))
      return -EINVAL;
    cpu_stac();
    memcpy(&value, buffer, sizeof(value));
    cpu_clac();
    return eventfd_write(file->eventfd, &value, sizeof(value), file->nonblock);
  }

  if (file->type == FILE_TIMERFD)
    return -EINVAL;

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
      written =
          pipe_write(file->pipe, temporary, (size_t)chunk, file->nonblock);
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

    net_socket_set_nonblock(file->socket, file->nonblock);
    for (;;) {
      result = net_socket_recvfrom(file->socket, temporary, (size_t)count,
                                   &family, address, &port);
      if (result != -EAGAIN)
        break;
      if (file->nonblock)
        return -EAGAIN;
      {
        int wr = net_socket_wait_readable(file->socket, 0);

        if (wr < 0)
          return wr;
      }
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
    int result = console_read(&value, file->nonblock);

    if (result < 0)
      return result;

    cpu_stac();
    *(char *)buffer = value;
    cpu_clac();
    return 1;
  }

  if (file->type == FILE_EVENTFD) {
    uint64_t value = 0;
    int result =
        eventfd_read(file->eventfd, &value, sizeof(value), file->nonblock);

    if (result < 0)
      return result;
    if ((uint64_t)result > count)
      result = (int)count;
    cpu_stac();
    memcpy(buffer, &value, (size_t)result);
    cpu_clac();
    return result;
  }

  if (file->type == FILE_TIMERFD) {
    uint64_t value = 0;
    int result =
        timerfd_read(file->timerfd, &value, sizeof(value), file->nonblock);

    if (result < 0)
      return result;
    if ((uint64_t)result > count)
      result = (int)count;
    cpu_stac();
    memcpy(buffer, &value, (size_t)result);
    cpu_clac();
    return result;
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
      bytes = pipe_read(file->pipe, temporary, (size_t)chunk, file->nonblock);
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

struct linux_iovec {
  void *iov_base;
  uint64_t iov_len;
};

static int64_t syscall_readv(uint64_t fd, const struct linux_iovec *iov,
                             uint64_t iovcnt) {
  uint64_t i;
  int64_t total = 0;

  if (iovcnt > 64)
    return -EINVAL;
  if (!valid_user_pointer(iov, iovcnt * sizeof(struct linux_iovec)))
    return -EFAULT;

  for (i = 0; i < iovcnt; i++) {
    struct linux_iovec v;
    int64_t r;

    cpu_stac();
    memcpy(&v, &iov[i], sizeof(v));
    cpu_clac();
    if (v.iov_len == 0)
      continue;
    r = syscall_read(fd, v.iov_base, v.iov_len);
    if (r < 0)
      return total > 0 ? total : r;
    total += r;
    if ((uint64_t)r < v.iov_len)
      break;
  }
  return total;
}

static int64_t syscall_writev(uint64_t fd, const struct linux_iovec *iov,
                              uint64_t iovcnt) {
  uint64_t i;
  int64_t total = 0;

  if (iovcnt > 64)
    return -EINVAL;
  if (!valid_user_pointer(iov, iovcnt * sizeof(struct linux_iovec)))
    return -EFAULT;

  for (i = 0; i < iovcnt; i++) {
    struct linux_iovec v;
    int64_t r;

    cpu_stac();
    memcpy(&v, &iov[i], sizeof(v));
    cpu_clac();
    if (v.iov_len == 0)
      continue;
    r = syscall_write(fd, v.iov_base, v.iov_len);
    if (r < 0)
      return total > 0 ? total : r;
    total += r;
    if ((uint64_t)r < v.iov_len)
      break;
  }
  return total;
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

  if ((flags & USER_O_NOFOLLOW) != 0) {
    struct vfs_node *link = vfs_lookup_nofollow(kernel_path);

    if (link != NULL && vfs_type_of(link) == VFS_SYMLINK)
      return -ELOOP;
  }

  node = vfs_lookup(kernel_path);
  if (node == NULL && (flags & USER_O_CREAT) != 0) {
    node = vfs_create_mode(kernel_path, VFS_FILE, 0644);
    if (node == NULL)
      return -EACCES;
  }
  if (node == NULL)
    return -ENOENT;
  if (vfs_type_of(node) == VFS_DIR && mode != 0)
    return -EISDIR;

  if (mode == 0)
    access = VFS_ACCESS_READ;
  else if (mode == USER_O_WRONLY)
    access = VFS_ACCESS_WRITE;
  else if (mode == USER_O_RDWR)
    access = VFS_ACCESS_READ | VFS_ACCESS_WRITE;
  else
    return -EINVAL;

  if (vfs_type_of(node) == VFS_DIR && (access & VFS_ACCESS_WRITE) != 0)
    return -EISDIR;

  if (!vfs_access(node, task_current_uid(), task_current_gid(),
                  task_current_cap_effective(), access))
    return -EACCES;
  if ((access & VFS_ACCESS_WRITE) != 0 && node->read_only)
    return -EROFS;

  if ((access & VFS_ACCESS_READ) != 0)
    file_flags |= FILE_READ;
  if ((access & VFS_ACCESS_WRITE) != 0)
    file_flags |= FILE_WRITE;

  if (vfs_type_of(node) == VFS_BLOCK)
    file = file_alloc_block(vfs_block_device(node), file_flags);
  else if (vfs_type_of(node) == VFS_GPU)
    file = file_alloc_gpu(file_flags);
  else
    file = file_alloc_vfs(node, file_flags);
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
  if (file->type == FILE_VFS && file->node != NULL)
    (void)page_cache_kernel_sync_owner(file->node);

  return task_close_file((int)fd);
}

static int64_t syscall_fork(struct syscall_frame *frame) {
  uint64_t nproc = task_rlimit_cur(RLIMIT_NPROC);
  uint64_t child_cr3;
  struct user_context context;
  struct task *child;

  if (nproc != RLIM_INFINITY && (uint64_t)task_rlimit_count_proc() >= nproc)
    return -EAGAIN;

  child_cr3 = paging_copy_address_space(task_current_cr3());

  if (child_cr3 == 0) {
    return -ENOMEM;
  }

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
  context.rdi = frame->arg1;
  context.rsi = frame->arg2;
  context.rdx = frame->arg3;
  context.r10 = frame->arg4;
  context.r8 = frame->arg5;
  context.r9 = frame->arg6;

  child = task_fork_current(child_cr3, &context, 0);
  if (child == NULL)
    return -ENOMEM;

  return (int64_t)task_pid(child);
}

static __attribute__((unused)) int64_t syscall_wait(int *status) {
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
                  task_current_cap_effective(), VFS_ACCESS_EXEC))
    return -EACCES;

  if (!fill_user_args(&args, path, (const char *const *)frame->arg2,
                      (const char *const *)frame->arg3))
    return -E2BIG;
  if (!user_load_program(path, &args, &cr3, &entry, &stack))
    return -ENOENT;

  {
    struct atto_file_cap file_cap;
    const struct atto_file_cap *fc = NULL;
    uint64_t new_e = 0;
    uint64_t new_p = 0;
    uint64_t new_i = 0;

    if (cap_file_get(path, &file_cap))
      fc = &file_cap;
    cap_apply_exec(fc, task_current_cap_permitted(),
                   task_current_cap_inheritable(), &new_e, &new_p, &new_i);
    task_exec_apply_caps(new_e, new_p, new_i);
  }

  old_cr3 = task_current_cr3();
  task_set_current_cr3(cr3);
  vma_mm_clear(task_current_mm());
  paging_switch(cr3);
  paging_destroy_address_space(old_cr3);
  task_set_fs_base(0);
  task_set_current_brk(0);
  task_set_current_mmap_next(0x0000001000000000ULL);
  task_current_set_tid_address(NULL);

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
                  task_current_cap_effective(),
                  VFS_ACCESS_WRITE | VFS_ACCESS_EXEC))
    return -EACCES;

  node = vfs_create(kernel_path, VFS_DIR);
  if (node == NULL)
    return -EEXIST;

  vfs_set_metadata(node, (uint32_t)(mode & 0777), task_current_uid(),
                   task_current_gid());
  return 0;
}

static int64_t syscall_rename(const char *old_path, const char *new_path) {
  char old_user[128];
  char new_user[128];
  char old_kernel[PATH_BUFFER_SIZE];
  char new_kernel[PATH_BUFFER_SIZE];

  if (!copy_user_string(old_user, old_path, sizeof(old_user)))
    return -EFAULT;
  if (!copy_user_string(new_user, new_path, sizeof(new_user)))
    return -EFAULT;
  if (!resolve_path(old_user, old_kernel, sizeof(old_kernel)) ||
      !resolve_path(new_user, new_kernel, sizeof(new_kernel)))
    return -ENAMETOOLONG;
  return vfs_rename(old_kernel, new_kernel);
}

static int64_t syscall_truncate(const char *path, int64_t length) {
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  struct vfs_node *node;

  if (length < 0)
    return -EINVAL;
  if (!copy_user_string(user_path, path, sizeof(user_path)))
    return -EFAULT;
  if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
    return -ENAMETOOLONG;

  node = vfs_lookup(kernel_path);
  if (node == NULL)
    return -ENOENT;
  if (node->type == VFS_DIR)
    return -EISDIR;
  return vfs_truncate(node, (uint64_t)length);
}

static int64_t syscall_ftruncate(uint64_t fd, int64_t length) {
  struct file *file = task_get_file((int)fd);

  if (length < 0)
    return -EINVAL;
  if (file == NULL)
    return -EBADF;
  if (file->type != FILE_VFS || file->node == NULL)
    return -EINVAL;
  if (file->node->type == VFS_DIR)
    return -EISDIR;
  return vfs_truncate(file->node, (uint64_t)length);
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
                  task_current_cap_effective(),
                  VFS_ACCESS_WRITE | VFS_ACCESS_EXEC))
    return -EACCES;

  return vfs_unlink(kernel_path);
}

static __attribute__((unused)) int64_t
syscall_stat(const char *path, struct atto_stat *user_result) {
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

  net_socket_set_nonblock(file->socket, file->nonblock);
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
  net_socket_set_nonblock(file->socket,
                          file->nonblock || (flags & USER_MSG_DONTWAIT) != 0);
  for (;;) {
    result = net_socket_recvfrom(file->socket, temporary, (size_t)length,
                                 &family, address, &port);
    if (result != -EAGAIN)
      break;
    if (file->nonblock || (flags & USER_MSG_DONTWAIT) != 0)
      return -EAGAIN;
    {
      int wr = net_socket_wait_readable(file->socket, 0);

      if (wr < 0)
        return wr;
    }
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

static __attribute__((unused)) int64_t syscall_send(uint64_t fd,
                                                    const void *buffer,
                                                    uint64_t length,
                                                    uint64_t flags) {
  return syscall_sendto(fd, buffer, length, flags, NULL, 0);
}

static __attribute__((unused)) int64_t syscall_recv(uint64_t fd, void *buffer,
                                                    uint64_t length,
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
  net_socket_set_nonblock(file->socket, file->nonblock);
  accepted = net_socket_accept(file->socket, &family, address, &port);
  if (accepted == NULL) {
    if (file->nonblock)
      return -EAGAIN;
    return -EINVAL;
  }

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

static int syscall_atto_wifi(uint64_t cmd) {
#ifdef CONFIG_ATTO_IWLWIFI
  switch (cmd) {
  case ATTO_WIFI_CMD_INIT:
    if (iwl8265_init())
      return 0;
    return -ENODEV;
  case ATTO_WIFI_CMD_DIAG:
    iwl8265_diag();
    return 0;
  case ATTO_WIFI_CMD_PATH:
    printk("atto: iwl8265 firmware_path=%s\n", iwl8265_firmware_path_name());
    return 0;
  default:
    return -EINVAL;
  }
#else
  (void)cmd;
  return -ENOSYS;
#endif
}

static int64_t syscall_dhcp(void *user_ip, void *user_netmask,
                            void *user_gateway, void *user_dns,
                            const char *user_device) {
  uint32_t ip = 0;
  uint32_t netmask = 0;
  uint32_t gateway = 0;
  uint32_t dns = 0;
  struct net_device *device = NULL;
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

  if (user_device != NULL) {
    char device_name[16];

    if (copy_user_string(device_name, user_device, sizeof(device_name)) &&
        device_name[0] != '\0') {
      {
        struct net_device *found = NULL;

        for (found = net_first(); found != NULL; found = net_next(found)) {
          if (strcmp(found->name, device_name) == 0) {
            device = found;
            break;
          }
        }
      }
      /*
       * Unknown/garbage name: ignore for backward compatibility with
       * 4-arg callers whose arg5 register may be uninitialized.
       */
    }
  }

  result = net_dhcp_configure(device, &ip, &netmask, &gateway, &dns);
  if (result < 0)
    return result;

  if ((user_ip != NULL && !valid_user_pointer(user_ip, sizeof(*user_ip))) ||
      (user_netmask != NULL &&
       !valid_user_pointer(user_netmask, sizeof(*user_netmask))) ||
      (user_gateway != NULL &&
       !valid_user_pointer(user_gateway, sizeof(*user_gateway))) ||
      (user_dns != NULL && !valid_user_pointer(user_dns, sizeof(*user_dns))))
    return -EFAULT;

  cpu_stac();
  if (user_ip != NULL)
    memcpy(user_ip, &ip, sizeof(ip));
  if (user_netmask != NULL)
    memcpy(user_netmask, &netmask, sizeof(netmask));
  if (user_gateway != NULL)
    memcpy(user_gateway, &gateway, sizeof(gateway));
  if (user_dns != NULL)
    memcpy(user_dns, &dns, sizeof(dns));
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

static int64_t syscall_dns_resolve6(const char *name, void *user_address) {
  char kernel_name[256];
  struct net_ipv6 address;
  int result;

  if (!copy_user_string(kernel_name, name, sizeof(kernel_name)))
    return -EFAULT;
  if (user_address == NULL || !valid_user_pointer(user_address, 16))
    return -EFAULT;

  result = net_dns_resolve_aaaa(kernel_name, &address);
  if (result < 0)
    return result;

  cpu_stac();
  memcpy(user_address, address.bytes, 16);
  cpu_clac();
  return 0;
}

#define USER_F_GETFL 3
#define USER_F_SETFL 4
#define USER_O_NONBLOCK 00004000

struct user_pollfd {
  int fd;
  short events;
  short revents;
};

struct user_timespec {
  int64_t tv_sec;
  int64_t tv_nsec;
};

struct user_timeval {
  int64_t tv_sec;
  int64_t tv_usec;
};

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define USER_HZ ((uint64_t)LAPIC_TIMER_HZ)

static uint64_t ticks_from_timespec(const struct user_timespec *ts) {
  uint64_t ticks;

  if (ts == NULL)
    return 0;
  if (ts->tv_sec < 0 || ts->tv_nsec < 0 || ts->tv_nsec >= 1000000000L)
    return (uint64_t)-1;
  ticks = (uint64_t)ts->tv_sec * USER_HZ;
  ticks += ((uint64_t)ts->tv_nsec + (1000000000ULL / USER_HZ) - 1ULL) /
           (1000000000ULL / USER_HZ);
  return ticks;
}

static uint64_t ticks_from_timeval(const struct user_timeval *tv) {
  uint64_t ticks;

  if (tv == NULL)
    return 0;
  if (tv->tv_sec < 0 || tv->tv_usec < 0 || tv->tv_usec >= 1000000L)
    return (uint64_t)-1;
  ticks = (uint64_t)tv->tv_sec * USER_HZ;
  ticks += ((uint64_t)tv->tv_usec + (1000000ULL / USER_HZ) - 1ULL) /
           (1000000ULL / USER_HZ);
  return ticks;
}

static void timespec_from_ticks(uint64_t ticks, struct user_timespec *ts) {
  ts->tv_sec = (int64_t)(ticks / USER_HZ);
  ts->tv_nsec = (int64_t)((ticks % USER_HZ) * (1000000000ULL / USER_HZ));
}

static int64_t syscall_fcntl(uint64_t fd, uint64_t cmd, uint64_t arg) {
  struct file *file = task_get_file((int)fd);

  if (file == NULL)
    return -EBADF;

  switch ((int)cmd) {
  case LINUX_F_DUPFD:
    return task_dup_min((int)fd, (int)arg);
  case LINUX_F_DUPFD_CLOEXEC:
    /* CLOEXEC is accepted but not tracked per-fd yet. */
    return task_dup_min((int)fd, (int)arg);
  case LINUX_F_GETFD:
    return 0;
  case LINUX_F_SETFD:
    (void)arg;
    return 0;
  case LINUX_F_GETFL: {
    int flags = 0;

    if (file->nonblock)
      flags |= LINUX_O_NONBLOCK;
    return flags;
  }
  case LINUX_F_SETFL:
    file->nonblock = (arg & LINUX_O_NONBLOCK) != 0;
    if (file->type == FILE_SOCKET && file->socket != NULL)
      net_socket_set_nonblock(file->socket, file->nonblock);
    return 0;
  default:
    return -EINVAL;
  }
}

static int64_t syscall_clock_gettime(uint64_t clock_id, void *user_ts) {
  struct user_timespec ts;

  if (clock_id != CLOCK_MONOTONIC && clock_id != CLOCK_REALTIME)
    return -EINVAL;
  if (!valid_user_pointer(user_ts, sizeof(ts)))
    return -EFAULT;

  if (clock_id == CLOCK_REALTIME) {
    uint32_t wall = time_now();
    ts.tv_sec = (int64_t)wall;
    ts.tv_nsec = 0;
  } else {
    timespec_from_ticks(sched_ticks(), &ts);
  }
  cpu_stac();
  memcpy(user_ts, &ts, sizeof(ts));
  cpu_clac();
  return 0;
}

static int64_t syscall_nanosleep(const void *user_req, void *user_rem) {
  struct user_timespec req;
  uint64_t ticks;
  uint64_t deadline;
  int result;

  if (!valid_user_pointer(user_req, sizeof(req)))
    return -EFAULT;
  cpu_stac();
  memcpy(&req, user_req, sizeof(req));
  cpu_clac();

  ticks = ticks_from_timespec(&req);
  if (ticks == (uint64_t)-1)
    return -EINVAL;

  deadline = sched_ticks() + ticks;
  result = sched_sleep_until(deadline);
  if (result < 0) {
    if (user_rem != NULL && valid_user_pointer(user_rem, sizeof(req))) {
      struct user_timespec rem;
      uint64_t now = sched_ticks();
      uint64_t left = now >= deadline ? 0 : deadline - now;

      timespec_from_ticks(left, &rem);
      cpu_stac();
      memcpy(user_rem, &rem, sizeof(rem));
      cpu_clac();
    }
    return -EINTR;
  }

  if (user_rem != NULL && valid_user_pointer(user_rem, sizeof(req))) {
    struct user_timespec rem;

    rem.tv_sec = 0;
    rem.tv_nsec = 0;
    cpu_stac();
    memcpy(user_rem, &rem, sizeof(rem));
    cpu_clac();
  }
  return 0;
}

static short poll_file(struct file *file, short events) {
  if (file == NULL)
    return LINUX_POLLNVAL;
  if (file->type == FILE_CONSOLE) {
    short revents = 0;

    if ((events & LINUX_POLLOUT) != 0)
      revents |= LINUX_POLLOUT;
    if ((events & LINUX_POLLIN) != 0) {
      char c;

      if (console_try_read(&c)) {
        console_inject_char(c);
        revents |= LINUX_POLLIN;
      }
    }
    return revents;
  }
  return file_poll(file, events);
}

static int64_t syscall_poll(void *user_fds, uint64_t nfds, int64_t timeout_ms) {
  struct user_pollfd fds[32];
  uint64_t i;
  uint64_t deadline = 0;

  if (nfds > 32)
    return -EINVAL;
  if (nfds != 0 &&
      !valid_user_pointer(user_fds, nfds * sizeof(struct user_pollfd)))
    return -EFAULT;
  if (nfds != 0) {
    cpu_stac();
    memcpy(fds, user_fds, nfds * sizeof(struct user_pollfd));
    cpu_clac();
  }

  if (timeout_ms > 0)
    deadline = sched_ticks() + ((uint64_t)timeout_ms + 9U) / 10U;

  for (;;) {
    int ready = 0;

    for (i = 0; i < nfds; i++) {
      struct file *file;

      fds[i].revents = 0;
      if (fds[i].fd < 0)
        continue;
      file = task_get_file(fds[i].fd);
      fds[i].revents = poll_file(file, fds[i].events);
      if (fds[i].revents != 0)
        ready++;
    }

    if (ready > 0 || timeout_ms == 0)
      break;
    if (timeout_ms > 0 && sched_ticks() >= deadline)
      break;

    {
      struct wait_queue q;
      int r;
      uint64_t tick_deadline = sched_ticks() + 1;

      if (deadline != 0 && deadline < tick_deadline)
        tick_deadline = deadline;
      wait_queue_init(&q, "poll");
      r = wait_queue_wait(&q, true, tick_deadline);
      if (r == -EINTR)
        return -EINTR;
    }
  }

  if (nfds != 0) {
    cpu_stac();
    memcpy(user_fds, fds, nfds * sizeof(struct user_pollfd));
    cpu_clac();
  }

  {
    int ready = 0;

    for (i = 0; i < nfds; i++) {
      if (fds[i].revents != 0)
        ready++;
    }
    return ready;
  }
}

static int64_t syscall_ppoll(void *user_fds, uint64_t nfds,
                             const void *user_timeout, const void *user_sigmask,
                             uint64_t sigsetsize) {
  int64_t timeout_ms = -1;

  (void)user_sigmask;
  (void)sigsetsize;
  if (user_timeout != NULL) {
    struct user_timespec ts;

    if (!valid_user_pointer(user_timeout, sizeof(ts)))
      return -EFAULT;
    cpu_stac();
    memcpy(&ts, user_timeout, sizeof(ts));
    cpu_clac();
    if (ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L)
      return -EINVAL;
    timeout_ms = (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
  }
  return syscall_poll(user_fds, nfds, timeout_ms);
}

static int64_t syscall_shutdown(uint64_t fd, uint64_t how) {
  struct file *file = task_get_file((int)fd);

  if (file == NULL)
    return -EBADF;
  if (file->type != FILE_SOCKET || file->socket == NULL)
    return -ENOTSOCK;
  return net_socket_shutdown(file->socket, (int)how);
}

static int64_t syscall_eventfd2(uint64_t initval, uint64_t flags) {
  struct eventfd *efd;
  struct file *file;
  int fd;
  uint32_t file_flags = FILE_READ | FILE_WRITE;
  unsigned int eflags = (unsigned int)flags;

  if ((eflags &
       ~(LINUX_EFD_CLOEXEC | LINUX_EFD_NONBLOCK | LINUX_EFD_SEMAPHORE)) != 0)
    return -EINVAL;
  if (initval > 0xffffffffu)
    return -EINVAL;

  efd = eventfd_alloc((uint32_t)initval, eflags);
  if (efd == NULL)
    return -ENOMEM;
  file = file_alloc_eventfd(efd, file_flags);
  if (file == NULL) {
    eventfd_unref(efd);
    return -ENOMEM;
  }
  file->nonblock = (eflags & LINUX_EFD_NONBLOCK) != 0;
  fd = task_alloc_file(file);
  if (fd < 0) {
    file_unref(file);
    eventfd_unref(efd);
    return fd;
  }
  (void)LINUX_EFD_CLOEXEC;
  return fd;
}

static int64_t syscall_timerfd_create(uint64_t clockid, uint64_t flags) {
  struct timerfd *tfd;
  struct file *file;
  int fd;
  unsigned int tflags = (unsigned int)flags;

  if ((tflags & ~(LINUX_TFD_CLOEXEC | LINUX_TFD_NONBLOCK)) != 0)
    return -EINVAL;
  if (clockid != LINUX_CLOCK_MONOTONIC && clockid != LINUX_CLOCK_REALTIME)
    return -EINVAL;

  tfd = timerfd_alloc((int)clockid, tflags);
  if (tfd == NULL)
    return -ENOMEM;
  file = file_alloc_timerfd(tfd, FILE_READ);
  if (file == NULL) {
    timerfd_unref(tfd);
    return -ENOMEM;
  }
  file->nonblock = (tflags & LINUX_TFD_NONBLOCK) != 0;
  fd = task_alloc_file(file);
  if (fd < 0) {
    file_unref(file);
    timerfd_unref(tfd);
    return fd;
  }
  (void)LINUX_TFD_CLOEXEC;
  return fd;
}

static int64_t syscall_timerfd_settime(uint64_t fd, uint64_t flags,
                                       const void *user_new, void *user_old) {
  struct file *file = task_get_file((int)fd);
  struct timerfd_itimerspec new_value;
  struct timerfd_itimerspec old_value;
  int ret;

  if (file == NULL)
    return -EBADF;
  if (file->type != FILE_TIMERFD || file->timerfd == NULL)
    return -EINVAL;
  if ((flags & ~LINUX_TFD_TIMER_ABSTIME) != 0)
    return -EINVAL;
  if (!valid_user_pointer(user_new, sizeof(new_value)))
    return -EFAULT;
  cpu_stac();
  memcpy(&new_value, user_new, sizeof(new_value));
  cpu_clac();

  ret = timerfd_settime(file->timerfd, (int)flags, &new_value,
                        user_old != NULL ? &old_value : NULL);
  if (ret < 0)
    return ret;
  if (user_old != NULL) {
    if (!valid_user_pointer(user_old, sizeof(old_value)))
      return -EFAULT;
    cpu_stac();
    memcpy(user_old, &old_value, sizeof(old_value));
    cpu_clac();
  }
  return 0;
}

static int64_t syscall_timerfd_gettime(uint64_t fd, void *user_curr) {
  struct file *file = task_get_file((int)fd);
  struct timerfd_itimerspec curr;
  int ret;

  if (file == NULL)
    return -EBADF;
  if (file->type != FILE_TIMERFD || file->timerfd == NULL)
    return -EINVAL;
  if (!valid_user_pointer(user_curr, sizeof(curr)))
    return -EFAULT;
  ret = timerfd_gettime(file->timerfd, &curr);
  if (ret < 0)
    return ret;
  cpu_stac();
  memcpy(user_curr, &curr, sizeof(curr));
  cpu_clac();
  return 0;
}

static int64_t syscall_epoll_create1(uint64_t flags) {
  struct epoll *ep;
  struct file *file;
  int fd;

  if ((flags & ~(uint64_t)LINUX_EPOLL_CLOEXEC) != 0)
    return -EINVAL;
  ep = epoll_alloc();
  if (ep == NULL)
    return -ENOMEM;
  file = file_alloc_epoll(ep);
  if (file == NULL) {
    epoll_unref(ep);
    return -ENOMEM;
  }
  fd = task_alloc_file(file);
  if (fd < 0) {
    file_unref(file);
    epoll_unref(ep);
    return fd;
  }
  (void)LINUX_EPOLL_CLOEXEC;
  return fd;
}

static int64_t syscall_epoll_ctl(uint64_t epfd, uint64_t op, uint64_t fd,
                                 void *user_event) {
  struct file *ep_file = task_get_file((int)epfd);
  struct file *target = task_get_file((int)fd);
  struct linux_epoll_event event;

  if (ep_file == NULL || target == NULL)
    return -EBADF;
  if (ep_file->type != FILE_EPOLL || ep_file->epoll == NULL)
    return -EINVAL;
  if (op != LINUX_EPOLL_CTL_DEL) {
    if (!valid_user_pointer(user_event, sizeof(event)))
      return -EFAULT;
    cpu_stac();
    memcpy(&event, user_event, sizeof(event));
    cpu_clac();

    return epoll_ctl(ep_file->epoll, (int)op, (int)fd, target, &event);
  }
  return epoll_ctl(ep_file->epoll, (int)op, (int)fd, target, NULL);
}

static int64_t syscall_epoll_wait(uint64_t epfd, void *user_events,
                                  uint64_t maxevents, int64_t timeout_ms) {
  struct file *ep_file = task_get_file((int)epfd);
  struct linux_epoll_event events[16];
  uint64_t deadline = 0;
  bool has_timeout = timeout_ms >= 0;

  if (ep_file == NULL)
    return -EBADF;
  if (ep_file->type != FILE_EPOLL || ep_file->epoll == NULL)
    return -EINVAL;
  if (maxevents == 0 || maxevents > 16)
    return -EINVAL;
  if (!valid_user_pointer(user_events, maxevents * sizeof(events[0])))
    return -EFAULT;
  if (has_timeout)
    deadline = sched_ticks() + (uint64_t)timeout_ms * LAPIC_TIMER_HZ / 1000ULL;

  for (;;) {
    int ready =
        epoll_wait_collect(ep_file->epoll, events, (int)maxevents, poll_file);

    if (ready > 0) {
      cpu_stac();
      memcpy(user_events, events, (size_t)ready * sizeof(events[0]));
      cpu_clac();
      return ready;
    }
    if (ready < 0)
      return ready;
    if (has_timeout) {
      if (timeout_ms == 0 || sched_ticks() >= deadline)
        return 0;
    }
    {
      struct wait_queue q;
      uint64_t tick_deadline = sched_ticks() + 1;
      int r;

      if (has_timeout && deadline < tick_deadline)
        tick_deadline = deadline;
      wait_queue_init(&q, "epwait");
      r = wait_queue_wait(&q, true, tick_deadline);
      if (r == -EINTR)
        return -EINTR;
    }
  }
}

static int64_t syscall_epoll_pwait(uint64_t epfd, void *user_events,
                                   uint64_t maxevents, int64_t timeout_ms,
                                   const void *user_sigmask,
                                   uint64_t sigsetsize) {
  (void)user_sigmask;
  (void)sigsetsize;
  return syscall_epoll_wait(epfd, user_events, maxevents, timeout_ms);
}

static int64_t syscall_pselect6(uint64_t nfds, void *user_read,
                                void *user_write, void *user_except,
                                const void *user_timeout,
                                const void *user_sigmask) {
  uint64_t read_mask = 0;
  uint64_t write_mask = 0;
  uint64_t except_mask = 0;
  uint64_t out_read = 0;
  uint64_t out_write = 0;
  uint64_t out_except = 0;
  uint64_t deadline = 0;
  bool has_timeout = false;
  uint64_t i;

  (void)user_sigmask;
  if (nfds > 64)
    nfds = 64;
  if (user_read != NULL) {
    if (!valid_user_pointer(user_read, sizeof(uint64_t)))
      return -EFAULT;
    cpu_stac();
    memcpy(&read_mask, user_read, sizeof(read_mask));
    cpu_clac();
  }
  if (user_write != NULL) {
    if (!valid_user_pointer(user_write, sizeof(uint64_t)))
      return -EFAULT;
    cpu_stac();
    memcpy(&write_mask, user_write, sizeof(write_mask));
    cpu_clac();
  }
  if (user_except != NULL) {
    if (!valid_user_pointer(user_except, sizeof(uint64_t)))
      return -EFAULT;
    cpu_stac();
    memcpy(&except_mask, user_except, sizeof(except_mask));
    cpu_clac();
  }
  if (user_timeout != NULL) {
    struct user_timespec ts;

    if (!valid_user_pointer(user_timeout, sizeof(ts)))
      return -EFAULT;
    cpu_stac();
    memcpy(&ts, user_timeout, sizeof(ts));
    cpu_clac();
    if (ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L)
      return -EINVAL;
    deadline = sched_ticks() + ticks_from_timespec(&ts);
    has_timeout = true;
    if (ts.tv_sec == 0 && ts.tv_nsec == 0) {
      /* Poll once. */
    }
  }

  for (;;) {
    int ready = 0;

    out_read = 0;
    out_write = 0;
    out_except = 0;
    for (i = 0; i < nfds; i++) {
      struct file *file = task_get_file((int)i);
      short events = 0;
      short revents;

      if (((read_mask >> i) & 1ULL) != 0)
        events |= LINUX_POLLIN;
      if (((write_mask >> i) & 1ULL) != 0)
        events |= LINUX_POLLOUT;
      if (((except_mask >> i) & 1ULL) != 0)
        events |= LINUX_POLLERR;
      if (events == 0)
        continue;
      revents = poll_file(file, events);
      if ((revents & LINUX_POLLIN) != 0) {
        out_read |= 1ULL << i;
        ready++;
      }
      if ((revents & LINUX_POLLOUT) != 0) {
        out_write |= 1ULL << i;
        ready++;
      }
      if ((revents & (LINUX_POLLERR | LINUX_POLLHUP | LINUX_POLLNVAL)) != 0) {
        out_except |= 1ULL << i;
        ready++;
      }
    }

    if (ready > 0)
      break;
    if (has_timeout && sched_ticks() >= deadline)
      break;
    if (user_timeout != NULL && has_timeout) {
      struct user_timespec ts;
      cpu_stac();
      memcpy(&ts, user_timeout, sizeof(ts));
      cpu_clac();
      if (ts.tv_sec == 0 && ts.tv_nsec == 0)
        break;
    }

    {
      struct wait_queue q;
      int r;
      uint64_t tick_deadline = sched_ticks() + 1;

      if (has_timeout && deadline < tick_deadline)
        tick_deadline = deadline;
      wait_queue_init(&q, "pselect6");
      r = wait_queue_wait(&q, true, tick_deadline);
      if (r == -EINTR)
        return -EINTR;
    }
  }

  if (user_read != NULL) {
    cpu_stac();
    memcpy(user_read, &out_read, sizeof(out_read));
    cpu_clac();
  }
  if (user_write != NULL) {
    cpu_stac();
    memcpy(user_write, &out_write, sizeof(out_write));
    cpu_clac();
  }
  if (user_except != NULL) {
    cpu_stac();
    memcpy(user_except, &out_except, sizeof(out_except));
    cpu_clac();
  }

  {
    int ready = 0;
    for (i = 0; i < nfds; i++) {
      if (((out_read >> i) & 1ULL) != 0 || ((out_write >> i) & 1ULL) != 0 ||
          ((out_except >> i) & 1ULL) != 0)
        ready++;
    }
    return ready;
  }
}

static int64_t syscall_select(uint64_t nfds, void *user_read, void *user_write,
                              void *user_except, void *user_timeout) {
  uint64_t read_mask = 0;
  uint64_t write_mask = 0;
  uint64_t except_mask = 0;
  uint64_t out_read = 0;
  uint64_t out_write = 0;
  uint64_t out_except = 0;
  uint64_t deadline = 0;
  bool has_timeout = false;
  uint64_t i;

  if (nfds > 64)
    nfds = 64;
  if (user_read != NULL) {
    if (!valid_user_pointer(user_read, sizeof(uint64_t)))
      return -EFAULT;
    cpu_stac();
    memcpy(&read_mask, user_read, sizeof(read_mask));
    cpu_clac();
  }
  if (user_write != NULL) {
    if (!valid_user_pointer(user_write, sizeof(uint64_t)))
      return -EFAULT;
    cpu_stac();
    memcpy(&write_mask, user_write, sizeof(write_mask));
    cpu_clac();
  }
  if (user_except != NULL) {
    if (!valid_user_pointer(user_except, sizeof(uint64_t)))
      return -EFAULT;
    cpu_stac();
    memcpy(&except_mask, user_except, sizeof(except_mask));
    cpu_clac();
  }
  if (user_timeout != NULL) {
    struct user_timeval tv;

    if (!valid_user_pointer(user_timeout, sizeof(tv)))
      return -EFAULT;
    cpu_stac();
    memcpy(&tv, user_timeout, sizeof(tv));
    cpu_clac();
    if (tv.tv_sec < 0 || tv.tv_usec < 0 || tv.tv_usec >= 1000000L)
      return -EINVAL;
    deadline = sched_ticks() + ticks_from_timeval(&tv);
    has_timeout = true;
    if (tv.tv_sec == 0 && tv.tv_usec == 0) {
      /* Poll once. */
    }
  }

  for (;;) {
    int ready = 0;

    out_read = 0;
    out_write = 0;
    out_except = 0;
    for (i = 0; i < nfds; i++) {
      struct file *file = task_get_file((int)i);
      short events = 0;
      short revents;

      if (((read_mask >> i) & 1ULL) != 0)
        events |= LINUX_POLLIN;
      if (((write_mask >> i) & 1ULL) != 0)
        events |= LINUX_POLLOUT;
      if (((except_mask >> i) & 1ULL) != 0)
        events |= LINUX_POLLERR;
      if (events == 0)
        continue;
      revents = poll_file(file, events);
      if ((revents & LINUX_POLLIN) != 0) {
        out_read |= 1ULL << i;
        ready++;
      }
      if ((revents & LINUX_POLLOUT) != 0) {
        out_write |= 1ULL << i;
        ready++;
      }
      if ((revents & (LINUX_POLLERR | LINUX_POLLHUP | LINUX_POLLNVAL)) != 0) {
        out_except |= 1ULL << i;
        ready++;
      }
    }

    if (ready > 0 || (has_timeout && sched_ticks() >= deadline) ||
        (user_timeout != NULL && deadline == sched_ticks()))
      break;
    if (user_timeout != NULL && has_timeout) {
      struct user_timeval tv;

      cpu_stac();
      memcpy(&tv, user_timeout, sizeof(tv));
      cpu_clac();
      if (tv.tv_sec == 0 && tv.tv_usec == 0)
        break;
      if (sched_ticks() >= deadline)
        break;
    }

    {
      struct wait_queue q;
      int r;
      uint64_t tick_deadline = sched_ticks() + 1;

      if (has_timeout && deadline < tick_deadline)
        tick_deadline = deadline;
      wait_queue_init(&q, "select");
      r = wait_queue_wait(&q, true, tick_deadline);
      if (r == -EINTR)
        return -EINTR;
    }

    if (user_timeout != NULL && !has_timeout)
      break;
  }

  if (user_read != NULL) {
    cpu_stac();
    memcpy(user_read, &out_read, sizeof(out_read));
    cpu_clac();
  }
  if (user_write != NULL) {
    cpu_stac();
    memcpy(user_write, &out_write, sizeof(out_write));
    cpu_clac();
  }
  if (user_except != NULL) {
    cpu_stac();
    memcpy(user_except, &out_except, sizeof(out_except));
    cpu_clac();
  }

  {
    int ready = 0;
    for (i = 0; i < nfds; i++) {
      if (((out_read >> i) & 1ULL) != 0 || ((out_write >> i) & 1ULL) != 0 ||
          ((out_except >> i) & 1ULL) != 0)
        ready++;
    }
    return ready;
  }
}

static int64_t syscall_setsockopt(uint64_t fd, uint64_t level, uint64_t option,
                                  const void *user_value, uint64_t length) {
  struct file *file = socket_file(fd);
  uint8_t value[64];

  if (file == NULL)
    return -ENOTSOCK;
  if (length > sizeof(value) || !valid_user_pointer(user_value, length))
    return -EFAULT;
  cpu_stac();
  memcpy(value, user_value, (size_t)length);
  cpu_clac();
  return net_socket_setsockopt(file->socket, (int)level, (int)option, value,
                               (size_t)length);
}

static int64_t syscall_getsockopt(uint64_t fd, uint64_t level, uint64_t option,
                                  void *user_value, void *user_length) {
  struct file *file = socket_file(fd);
  uint8_t value[64];
  size_t length = sizeof(value);
  uint32_t user_len = 0;

  if (file == NULL)
    return -ENOTSOCK;
  if (user_length == NULL || !valid_user_pointer(user_length, sizeof(user_len)))
    return -EFAULT;
  cpu_stac();
  memcpy(&user_len, user_length, sizeof(user_len));
  cpu_clac();
  if (user_len > sizeof(value))
    user_len = sizeof(value);
  length = user_len;
  if (user_value == NULL || !valid_user_pointer(user_value, user_len))
    return -EFAULT;
  if (user_len != 0) {
    cpu_stac();
    memcpy(value, user_value, user_len);
    cpu_clac();
  }
  {
    int r = net_socket_getsockopt(file->socket, (int)level, (int)option, value,
                                  &length);
    if (r < 0)
      return r;
  }
  cpu_stac();
  memcpy(user_value, value, length);
  user_len = (uint32_t)length;
  memcpy(user_length, &user_len, sizeof(user_len));
  cpu_clac();
  return 0;
}

static int64_t syscall_getsockname(uint64_t fd, void *user_addr,
                                   void *user_length) {
  struct file *file = socket_file(fd);
  int family = AF_INET;
  uint8_t address[16];
  uint16_t port = 0;
  uint32_t len = 0;

  if (file == NULL)
    return -ENOTSOCK;
  if (user_length == NULL || !valid_user_pointer(user_length, sizeof(len)))
    return -EFAULT;
  cpu_stac();
  memcpy(&len, user_length, sizeof(len));
  cpu_clac();
  if (user_addr == NULL || !valid_user_pointer(user_addr, len))
    return -EFAULT;

  memset(address, 0, sizeof(address));
  net_socket_getsockname(file->socket, &family, address, &port);
  if (!write_sockaddr(user_addr, (uint64_t)user_length, family, address, port))
    return -EFAULT;
  return 0;
}

static int64_t syscall_getpeername(uint64_t fd, void *user_addr,
                                   void *user_length) {
  struct file *file = socket_file(fd);
  int family = AF_INET;
  uint8_t address[16];
  uint16_t port = 0;
  uint32_t len = 0;
  int result;

  if (file == NULL)
    return -ENOTSOCK;
  if (user_length == NULL || !valid_user_pointer(user_length, sizeof(len)))
    return -EFAULT;
  cpu_stac();
  memcpy(&len, user_length, sizeof(len));
  cpu_clac();
  if (user_addr == NULL || !valid_user_pointer(user_addr, len))
    return -EFAULT;

  memset(address, 0, sizeof(address));
  result = net_socket_getpeername(file->socket, &family, address, &port);
  if (result < 0)
    return result;
  if (!write_sockaddr(user_addr, (uint64_t)user_length, family, address, port))
    return -EFAULT;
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

static int64_t syscall_net_inject_ra(const void *packet, uint64_t length) {
  uint8_t buf[256];
  int result;

  if (packet == NULL || length < 16 || length > sizeof(buf))
    return -EINVAL;
  if (!valid_user_pointer(packet, length))
    return -EFAULT;
  cpu_stac();
  memcpy(buf, packet, (size_t)length);
  cpu_clac();
  result = net_inject_ra_packet(buf, (size_t)length);
  return result;
}

static int64_t syscall_dns_query6(const char *name, uint32_t server,
                                  void *user_address) {
  char kernel_name[256];
  struct net_ipv6 address;
  int result;

  if (!copy_user_string(kernel_name, name, sizeof(kernel_name)))
    return -EFAULT;
  if (user_address == NULL || !valid_user_pointer(user_address, 16))
    return -EFAULT;

  result = net_dns_query_aaaa(kernel_name, server, &address);
  if (result < 0)
    return result;

  cpu_stac();
  memcpy(user_address, address.bytes, 16);
  cpu_clac();
  return 0;
}

static int64_t syscall_clone(struct syscall_frame *frame) {
  uint64_t flags = frame->arg1;
  uint64_t stack = frame->arg2;
  uint64_t ptid = frame->arg3;
  uint64_t ctid = frame->arg4;
  uint64_t tls = frame->arg5;
  struct user_context context;
  struct task *thread;

  if (stack != 0 && stack >= USER_ADDRESS_LIMIT)
    return -EINVAL;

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
  context.rdi = frame->arg1;
  context.rsi = frame->arg2;
  context.rdx = frame->arg3;
  context.r10 = frame->arg4;
  context.r8 = frame->arg5;
  context.r9 = frame->arg6;

  if ((flags & LINUX_CLONE_THREAD) == 0) {
    uint64_t nproc = task_rlimit_cur(RLIMIT_NPROC);
    uint64_t child_cr3;
    struct task *child;

    (void)ptid;
    (void)ctid;
    (void)tls;
    if (nproc != RLIM_INFINITY && (uint64_t)task_rlimit_count_proc() >= nproc)
      return -EAGAIN;
    if (task_current_cgroup_can_fork() < 0)
      return -EAGAIN;
    child_cr3 = paging_copy_address_space(task_current_cr3());
    if (child_cr3 == 0) {
      return -ENOMEM;
    }
    if (stack != 0)
      context.rsp = stack;
    child = task_fork_current(child_cr3, &context, flags);
    if (child == NULL) {
      paging_destroy_address_space(child_cr3);
      return -ENOMEM;
    }
    return (int64_t)task_pid(child);
  }

  thread = task_clone_current(flags, stack, ptid, ctid, tls, &context);
  if (thread == NULL)
    return -ENOMEM;

  return (int64_t)task_tid(thread);
}

static int64_t syscall_futex(uint64_t uaddr, uint64_t op, uint64_t val) {
  uint32_t cmd = (uint32_t)op & ~LINUX_FUTEX_PRIVATE_FLAG;

  if ((uaddr & 3U) != 0 || uaddr >= USER_ADDRESS_LIMIT)
    return -EFAULT;

  switch (cmd) {
  case LINUX_FUTEX_WAIT:
    return task_futex_wait((uint32_t *)uaddr, (uint32_t)val);
  case LINUX_FUTEX_WAKE:
    return task_futex_wake((uint32_t *)uaddr, (uint32_t)val);
  default:
    return -ENOSYS;
  }
}

static void fill_linux_stat(struct linux_stat *st, const struct atto_stat *in) {
  memset(st, 0, sizeof(*st));
  st->st_dev = in->dev;
  st->st_ino = in->ino;
  st->st_nlink = 1;
  st->st_mode = in->mode;
  st->st_uid = in->uid;
  st->st_gid = in->gid;
  st->st_size = (int64_t)in->size;
  st->st_blksize = 4096;
  st->st_blocks = (int64_t)((in->size + 511) / 512);
  if (in->type == ATTO_STAT_DIR)
    st->st_mode |= 0040000;
  else if (in->type == ATTO_STAT_BLOCK)
    st->st_mode |= 0060000;
  else if (in->type == ATTO_STAT_SYMLINK)
    st->st_mode |= 0120000;
  else
    st->st_mode |= 0100000;
}

static int64_t syscall_stat_linux(const char *path, struct linux_stat *user) {
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  struct atto_stat info;
  struct linux_stat st;

  if (!copy_user_string(user_path, path, sizeof(user_path)))
    return -EFAULT;
  if (!valid_user_pointer(user, sizeof(*user)))
    return -EFAULT;
  if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
    return -ENAMETOOLONG;
  if (!vfs_stat(kernel_path, &info))
    return -ENOENT;
  fill_linux_stat(&st, &info);
  cpu_stac();
  memcpy(user, &st, sizeof(st));
  cpu_clac();
  return 0;
}

static int64_t syscall_lstat_linux(const char *path, struct linux_stat *user) {
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  struct atto_stat info;
  struct linux_stat st;

  if (!copy_user_string(user_path, path, sizeof(user_path)))
    return -EFAULT;
  if (!valid_user_pointer(user, sizeof(*user)))
    return -EFAULT;
  if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
    return -ENAMETOOLONG;
  if (!vfs_lstat(kernel_path, &info))
    return -ENOENT;
  fill_linux_stat(&st, &info);
  cpu_stac();
  memcpy(user, &st, sizeof(st));
  cpu_clac();
  return 0;
}

static int64_t syscall_symlink(const char *target, const char *linkpath) {
  char user_target[PATH_BUFFER_SIZE];
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  char parent_path[PATH_BUFFER_SIZE];
  const char *name;
  struct vfs_node *parent = NULL;

  if (!copy_user_string(user_target, target, sizeof(user_target)))
    return -EFAULT;
  if (!copy_user_string(user_path, linkpath, sizeof(user_path)))
    return -EFAULT;
  if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
    return -ENAMETOOLONG;
  if (!split_parent(kernel_path, parent_path, sizeof(parent_path), &name))
    return -EINVAL;

  parent = vfs_lookup(parent_path);
  if (parent == NULL)
    return -ENOENT;
  if (!vfs_access(parent, task_current_uid(), task_current_gid(),
                  task_current_cap_effective(),
                  VFS_ACCESS_WRITE | VFS_ACCESS_EXEC))
    return -EACCES;

  return vfs_symlink(user_target, kernel_path);
}

static int64_t syscall_readlink(const char *path, char *user_buf,
                                uint64_t bufsiz) {
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  char target[PATH_BUFFER_SIZE];
  int result;
  size_t copy;

  if (bufsiz == 0)
    return -EINVAL;
  if (!copy_user_string(user_path, path, sizeof(user_path)))
    return -EFAULT;
  if (!valid_user_pointer(user_buf, bufsiz))
    return -EFAULT;
  if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
    return -ENAMETOOLONG;

  result = vfs_readlink(kernel_path, target, sizeof(target));
  if (result < 0)
    return result;

  copy = (size_t)result;
  if (copy > bufsiz)
    copy = (size_t)bufsiz;
  cpu_stac();
  memcpy(user_buf, target, copy);
  cpu_clac();
  return (int64_t)copy;
}

static int64_t syscall_fstat_linux(uint64_t fd, struct linux_stat *user) {
  struct file *file = task_get_file((int)fd);
  struct atto_stat info;
  struct linux_stat st;

  if (file == NULL)
    return -EBADF;
  if (!valid_user_pointer(user, sizeof(*user)))
    return -EFAULT;
  memset(&info, 0, sizeof(info));
  if (file->type == FILE_VFS && file->node != NULL) {
    const char *name = file->node->name[0] != '\0' ? file->node->name : "/";
    char path[PATH_BUFFER_SIZE];

    path[0] = '/';
    path[1] = '\0';
    if (name[0] != '\0') {
      size_t n = strlen(name);
      if (n + 2 < sizeof(path)) {
        memcpy(path + 1, name, n);
        path[1 + n] = '\0';
      }
    }
    /* fallback: use node metadata directly */
    info.size = file->node->size;
    info.mode = file->node->mode;
    info.uid = file->node->uid;
    info.gid = file->node->gid;
    if (file->node->type == VFS_DIR)
      info.type = ATTO_STAT_DIR;
    else if (file->node->type == VFS_BLOCK)
      info.type = ATTO_STAT_BLOCK;
    else if (file->node->type == VFS_SYMLINK)
      info.type = ATTO_STAT_SYMLINK;
    else
      info.type = ATTO_STAT_FILE;
    info.ino = (uint64_t)(uintptr_t)file->node;
    info.dev = 1;
  } else if (file->type == FILE_BLOCK) {
    info.type = ATTO_STAT_BLOCK;
    info.mode = 0600;
  } else {
    info.type = ATTO_STAT_FILE;
    info.mode = 0600;
    info.ino = (uint64_t)(uintptr_t)file;
    info.dev = 1;
  }
  fill_linux_stat(&st, &info);
  cpu_stac();
  memcpy(user, &st, sizeof(st));
  cpu_clac();
  return 0;
}

static int64_t syscall_newfstatat(int dirfd, const char *path, void *user,
                                  int flags) {
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  struct atto_stat info;
  struct linux_stat st;
  bool ok;

  if (!copy_user_string(user_path, path, sizeof(user_path)))
    return -EFAULT;
  if (user_path[0] == '/' || dirfd == AT_FDCWD) {
    if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
      return -ENAMETOOLONG;
  } else {
    return -EBADF;
  }
  if (!valid_user_pointer(user, sizeof(struct linux_stat)))
    return -EFAULT;
  if ((flags & AT_SYMLINK_NOFOLLOW) != 0)
    ok = vfs_lstat(kernel_path, &info);
  else
    ok = vfs_stat(kernel_path, &info);
  if (!ok)
    return -ENOENT;
  fill_linux_stat(&st, &info);
  cpu_stac();
  memcpy(user, &st, sizeof(st));
  cpu_clac();
  return 0;
}

static int64_t syscall_access_linux(const char *path, int mode) {
  char user_path[128];
  char kernel_path[PATH_BUFFER_SIZE];
  struct atto_stat info;
  uint32_t need = 0;

  (void)mode;
  if (!copy_user_string(user_path, path, sizeof(user_path)))
    return -EFAULT;
  if (!resolve_path(user_path, kernel_path, sizeof(kernel_path)))
    return -ENAMETOOLONG;
  if (!vfs_stat(kernel_path, &info))
    return -ENOENT;
  /* Minimal: existence check is enough for most uses; mode bits ignored. */
  (void)need;
  return 0;
}

static int64_t syscall_openat(int dirfd, const char *path, uint64_t flags,
                              uint64_t mode) {
  (void)mode;
  if (path == NULL)
    return -EFAULT;
  if (dirfd != AT_FDCWD) {
    char p[128];
    if (!copy_user_string(p, path, sizeof(p)))
      return -EFAULT;
    if (p[0] != '/')
      return -EBADF;
  }
  return syscall_open(path, flags);
}

static int64_t syscall_pipe2(int *user_fds, uint64_t flags) {
  int64_t r = syscall_pipe(user_fds);
  if (r < 0)
    return r;
  if ((flags & LINUX_O_NONBLOCK) != 0) {
    /* best effort: mark both ends nonblock */
    /* fds were copied to user; we can't read them back safely here, ignore */
  }
  (void)flags;
  return r;
}

static int64_t syscall_getdents64(uint64_t fd, void *dirp, uint64_t count) {
  struct file *file = task_get_file((int)fd);
  struct vfs_node *node;
  struct vfs_node *child = NULL;
  uint8_t *out;
  uint64_t pos = 0;
  uint64_t index;
  uint64_t want;

  if (file == NULL || (file->flags & FILE_READ) == 0)
    return -EBADF;
  if (file->type != FILE_VFS || file->node == NULL)
    return -ENOTDIR;
  node = file->node;
  if (vfs_type_of(node) != VFS_DIR)
    return -ENOTDIR;
  if (!valid_user_pointer(dirp, count))
    return -EFAULT;

  out = (uint8_t *)dirp;
  want = (uint64_t)file->offset;
  index = want;
  if (node->ops == NULL || node->ops->readdir == NULL) {
    uint64_t skipped = 0;

    child = node->children;
    while (child != NULL && skipped < want) {
      child = child->next;
      skipped++;
    }
  }

  for (;;) {
    char generated[VFS_NAME_SIZE];
    const char *name;
    enum vfs_type type;
    struct linux_dirent64 *de;
    size_t name_len;
    size_t reclen;

    if (node->ops != NULL && node->ops->readdir != NULL) {
      int result =
          node->ops->readdir(node, index, generated, sizeof(generated), &type);

      if (result < 0)
        break;
      name = generated;
    } else {
      if (child == NULL)
        break;
      name = child->name;
      type = vfs_type_of(child);
      child = child->next;
    }

    name_len = strlen(name);
    reclen = sizeof(struct linux_dirent64) + name_len + 1;
    reclen = (reclen + 7U) & ~(size_t)7U;

    if (pos + reclen > count)
      break;
    if (pos + reclen > USER_IO_LIMIT)
      break;
    de = (struct linux_dirent64 *)(out + pos);
    cpu_stac();
    de->d_ino = 1;
    de->d_off = (int64_t)(index + 1);
    de->d_reclen = (uint16_t)reclen;
    if (type == VFS_DIR)
      de->d_type = LINUX_DT_DIR;
    else if (type == VFS_BLOCK)
      de->d_type = LINUX_DT_BLK;
    else if (type == VFS_SYMLINK)
      de->d_type = LINUX_DT_LNK;
    else
      de->d_type = LINUX_DT_REG;
    memcpy(de->d_name, name, name_len + 1);
    cpu_clac();
    pos += reclen;
    index++;
  }
  if (pos > 0)
    file->offset = index;
  return (int64_t)pos;
}

static int64_t syscall_brk(uint64_t addr) {
  uint64_t cur = task_current_brk();
  uint64_t base = 0x0000000040000000ULL;

  if (cur == 0) {
    cur = base;
    (void)task_set_current_brk(cur);
  }
  if (addr == 0)
    return (int64_t)cur;
  if (addr < base || addr >= USER_ADDRESS_LIMIT)
    return (int64_t)cur;
  {
    uint64_t as_limit = task_rlimit_cur(RLIMIT_AS);
    uint64_t mmap_used = 0;
    uint64_t mmap_next = task_current_mmap_next();

    if (mmap_next > 0x0000001000000000ULL)
      mmap_used = mmap_next - 0x0000001000000000ULL;
    if (as_limit != RLIM_INFINITY) {
      uint64_t brk_used = addr - base;
      if (brk_used > as_limit || mmap_used > as_limit - brk_used)
        return -ENOMEM;
    }
  }

  /* map pages as needed */
  {
    uint64_t old_page =
        (cur + ATTO_PAGE_SIZE - 1) & ~(uint64_t)(ATTO_PAGE_SIZE - 1);
    uint64_t new_page =
        (addr + ATTO_PAGE_SIZE - 1) & ~(uint64_t)(ATTO_PAGE_SIZE - 1);
    uint64_t p;
    uint64_t delta = new_page > old_page ? (new_page - old_page) : 0;

    if (delta != 0 && task_current_cgroup_charge_mem(delta) < 0)
      return (int64_t)cur;

    for (p = old_page; p < new_page; p += ATTO_PAGE_SIZE) {
      uint64_t phys = phys_alloc_page();
      if (phys == 0) {
        task_current_cgroup_uncharge_mem(delta);
        return (int64_t)cur;
      }
      page_ref_set(phys, 1);
      memset(phys_to_virt(phys), 0, ATTO_PAGE_SIZE);
      if (!paging_map_page_in(task_current_cr3(), p, phys,
                              PAGING_USER | PAGING_WRITABLE)) {
        phys_free_page(phys);
        task_current_cgroup_uncharge_mem(delta);
        return (int64_t)cur;
      }
    }
    if (new_page < old_page)
      task_current_cgroup_uncharge_mem(old_page - new_page);
  }
  (void)task_set_current_brk(addr);
  return (int64_t)addr;
}

static int64_t syscall_mmap(uint64_t addr, uint64_t length, uint64_t prot,
                            uint64_t flags, uint64_t fd, uint64_t offset) {
  uint64_t map_addr;
  uint64_t pages;
  uint64_t i;
  uint64_t pflags = PAGING_USER;
  struct file *file = NULL;
  bool anonymous = (flags & LINUX_MAP_ANONYMOUS) != 0;
  bool is_private = (flags & LINUX_MAP_PRIVATE) != 0;
  bool is_shared = (flags & LINUX_MAP_SHARED) != 0;
  bool gpu = false;
  uint32_t vma_prot = 0;
  uint32_t vma_flags = 0;
  struct task_mm *mm;

  if (length == 0)
    return -EINVAL;
  if ((flags & LINUX_MAP_FIXED) != 0)
    return -EINVAL;
  if ((offset & (ATTO_PAGE_SIZE - 1)) != 0)
    return -EINVAL;
  if (!anonymous) {
    file = task_get_file((int)fd);
    if (file == NULL) {
      return -EBADF;
    }
    if ((file->flags & FILE_READ) == 0) {
      return -EACCES;
    }
    if (file->type == FILE_GPU) {
      gpu = true;
      if (!is_shared)
        return -EINVAL;
    } else if (file->type == FILE_VFS || file->type == FILE_BLOCK) {
      if (is_shared)
        return -ENOSYS;
      if (!is_private)
        return -EINVAL;
    } else {
      return -EACCES;
    }
  } else {
    if (is_shared)
      return -ENOSYS;
    if (!is_private)
      return -EINVAL;
  }

  pages = (length + ATTO_PAGE_SIZE - 1) / ATTO_PAGE_SIZE;
  /*
   * Non-fixed mappings ignore user-supplied hints and use the monotonic
   * per-process cursor. MAP_FIXED is rejected above.
   */
  (void)addr;
  map_addr = task_current_mmap_next();
  if (map_addr + pages * ATTO_PAGE_SIZE < map_addr ||
      map_addr + pages * ATTO_PAGE_SIZE >= USER_ADDRESS_LIMIT) {
    return -ENOMEM;
  }
  if (task_current_cgroup_charge_mem(pages * ATTO_PAGE_SIZE) < 0)
    return -ENOMEM;
  {
    uint64_t as_limit = task_rlimit_cur(RLIMIT_AS);

    if (as_limit != RLIM_INFINITY) {
      uint64_t brk_used = 0;
      uint64_t cur_brk = task_current_brk();
      uint64_t base = 0x0000000040000000ULL;
      uint64_t req = pages * ATTO_PAGE_SIZE;

      if (cur_brk > base)
        brk_used = cur_brk - base;
      if (req > as_limit || brk_used > as_limit - req) {
        return -ENOMEM;
      }
    }
  }
  if ((prot & LINUX_PROT_READ) != 0)
    vma_prot |= VMA_PROT_READ;
  if ((prot & LINUX_PROT_WRITE) != 0) {
    pflags |= PAGING_WRITABLE;
    vma_prot |= VMA_PROT_WRITE;
  }
  if ((prot & LINUX_PROT_EXEC) != 0)
    vma_prot |= VMA_PROT_EXEC;
  else
    pflags |= PAGING_NO_EXECUTE;
  /* Device mappings are shared; fork must not copy them on write. */
  if (gpu)
    pflags |= PAGING_SHARED;

  vma_flags = is_private ? VMA_FLAG_PRIVATE : VMA_FLAG_SHARED;
  if (anonymous)
    vma_flags |= VMA_FLAG_ANONYMOUS;
  else
    vma_flags |= VMA_FLAG_FILE;

  mm = task_current_mm();
  if (mm == NULL) {
    return -ENOMEM;
  }

  /*
   * File-backed VFS/block mappings are demand-paged: reserve the range and
   * record a VMA, but do not populate pages eagerly. Anonymous and GPU
   * mappings stay eager to keep the change bounded.
   */
  if (!anonymous && !gpu) {
    {
      int added = vma_add(mm, map_addr, map_addr + pages * ATTO_PAGE_SIZE,
                          vma_prot, vma_flags, file, offset);

      if (added < 0) {
        return -ENOMEM;
      }
    }
    task_set_current_mmap_next(map_addr + pages * ATTO_PAGE_SIZE);
    return (int64_t)map_addr;
  }

  for (i = 0; i < pages; i++) {
    uint64_t phys = 0;
    uint64_t va = map_addr + i * ATTO_PAGE_SIZE;

    if (gpu) {
      if (virtio_gpu_mmap(offset + i * ATTO_PAGE_SIZE, ATTO_PAGE_SIZE, &phys) !=
          0)
        goto fail;
      /*
       * DMA dumb-buffer pages are owned by the driver. Pin the refcount so
       * munmap's decref does not return the page to the physical allocator.
       */
      page_ref_set(phys, 2);
      if (!paging_map_page_in(task_current_cr3(), va, phys, pflags)) {
        page_ref_set(phys, 1);
        goto fail;
      }
    } else {
      phys = phys_alloc_page();
      if (phys == 0)
        goto fail;
      page_ref_set(phys, 1);
      memset(phys_to_virt(phys), 0, ATTO_PAGE_SIZE);
      if (!paging_map_page_in(task_current_cr3(), va, phys, pflags)) {
        page_ref_set(phys, 0);
        phys_free_page(phys);
        goto fail;
      }
    }
  }

  if (vma_add(mm, map_addr, map_addr + pages * ATTO_PAGE_SIZE, vma_prot,
              vma_flags, file, offset) < 0)
    goto fail;
  if (addr == 0)
    task_set_current_mmap_next(map_addr + pages * ATTO_PAGE_SIZE);
  return (int64_t)map_addr;

fail:
  while (i > 0) {
    uint64_t phys = 0;
    uint64_t va = map_addr + (i - 1) * ATTO_PAGE_SIZE;

    i--;
    if (paging_unmap_page_in(task_current_cr3(), va, &phys) && phys != 0) {
      if (!gpu && page_ref_dec(phys))
        phys_free_page(phys);
    }
  }
  return -ENOMEM;
}

static int64_t syscall_munmap(uint64_t addr, uint64_t length) {
  uint64_t pages;
  uint64_t i;
  uint64_t end;
  struct task_mm *mm;

  if ((addr & (ATTO_PAGE_SIZE - 1)) != 0 || length == 0)
    return -EINVAL;
  pages = (length + ATTO_PAGE_SIZE - 1) / ATTO_PAGE_SIZE;
  end = addr + pages * ATTO_PAGE_SIZE;
  mm = task_current_mm();
  if (mm != NULL)
    (void)vma_remove(mm, addr, end, task_current_cr3());

  /* Unmap any remaining pages (legacy mappings without VMAs). */
  for (i = 0; i < pages; i++) {
    uint64_t phys = 0;
    uint64_t va = addr + i * ATTO_PAGE_SIZE;

    if (paging_unmap_page_in(task_current_cr3(), va, &phys) && phys != 0) {
      if (page_ref_dec(phys))
        phys_free_page(phys);
    }
  }
  task_current_cgroup_uncharge_mem(pages * ATTO_PAGE_SIZE);
  return 0;
}

static int64_t syscall_mprotect(uint64_t addr, uint64_t length, uint64_t prot) {
  uint64_t pages;
  uint64_t i;
  uint64_t set_flags = PAGING_USER;
  uint64_t clear_flags = 0;
  uint32_t vma_prot = 0;
  struct task_mm *mm;

  if ((addr & (ATTO_PAGE_SIZE - 1)) != 0)
    return -EINVAL;
  if (length == 0)
    return 0;
  pages = (length + ATTO_PAGE_SIZE - 1) / ATTO_PAGE_SIZE;
  if ((prot & LINUX_PROT_READ) != 0)
    vma_prot |= VMA_PROT_READ;
  if ((prot & LINUX_PROT_WRITE) != 0) {
    set_flags |= PAGING_WRITABLE;
    vma_prot |= VMA_PROT_WRITE;
  } else {
    clear_flags |= PAGING_WRITABLE;
  }
  if ((prot & LINUX_PROT_EXEC) != 0)
    vma_prot |= VMA_PROT_EXEC;
  else
    set_flags |= PAGING_NO_EXECUTE;
  if ((prot & LINUX_PROT_EXEC) != 0)
    clear_flags |= PAGING_NO_EXECUTE;

  mm = task_current_mm();
  if (mm != NULL)
    (void)vma_protect(mm, addr, addr + pages * ATTO_PAGE_SIZE, vma_prot,
                      task_current_cr3());

  for (i = 0; i < pages; i++) {
    (void)paging_protect_page_in(task_current_cr3(), addr + i * ATTO_PAGE_SIZE,
                                 set_flags, clear_flags);
  }
  return 0;
}

static int64_t syscall_msync(uint64_t addr, uint64_t length, uint64_t flags) {
  struct task_mm *mm;
  uint64_t end;

  (void)flags;
  if ((addr & (ATTO_PAGE_SIZE - 1)) != 0)
    return -EINVAL;
  if (length == 0)
    return 0;
  length = (length + ATTO_PAGE_SIZE - 1) & ~(uint64_t)(ATTO_PAGE_SIZE - 1);
  end = addr + length;
  if (end < addr)
    return -ENOMEM;
  mm = task_current_mm();
  if (mm == NULL || !vma_lookup(mm, addr, NULL))
    return -ENOMEM;
  /*
   * Private file-backed mappings are copied on fault; writes do not dirty the
   * page cache. Shared file-backed writes are not supported, so there are no
   * dirty file-cache pages to flush for mmap yet.
   */
  (void)end;
  return 0;
}

static int64_t syscall_arch_prctl(uint64_t code, uint64_t addr) {
  if (code == ARCH_SET_FS) {
    if (addr >= USER_ADDRESS_LIMIT)
      return -EINVAL;
    task_set_fs_base(addr);
    return 0;
  }
  if (code == ARCH_GET_FS) {
    uint64_t value = task_current_fs_base();
    if (!valid_user_pointer((void *)addr, sizeof(value)))
      return -EFAULT;
    cpu_stac();
    memcpy((void *)(uintptr_t)addr, &value, sizeof(value));
    cpu_clac();
    return 0;
  }
  return -EINVAL;
}

static int64_t syscall_uname(void *buf) {
  struct linux_utsname u;
  struct uts_ns *ns = task_current_uts_ns();
  char hostname[65];
  char domain[65];

  if (!valid_user_pointer(buf, sizeof(u)))
    return -EFAULT;
  memset(&u, 0, sizeof(u));
  memcpy(u.sysname, "atto", 5);
  if (uts_ns_get_hostname(ns, hostname, sizeof(hostname)) < 0)
    memcpy(hostname, "atto", 5);
  if (uts_ns_get_domainname(ns, domain, sizeof(domain)) < 0)
    memcpy(domain, "(none)", 7);
  memcpy(u.nodename, hostname,
         strlen(hostname) < sizeof(u.nodename) ? strlen(hostname)
                                               : sizeof(u.nodename) - 1);
  memcpy(u.release, "0.2.0", 6);
  memcpy(u.version, "atto", 5);
  memcpy(u.machine, "x86_64", 7);
  memcpy(u.domainname, domain,
         strlen(domain) < sizeof(u.domainname) ? strlen(domain)
                                               : sizeof(u.domainname) - 1);
  cpu_stac();
  memcpy(buf, &u, sizeof(u));
  cpu_clac();
  return 0;
}

static int64_t syscall_sethostname(const char *name, uint64_t len) {
  char buf[65];
  struct uts_ns *ns = task_current_uts_ns();

  if (len == 0 || len >= sizeof(buf))
    return -EINVAL;
  if (!valid_user_pointer(name, len))
    return -EFAULT;
  cpu_stac();
  memcpy(buf, name, (size_t)len);
  cpu_clac();
  buf[len] = '\0';
  return uts_ns_set_hostname(ns, buf, (size_t)len);
}

static int64_t syscall_setdomainname(const char *name, uint64_t len) {
  char buf[65];
  struct uts_ns *ns = task_current_uts_ns();

  if (len >= sizeof(buf))
    return -EINVAL;
  if (len > 0 && !valid_user_pointer(name, len))
    return -EFAULT;
  if (len > 0) {
    cpu_stac();
    memcpy(buf, name, (size_t)len);
    cpu_clac();
  }
  buf[len] = '\0';
  return uts_ns_set_domainname(ns, buf, (size_t)len);
}

static int64_t syscall_gettimeofday(void *tv_user, void *tz_user) {
  struct linux_timeval tv;
  if (tv_user != NULL) {
    if (!valid_user_pointer(tv_user, sizeof(tv)))
      return -EFAULT;
    tv.tv_sec = (int64_t)time_now();
    tv.tv_usec = 0;
    cpu_stac();
    memcpy(tv_user, &tv, sizeof(tv));
    cpu_clac();
  }
  if (tz_user != NULL) {
    struct linux_timezone tz;
    if (!valid_user_pointer(tz_user, sizeof(tz)))
      return -EFAULT;
    tz.tz_minuteswest = 0;
    tz.tz_dsttime = 0;
    cpu_stac();
    memcpy(tz_user, &tz, sizeof(tz));
    cpu_clac();
  }
  return 0;
}

static int64_t syscall_clock_getres(uint64_t clock_id, void *user_ts) {
  struct user_timespec ts;

  if (clock_id != CLOCK_MONOTONIC && clock_id != CLOCK_REALTIME)
    return -EINVAL;
  if (user_ts == NULL)
    return 0;
  if (!valid_user_pointer(user_ts, sizeof(ts)))
    return -EFAULT;
  ts.tv_sec = 0;
  ts.tv_nsec = 10000000; /* 10ms */
  cpu_stac();
  memcpy(user_ts, &ts, sizeof(ts));
  cpu_clac();
  return 0;
}

static int64_t syscall_mount(const char *source, const char *target,
                             const char *fstype, uint64_t flags,
                             const void *data) {
  char ktarget[256];
  char ktype[32];

  (void)source;
  (void)flags;
  (void)data;
  if (!copy_user_string(ktarget, target, sizeof(ktarget)))
    return -EFAULT;
  if (!copy_user_string(ktype, fstype, sizeof(ktype)))
    return -EFAULT;
  if (strcmp(ktype, "proc") == 0) {
    if (procfs_mount(ktarget))
      return 0;
    return -EINVAL;
  }
  return -ENODEV;
}

static int64_t syscall_atto_cgroup(uint64_t cmd, uint64_t arg1, uint64_t arg2,
                                   uint64_t arg3) {
  switch (cmd) {
  case ATTO_CGROUP_NEW: {
    uint32_t id = 0;
    int rc = task_cgroup_new(&id);
    if (rc < 0)
      return rc;
    return (int64_t)id;
  }
  case ATTO_CGROUP_JOIN:
    return task_cgroup_join((uint32_t)arg1);
  case ATTO_CGROUP_SET:
    if (arg2 == ATTO_CGROUP_SET_PIDS_MAX)
      return task_cgroup_set((uint32_t)arg1, "pids.max", arg3);
    if (arg2 == ATTO_CGROUP_SET_MEM_MAX)
      return task_cgroup_set((uint32_t)arg1, "memory.max", arg3);
    if (arg2 == ATTO_CGROUP_SET_CPU_MAX)
      return task_cgroup_set((uint32_t)arg1, "cpu.max", arg3);
    return -EINVAL;
  case ATTO_CGROUP_KILL:
    return task_cgroup_kill((uint32_t)arg1);
  default:
    return -EINVAL;
  }
}

static int64_t syscall_getrandom(void *buf, uint64_t len, uint64_t flags) {
  uint8_t scratch[256];
  uint64_t count = len;

  (void)flags;
  if (len == 0)
    return 0;
  if (!valid_user_pointer(buf, len))
    return -EFAULT;
  if (count > sizeof(scratch))
    count = sizeof(scratch);
  if (!cpu_fill_random(scratch, (size_t)count))
    return -EIO;
  cpu_stac();
  memcpy(buf, scratch, (size_t)count);
  cpu_clac();
  return (int64_t)count;
}

static int64_t syscall_wait4(uint64_t pid, int *status, uint64_t options,
                             void *rusage) {
  int kernel_status = 0;
  int result;

  (void)rusage;
  if (status != NULL && (uintptr_t)status >= USER_ADDRESS_LIMIT)
    return -EFAULT;
  result = task_wait4((int)pid, status != NULL ? &kernel_status : NULL,
                      (int)options);
  if (result < 0)
    return result;
  if (status != NULL && result > 0) {
    cpu_stac();
    *status = kernel_status;
    cpu_clac();
  }
  return result;
}

static int64_t syscall_ioctl(uint64_t fd, uint64_t req, uint64_t arg) {
  struct file *file = task_get_file((int)fd);

  if (file == NULL)
    return -EBADF;

  if (req == LINUX_TIOCGWINSZ) {
    struct linux_winsize ws;
    if (!valid_user_pointer((void *)arg, sizeof(ws)))
      return -EFAULT;
    ws.ws_row = 25;
    ws.ws_col = 80;
    ws.ws_xpixel = 0;
    ws.ws_ypixel = 0;
    cpu_stac();
    memcpy((void *)arg, &ws, sizeof(ws));
    cpu_clac();
    return 0;
  }

  if (req == LINUX_TIOCGPGRP) {
    int pgrp = (int)task_get_foreground_pgrp();

    if (!valid_user_pointer((void *)arg, sizeof(pgrp)))
      return -EFAULT;
    cpu_stac();
    memcpy((void *)arg, &pgrp, sizeof(pgrp));
    cpu_clac();
    return 0;
  }

  if (req == LINUX_TIOCSPGRP) {
    int pgrp = 0;

    if (arg == 0 || !valid_user_pointer((void *)arg, sizeof(pgrp)))
      return -EFAULT;
    cpu_stac();
    memcpy(&pgrp, (const void *)arg, sizeof(pgrp));
    cpu_clac();
    if (pgrp <= 0)
      return -EINVAL;
    /*
     * Minimal: allow same-session callers to change fg pgrp. A full tty
     * would send SIGTTOU to background callers unless SIGTTOU is ignored.
     */
    return task_set_foreground_pgrp((uint32_t)pgrp);
  }

  if (req == LINUX_TCGETS) {
    struct linux_termios t;
    if (!valid_user_pointer((void *)arg, sizeof(t)))
      return -EFAULT;
    memset(&t, 0, sizeof(t));
    t.c_lflag = 0x0000000bU; /* ECHO|ICANON|ISIG-ish */
    t.c_oflag = 0x00000001U; /* OPOST */
    t.c_cflag = 0x00000030U;
    t.c_cc[6] = 4; /* VINTR */
    cpu_stac();
    memcpy((void *)arg, &t, sizeof(t));
    cpu_clac();
    return 0;
  }

  if (req == LINUX_TCSETS || req == LINUX_TCSETSW || req == LINUX_TCSETSF) {
    if (arg != 0 &&
        !valid_user_pointer((void *)arg, sizeof(struct linux_termios)))
      return -EFAULT;
    return 0;
  }

  if (file->type == FILE_GPU) {
    union {
      struct atto_gpu_info info;
      struct atto_gpu_create_dumb create;
      struct atto_gpu_map_dumb map;
      struct atto_gpu_handle handle;
      struct atto_gpu_scanout scanout;
      struct atto_gpu_cursor cursor;
    } karg;
    size_t size = 0;
    bool out = false;
    int ret;

    switch (req) {
    case ATTO_GPU_IOCTL_GET_INFO:
      size = sizeof(karg.info);
      out = true;
      break;
    case ATTO_GPU_IOCTL_CREATE_DUMB:
      size = sizeof(karg.create);
      out = true;
      break;
    case ATTO_GPU_IOCTL_MAP_DUMB:
      size = sizeof(karg.map);
      out = true;
      break;
    case ATTO_GPU_IOCTL_DESTROY_DUMB:
      size = sizeof(karg.handle);
      break;
    case ATTO_GPU_IOCTL_SET_SCANOUT:
      size = sizeof(karg.scanout);
      break;
    case ATTO_GPU_IOCTL_PAGE_FLIP:
      size = sizeof(karg.handle);
      break;
    case ATTO_GPU_IOCTL_CURSOR_SET:
      size = sizeof(karg.cursor);
      break;
    case ATTO_GPU_IOCTL_CURSOR_MOVE:
      size = sizeof(karg.cursor);
      break;
    default:
      return -ENOTTY;
    }

    if (!valid_user_pointer((void *)arg, size))
      return -EFAULT;
    memset(&karg, 0, sizeof(karg));
    cpu_stac();
    memcpy(&karg, (const void *)arg, size);
    cpu_clac();

    ret = virtio_gpu_ioctl(req, &karg);
    if (ret == 0 && out) {
      cpu_stac();
      memcpy((void *)arg, &karg, size);
      cpu_clac();
    }
    return ret;
  }

  if (file->type == FILE_SOCKET || file->type == FILE_CONSOLE)
    return 0;
  return -ENOTTY;
}

static int64_t syscall_rt_sigaction(uint64_t sig, const void *act, void *oldact,
                                    uint64_t sigsetsize) {
  struct linux_sigaction old;
  struct linux_sigaction sa;
  uint64_t old_handler = SIG_DFL;
  uint64_t old_flags = 0;
  uint64_t old_restorer = 0;
  uint64_t old_mask = 0;

  if (sigsetsize != sizeof(uint64_t) && sigsetsize != 0)
    return -EINVAL;

  if (act != NULL) {
    if (!valid_user_pointer(act, sizeof(sa)))
      return -EFAULT;
    cpu_stac();
    memcpy(&sa, act, sizeof(sa));
    cpu_clac();
    if (sa.sa_handler != SIG_DFL && sa.sa_handler != SIG_IGN) {
      if (sa.sa_handler >= USER_ADDRESS_LIMIT)
        return -EFAULT;
      if ((sa.sa_flags & SA_RESTORER) == 0 || sa.sa_restorer == 0) {
        sa.sa_restorer = USER_SIGRETURN_TRAMPOLINE;
        sa.sa_flags |= SA_RESTORER;
      }
      if (sa.sa_restorer >= USER_ADDRESS_LIMIT)
        return -EINVAL;
    }
  }

  if (task_sigaction((int)sig, act != NULL ? sa.sa_handler : (uint64_t)-1,
                     act != NULL ? sa.sa_flags : 0,
                     act != NULL ? sa.sa_restorer : 0,
                     act != NULL ? sa.sa_mask : 0, &old_handler, &old_flags,
                     &old_restorer, &old_mask) < 0)
    return -EINVAL;

  if (oldact != NULL) {
    if (!valid_user_pointer(oldact, sizeof(old)))
      return -EFAULT;
    memset(&old, 0, sizeof(old));
    old.sa_handler = old_handler;
    old.sa_flags = old_flags;
    old.sa_restorer = old_restorer;
    old.sa_mask = old_mask;
    cpu_stac();
    memcpy(oldact, &old, sizeof(old));
    cpu_clac();
  }
  return 0;
}

static int64_t syscall_rt_sigprocmask(uint64_t how, const void *set,
                                      void *oldset, uint64_t sigsetsize) {
  uint64_t oldmask = 0;
  uint64_t mask = 0;

  if (sigsetsize != sizeof(uint64_t) && sigsetsize != 0)
    return -EINVAL;

  if (set != NULL) {
    if (sigsetsize == 0)
      return -EINVAL;
    if (!valid_user_pointer(set, sizeof(mask)))
      return -EFAULT;
    cpu_stac();
    memcpy(&mask, set, sizeof(mask));
    cpu_clac();
    if (task_sigprocmask((int)how, mask, &oldmask) < 0)
      return -EINVAL;
  } else {
    (void)task_sigprocmask(SIG_SETMASK, 0, &oldmask);
    /* restore - query only */
    (void)task_sigprocmask(SIG_SETMASK, oldmask, NULL);
  }

  if (oldset != NULL) {
    if (!valid_user_pointer(oldset, sizeof(oldmask)))
      return -EFAULT;
    cpu_stac();
    memcpy(oldset, &oldmask, sizeof(oldmask));
    cpu_clac();
  }
  return 0;
}

static int64_t syscall_clock_nanosleep(uint64_t clock_id, uint64_t flags,
                                       const void *request, void *remain) {
  struct user_timespec req;
  uint64_t ticks;
  uint64_t deadline;
  int result;

  if (clock_id != CLOCK_MONOTONIC && clock_id != CLOCK_REALTIME)
    return -EINVAL;
  if (!valid_user_pointer(request, sizeof(req)))
    return -EFAULT;
  cpu_stac();
  memcpy(&req, request, sizeof(req));
  cpu_clac();
  ticks = ticks_from_timespec(&req);
  if (ticks == (uint64_t)-1)
    return -EINVAL;
  if ((flags & 1) != 0) { /* TIMER_ABSTIME */
    uint64_t now = sched_ticks();
    uint64_t abs = ticks;
    deadline = abs;
    if (abs <= now)
      return 0;
  } else {
    deadline = sched_ticks() + ticks;
  }
  result = sched_sleep_until(deadline);
  if (result < 0) {
    if (remain != NULL && valid_user_pointer(remain, sizeof(req))) {
      struct user_timespec rem;
      uint64_t now = sched_ticks();
      uint64_t left = now >= deadline ? 0 : deadline - now;
      timespec_from_ticks(left, &rem);
      cpu_stac();
      memcpy(remain, &rem, sizeof(rem));
      cpu_clac();
    }
    return -EINTR;
  }
  return 0;
}

void syscall_dispatch(struct syscall_frame *frame) {
  int64_t ret = -ENOSYS;
  trace_point(TRACE_SYSCALL, (uint32_t)frame->number, frame->arg1, frame->arg2);

  switch (frame->number) {
  case SYS_read:
    ret = syscall_read(frame->arg1, (void *)frame->arg2, frame->arg3);
    break;
  case SYS_write:
    ret = syscall_write(frame->arg1, (const void *)frame->arg2, frame->arg3);
    break;
  case SYS_open:
    ret = syscall_open((const char *)frame->arg1, frame->arg2);
    break;
  case SYS_close:
    ret = syscall_close(frame->arg1);
    break;
  case SYS_stat:
    ret = syscall_stat_linux((const char *)frame->arg1,
                             (struct linux_stat *)frame->arg2);
    break;
  case SYS_lstat:
    ret = syscall_lstat_linux((const char *)frame->arg1,
                              (struct linux_stat *)frame->arg2);
    break;
  case SYS_fstat:
    ret = syscall_fstat_linux(frame->arg1, (struct linux_stat *)frame->arg2);
    break;
  case SYS_poll:
    ret = syscall_poll((void *)frame->arg1, frame->arg2, (int64_t)frame->arg3);
    break;
  case SYS_lseek: {
    struct file *file = task_get_file((int)frame->arg1);
    int64_t offset = (int64_t)frame->arg2;
    uint64_t whence = frame->arg3;
    uint64_t base;

    if (file == NULL)
      ret = -EBADF;
    else if (file->type == FILE_PIPE || file->type == FILE_SOCKET ||
             file->type == FILE_EVENTFD || file->type == FILE_TIMERFD ||
             file->type == FILE_EPOLL)
      ret = -ESPIPE;
    else {
      if (whence == 0)
        base = 0;
      else if (whence == 1)
        base = file->offset;
      else if (whence == 2) {
        if (file->type == FILE_VFS && file->node != NULL)
          base = file->node->size;
        else
          base = file->offset;
      } else {
        ret = -EINVAL;
        break;
      }
      if ((int64_t)base + offset < 0)
        ret = -EINVAL;
      else {
        file->offset = (uint64_t)((int64_t)base + offset);
        ret = (int64_t)file->offset;
      }
    }
    break;
  }
  case SYS_mmap:
    ret = syscall_mmap(frame->arg1, frame->arg2, frame->arg3, frame->arg4,
                       frame->arg5, frame->arg6);
    break;
  case SYS_mprotect:
    ret = syscall_mprotect(frame->arg1, frame->arg2, frame->arg3);
    break;
  case SYS_munmap:
    ret = syscall_munmap(frame->arg1, frame->arg2);
    break;
  case SYS_msync:
    ret = syscall_msync(frame->arg1, frame->arg2, frame->arg3);
    break;
  case SYS_brk:
    ret = syscall_brk(frame->arg1);
    break;
  case SYS_rt_sigaction:
    ret = syscall_rt_sigaction(frame->arg1, (const void *)frame->arg2,
                               (void *)frame->arg3, frame->arg4);
    break;
  case SYS_rt_sigprocmask:
    ret = syscall_rt_sigprocmask(frame->arg1, (const void *)frame->arg2,
                                 (void *)frame->arg3, frame->arg4);
    break;
  case SYS_rt_sigreturn:
    ret = task_rt_sigreturn(frame);
    if (ret == 0) {
      /* rt_sigreturn restored frame->number (rax) already. */
      task_park_if_stopped();
      task_deliver_signals_syscall(frame);
      task_park_if_stopped();
      return;
    }
    break;
  case SYS_ioctl:
    ret = syscall_ioctl(frame->arg1, frame->arg2, frame->arg3);
    break;
  case SYS_readv:
    ret = syscall_readv(frame->arg1, (const struct linux_iovec *)frame->arg2,
                        frame->arg3);
    break;
  case SYS_writev:
    ret = syscall_writev(frame->arg1, (const struct linux_iovec *)frame->arg2,
                         frame->arg3);
    break;
  case SYS_access:
    ret = syscall_access_linux((const char *)frame->arg1, (int)frame->arg2);
    break;
  case SYS_pipe:
    ret = syscall_pipe((int *)frame->arg1);
    break;
  case SYS_select:
    ret = syscall_select(frame->arg1, (void *)frame->arg2, (void *)frame->arg3,
                         (void *)frame->arg4, (void *)frame->arg5);
    break;
  case SYS_sched_yield:
    schedule();
    ret = 0;
    break;
  case SYS_dup:
    ret = syscall_dup(frame->arg1);
    break;
  case SYS_dup2:
    ret = syscall_dup2(frame->arg1, frame->arg2);
    break;
  case SYS_nanosleep:
    ret = syscall_nanosleep((const void *)frame->arg1, (void *)frame->arg2);
    break;
  case SYS_getpid:
    ret = (int64_t)task_current_pid();
    break;
  case SYS_socket:
    ret = syscall_socket(frame->arg1, frame->arg2, frame->arg3);
    break;
  case SYS_connect:
    ret = syscall_connect(frame->arg1, (const void *)frame->arg2, frame->arg3);
    break;
  case SYS_accept:
    ret = syscall_accept(frame->arg1, (void *)frame->arg2, frame->arg3);
    break;
  case SYS_sendto:
    ret = syscall_sendto(frame->arg1, (const void *)frame->arg2, frame->arg3,
                         frame->arg4, (const void *)frame->arg5, frame->arg6);
    break;
  case SYS_recvfrom:
    ret = syscall_recvfrom(frame->arg1, (void *)frame->arg2, frame->arg3,
                           frame->arg4, (void *)frame->arg5, frame->arg6);
    break;
  case SYS_sendmsg:
  case SYS_recvmsg:
    ret = -ENOSYS;
    break;
  case SYS_shutdown:
    ret = syscall_shutdown(frame->arg1, frame->arg2);
    break;
  case SYS_bind:
    ret = syscall_bind(frame->arg1, (const void *)frame->arg2, frame->arg3);
    break;
  case SYS_listen:
    ret = syscall_listen(frame->arg1, frame->arg2);
    break;
  case SYS_getsockname:
    ret = syscall_getsockname(frame->arg1, (void *)frame->arg2,
                              (void *)frame->arg3);
    break;
  case SYS_getpeername:
    ret = syscall_getpeername(frame->arg1, (void *)frame->arg2,
                              (void *)frame->arg3);
    break;
  case SYS_setsockopt:
    ret = syscall_setsockopt(frame->arg1, frame->arg2, frame->arg3,
                             (const void *)frame->arg4, frame->arg5);
    break;
  case SYS_getsockopt:
    ret = syscall_getsockopt(frame->arg1, frame->arg2, frame->arg3,
                             (void *)frame->arg4, (void *)frame->arg5);
    break;
  case SYS_clone:
    ret = syscall_clone(frame);
    break;
  case SYS_fork:
  case SYS_vfork:
    ret = syscall_fork(frame);
    break;
  case SYS_execve:
    ret = syscall_execve(frame);
    if (ret == 0)
      return;
    break;
  case SYS_exit:
    if (task_current_tid() != task_current_pid())
      task_exit_thread((int)frame->arg1);
    syscall_exit(frame->arg1);
    return;
  case SYS_wait4:
    ret = syscall_wait4(frame->arg1, (int *)frame->arg2, frame->arg3,
                        (void *)frame->arg4);
    break;
  case SYS_kill:
    ret = task_send_signal((int)frame->arg1, (int)frame->arg2);
    break;
  case SYS_uname:
    ret = syscall_uname((void *)frame->arg1);
    break;
  case SYS_sethostname:
    ret = syscall_sethostname((const char *)frame->arg1, frame->arg2);
    break;
  case SYS_setdomainname:
    ret = syscall_setdomainname((const char *)frame->arg1, frame->arg2);
    break;
  case SYS_unshare:
    ret = task_unshare(frame->arg1);
    break;
  case SYS_setns:
    ret = task_setns((int)frame->arg1, (int)frame->arg2);
    break;
  case SYS_mount:
    ret = syscall_mount((const char *)frame->arg1, (const char *)frame->arg2,
                        (const char *)frame->arg3, frame->arg4,
                        (const void *)frame->arg5);
    break;
  case SYS_umount2:
    ret = -ENOSYS;
    break;
  case SYS_fcntl:
    ret = syscall_fcntl(frame->arg1, frame->arg2, frame->arg3);
    break;
  case SYS_fsync:
    (void)frame->arg1;
    ret = vfs_sync();
    break;
  case SYS_truncate:
    ret = syscall_truncate((const char *)frame->arg1, (int64_t)frame->arg2);
    break;
  case SYS_ftruncate:
    ret = syscall_ftruncate(frame->arg1, (int64_t)frame->arg2);
    break;
  case SYS_getdents:
  case SYS_getdents64:
    ret = syscall_getdents64(frame->arg1, (void *)frame->arg2, frame->arg3);
    break;
  case SYS_getcwd:
    ret = syscall_getcwd((char *)frame->arg1, frame->arg2);
    break;
  case SYS_chdir:
    ret = syscall_chdir((const char *)frame->arg1);
    break;
  case SYS_rename:
    ret = syscall_rename((const char *)frame->arg1, (const char *)frame->arg2);
    break;
  case SYS_mkdir:
    ret = syscall_mkdir((const char *)frame->arg1, frame->arg2);
    break;
  case SYS_rmdir:
  case SYS_unlink:
    ret = syscall_unlink((const char *)frame->arg1);
    break;
  case SYS_creat:
    ret = syscall_open((const char *)frame->arg1,
                       LINUX_O_CREAT | LINUX_O_WRONLY | 01000);
    break;
  case SYS_readlink:
    ret = syscall_readlink((const char *)frame->arg1, (char *)frame->arg2,
                           frame->arg3);
    break;
  case SYS_symlink:
    ret = syscall_symlink((const char *)frame->arg1, (const char *)frame->arg2);
    break;
  case SYS_chmod:
  case SYS_fchmod:
  case SYS_chown:
  case SYS_fchown:
    ret = 0;
    break;
  case SYS_umask:
    ret = 022;
    break;
  case SYS_gettimeofday:
    ret = syscall_gettimeofday((void *)frame->arg1, (void *)frame->arg2);
    break;
  case SYS_getrlimit: {
    struct atto_rlimit lim;

    if (!valid_user_pointer((void *)frame->arg2, sizeof(lim))) {
      ret = -EFAULT;
      break;
    }
    ret = task_rlimit_get((int)frame->arg1, &lim);
    if (ret == 0) {
      cpu_stac();
      memcpy((void *)frame->arg2, &lim, sizeof(lim));
      cpu_clac();
    }
    break;
  }
  case SYS_setrlimit: {
    struct atto_rlimit lim;

    if (!valid_user_pointer((const void *)frame->arg2, sizeof(lim))) {
      ret = -EFAULT;
      break;
    }
    cpu_stac();
    memcpy(&lim, (const void *)frame->arg2, sizeof(lim));
    cpu_clac();
    ret = task_rlimit_set((int)frame->arg1, &lim);
    break;
  }
  case SYS_getuid:
  case SYS_geteuid:
    ret = (int64_t)task_current_uid();
    break;
  case SYS_getgid:
  case SYS_getegid:
    ret = (int64_t)task_current_gid();
    break;
  case SYS_setuid:
    ret = (int64_t)task_current_setuid((uint32_t)frame->arg1);
    break;
  case SYS_setgid:
    ret = task_current_setgid((uint32_t)frame->arg1);
    break;
  case SYS_getppid:
    ret = (int64_t)task_current_ppid();
    break;
  case SYS_getpgrp:
    ret = (int64_t)task_current_pgid();
    break;
  case SYS_setpgid:
    ret = (int64_t)task_setpgid((uint32_t)frame->arg1, (uint32_t)frame->arg2);
    break;
  case SYS_getpgid: {
    uint32_t pgid = 0;
    int rc = task_getpgid((uint32_t)frame->arg1, &pgid);

    ret = rc < 0 ? rc : (int64_t)pgid;
    break;
  }
  case SYS_setsid:
    ret = (int64_t)task_setsid();
    break;
  case SYS_getsid: {
    uint32_t sid = 0;
    int rc = task_getsid((uint32_t)frame->arg1, &sid);

    ret = rc < 0 ? rc : (int64_t)sid;
    break;
  }
  case SYS_arch_prctl:
    ret = syscall_arch_prctl(frame->arg1, frame->arg2);
    break;
  case SYS_gettid:
    ret = (int64_t)task_current_tid();
    break;
  case SYS_futex:
    ret = syscall_futex(frame->arg1, frame->arg2, frame->arg3);
    break;
  case SYS_set_tid_address:
    ret = task_current_set_tid_address((uint32_t *)frame->arg1);
    break;
  case SYS_clock_gettime:
    ret = syscall_clock_gettime(frame->arg1, (void *)frame->arg2);
    break;
  case SYS_clock_getres:
    ret = syscall_clock_getres(frame->arg1, (void *)frame->arg2);
    break;
  case SYS_clock_nanosleep:
    ret =
        syscall_clock_nanosleep(frame->arg1, frame->arg2,
                                (const void *)frame->arg3, (void *)frame->arg4);
    break;
  case SYS_exit_group:
    task_exit_group((int)frame->arg1);
    return;
  case SYS_tgkill:
    ret = task_tgkill((int)frame->arg1, (int)frame->arg2, (int)frame->arg3);
    break;
  case SYS_openat:
    ret = syscall_openat((int)frame->arg1, (const char *)frame->arg2,
                         frame->arg3, frame->arg4);
    break;
  case SYS_mkdirat:
    if ((int)frame->arg1 != AT_FDCWD)
      ret = -EBADF;
    else
      ret = syscall_mkdir((const char *)frame->arg2, frame->arg3);
    break;
  case SYS_newfstatat:
    ret = syscall_newfstatat((int)frame->arg1, (const char *)frame->arg2,
                             (void *)frame->arg3, (int)frame->arg4);
    break;
  case SYS_unlinkat:
    if ((int)frame->arg1 != AT_FDCWD)
      ret = -EBADF;
    else
      ret = syscall_unlink((const char *)frame->arg2);
    break;
  case SYS_renameat:
    if ((int)frame->arg1 != AT_FDCWD || (int)frame->arg3 != AT_FDCWD)
      ret = -ENOSYS;
    else
      ret =
          syscall_rename((const char *)frame->arg2, (const char *)frame->arg4);
    break;
  case SYS_linkat:
    ret = -ENOSYS;
    break;
  case SYS_symlinkat:
    if ((int)frame->arg1 != AT_FDCWD) {
      char p[128];

      if (!copy_user_string(p, (const char *)frame->arg3, sizeof(p))) {
        ret = -EFAULT;
        break;
      }
      if (p[0] != '/') {
        ret = -EBADF;
        break;
      }
    }
    ret = syscall_symlink((const char *)frame->arg2, (const char *)frame->arg3);
    break;
  case SYS_readlinkat:
    if ((int)frame->arg1 != AT_FDCWD) {
      char p[128];
      if (!copy_user_string(p, (const char *)frame->arg2, sizeof(p)))
        ret = -EFAULT;
      else if (p[0] != '/')
        ret = -EBADF;
      else
        ret = syscall_readlink((const char *)frame->arg2, (char *)frame->arg3,
                               frame->arg4);
    } else {
      ret = syscall_readlink((const char *)frame->arg2, (char *)frame->arg3,
                             frame->arg4);
    }
    break;
  case SYS_fchmodat:
    ret = 0;
    break;
  case SYS_faccessat:
  case SYS_faccessat2:
    if ((int)frame->arg1 != AT_FDCWD)
      ret = -EBADF;
    else
      ret = syscall_access_linux((const char *)frame->arg2, (int)frame->arg3);
    break;
  case SYS_pselect6:
    ret =
        syscall_pselect6(frame->arg1, (void *)frame->arg2, (void *)frame->arg3,
                         (void *)frame->arg4, (const void *)frame->arg5,
                         (const void *)frame->arg6);
    break;
  case SYS_ppoll:
    ret = syscall_ppoll((void *)frame->arg1, frame->arg2,
                        (const void *)frame->arg3, (const void *)frame->arg4,
                        frame->arg5);
    break;
  case SYS_epoll_create1:
    ret = syscall_epoll_create1(frame->arg1);
    break;
  case SYS_epoll_ctl:
    ret = syscall_epoll_ctl(frame->arg1, frame->arg2, frame->arg3,
                            (void *)frame->arg4);
    break;
  case SYS_epoll_wait:
    ret = syscall_epoll_wait(frame->arg1, (void *)frame->arg2, frame->arg3,
                             (int64_t)frame->arg4);
    break;
  case SYS_epoll_pwait:
    ret = syscall_epoll_pwait(frame->arg1, (void *)frame->arg2, frame->arg3,
                              (int64_t)frame->arg4, (const void *)frame->arg5,
                              frame->arg6);
    break;
  case SYS_eventfd:
  case SYS_eventfd2:
    ret = syscall_eventfd2(frame->arg1, frame->arg2);
    break;
  case SYS_timerfd_create:
    ret = syscall_timerfd_create(frame->arg1, frame->arg2);
    break;
  case SYS_timerfd_settime:
    ret =
        syscall_timerfd_settime(frame->arg1, frame->arg2,
                                (const void *)frame->arg3, (void *)frame->arg4);
    break;
  case SYS_timerfd_gettime:
    ret = syscall_timerfd_gettime(frame->arg1, (void *)frame->arg2);
    break;
  case SYS_set_robust_list:
  case SYS_get_robust_list:
    ret = 0;
    break;
  case SYS_dup3:
    ret = syscall_dup2(frame->arg1, frame->arg2);
    break;
  case SYS_pipe2:
    ret = syscall_pipe2((int *)frame->arg1, frame->arg2);
    break;
  case SYS_prlimit64: {
    struct atto_rlimit lim;
    struct atto_rlimit old;
    int resource = (int)frame->arg2;
    uint32_t pid = (uint32_t)frame->arg1;

    if (pid != 0 && pid != task_current_pid()) {
      ret = -ESRCH;
      break;
    }
    if (frame->arg4 != 0) {
      if (!valid_user_pointer((void *)frame->arg4, sizeof(old))) {
        ret = -EFAULT;
        break;
      }
      ret = task_rlimit_get(resource, &old);
      if (ret < 0)
        break;
      cpu_stac();
      memcpy((void *)frame->arg4, &old, sizeof(old));
      cpu_clac();
    }
    if (frame->arg3 != 0) {
      if (!valid_user_pointer((const void *)frame->arg3, sizeof(lim))) {
        ret = -EFAULT;
        break;
      }
      cpu_stac();
      memcpy(&lim, (const void *)frame->arg3, sizeof(lim));
      cpu_clac();
      ret = task_rlimit_set(resource, &lim);
    } else {
      ret = 0;
    }
    break;
  }
  case SYS_getrandom:
    ret = syscall_getrandom((void *)frame->arg1, frame->arg2, frame->arg3);
    break;
  case SYS_atto_cgroup:
    ret =
        syscall_atto_cgroup(frame->arg1, frame->arg2, frame->arg3, frame->arg4);
    break;
  case SYS_statx:
    ret = -ENOSYS;
    break;
  case SYS_atto_dns_resolve:
    ret =
        syscall_dns_resolve((const char *)frame->arg1, (uint32_t *)frame->arg2);
    break;
  case SYS_atto_dns_query:
    ret = syscall_dns_query((const char *)frame->arg1, (uint32_t)frame->arg2,
                            (uint32_t *)frame->arg3);
    break;
  case SYS_atto_dns_resolve6:
    ret = syscall_dns_resolve6((const char *)frame->arg1, (void *)frame->arg2);
    break;
  case SYS_atto_dns_query6:
    ret = syscall_dns_query6((const char *)frame->arg1, (uint32_t)frame->arg2,
                             (void *)frame->arg3);
    break;
  case SYS_atto_net_inject_ra:
    if (!task_current_has_cap(ATTO_CAP_NET_ADMIN))
      ret = -EPERM;
    else
      ret = syscall_net_inject_ra((const void *)frame->arg1, frame->arg2);
    break;
  case SYS_atto_dhcp:
    ret = syscall_dhcp((void *)frame->arg1, (void *)frame->arg2,
                       (void *)frame->arg3, (void *)frame->arg4,
                       (const char *)frame->arg5);
    break;
  case SYS_atto_wifi:
    if (!task_current_has_cap(ATTO_CAP_NET_ADMIN))
      ret = -EPERM;
    else
      ret = syscall_atto_wifi(frame->arg1);
    break;
  case SYS_atto_capget: {
    struct atto_cap_set caps;

    if (!valid_user_pointer((void *)frame->arg1, sizeof(caps))) {
      ret = -EFAULT;
      break;
    }
    task_current_get_caps(&caps.effective, &caps.permitted, &caps.inheritable);
    cpu_stac();
    memcpy((void *)frame->arg1, &caps, sizeof(caps));
    cpu_clac();
    ret = 0;
    break;
  }
  case SYS_atto_capset: {
    struct atto_cap_set caps;

    if (!valid_user_pointer((const void *)frame->arg1, sizeof(caps))) {
      ret = -EFAULT;
      break;
    }
    cpu_stac();
    memcpy(&caps, (const void *)frame->arg1, sizeof(caps));
    cpu_clac();
    ret =
        task_current_set_caps(caps.effective, caps.permitted, caps.inheritable);
    break;
  }
  case SYS_atto_setfcap: {
    char user_path[128];
    char kernel_path[PATH_BUFFER_SIZE];
    struct atto_file_cap cap;
    struct atto_cap_set user_caps;

    if (!task_current_has_cap(ATTO_CAP_SYS_ADMIN)) {
      ret = -EPERM;
      break;
    }
    if (!copy_user_string(user_path, (const char *)frame->arg1,
                          sizeof(user_path))) {
      ret = -EFAULT;
      break;
    }
    if (!resolve_path(user_path, kernel_path, sizeof(kernel_path))) {
      ret = -ENAMETOOLONG;
      break;
    }
    if (!valid_user_pointer((const void *)frame->arg2, sizeof(user_caps))) {
      ret = -EFAULT;
      break;
    }
    cpu_stac();
    memcpy(&user_caps, (const void *)frame->arg2, sizeof(user_caps));
    cpu_clac();
    memset(&cap, 0, sizeof(cap));
    cap.permitted = user_caps.permitted;
    cap.inheritable = user_caps.inheritable;
    cap.effective = user_caps.effective != 0 ? 1 : 0;
    ret = cap_file_set(kernel_path, &cap);
    break;
  }

  default:
    ret = -ENOSYS;
    break;
  }

  frame->number = (uint64_t)ret;
  task_park_if_stopped();
  task_deliver_signals_syscall(frame);
  task_park_if_stopped();
}
