/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/compiler.h>
#include <atto/cpu.h>
#include <atto/errno.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/sched.h>
#include <atto/slab.h>
#include <atto/string.h>
#include <atto/user.h>
#include <atto/user_arch.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TASK_NAME_SIZE 16
#define TASK_STACK_PAGES 4
#define TASK_DEFAULT_QUANTUM 5

enum task_state {
  TASK_READY,
  TASK_RUNNING,
  TASK_ZOMBIE,
};

struct task {
  uint64_t rsp;
  struct task *next;
  void (*entry)(void *);
  void *arg;
  char name[TASK_NAME_SIZE];
  enum task_state state;
  unsigned int quantum;
  unsigned int ticks;
  uint64_t stack_top;
  uint64_t stack_phys;
  uint64_t cr3;
  uint64_t user_entry;
  uint64_t user_stack;
  bool is_user;
  uint32_t pid;
  uint32_t uid;
  uint32_t gid;
  int exit_status;
  struct task *parent;
  struct task *all_next;
  struct task_file files[TASK_MAX_FDS];
  struct user_context user_context;
};

struct sched_policy {
  void (*enqueue)(struct task *task);
  struct task *(*pick_next)(void);
  bool (*tick)(struct task *task);
};

static struct task boot_task;
static struct task *current_task;
static struct task *ready_head;
static struct task *ready_tail;
static struct task *all_tasks;
static struct task *init_task;
static uint32_t next_pid = 1;

extern void context_switch(uint64_t *old_rsp, uint64_t new_rsp);
void task_start(void);

static void copy_name(char *dest, const char *src, size_t size) {
  size_t index = 0;

  if (size == 0)
    return;

  if (src == NULL)
    src = "task";

  while (index + 1 < size && src[index] != '\0') {
    dest[index] = src[index];
    index++;
  }

  dest[index] = '\0';
}

static void task_clear_files(struct task *task) {
  memset(task->files, 0, sizeof(task->files));
  task->files[0].flags = TASK_FD_READ;
  task->files[1].flags = TASK_FD_WRITE;
  task->files[2].flags = TASK_FD_WRITE;
}

void sched_init(void) {
  copy_name(boot_task.name, "boot", sizeof(boot_task.name));
  boot_task.rsp = 0;
  boot_task.next = NULL;
  boot_task.entry = NULL;
  boot_task.arg = NULL;
  boot_task.state = TASK_RUNNING;
  boot_task.quantum = TASK_DEFAULT_QUANTUM;
  boot_task.ticks = 0;
  boot_task.stack_top = 0;
  boot_task.stack_phys = 0;
  boot_task.cr3 = paging_kernel_cr3();
  boot_task.user_entry = 0;
  boot_task.user_stack = 0;
  boot_task.is_user = false;
  boot_task.pid = 0;
  boot_task.uid = 0;
  boot_task.gid = 0;
  boot_task.exit_status = 0;
  boot_task.parent = NULL;
  boot_task.all_next = NULL;
  task_clear_files(&boot_task);

  current_task = &boot_task;
  ready_head = NULL;
  ready_tail = NULL;
  all_tasks = NULL;
  init_task = NULL;
  next_pid = 1;
}

static void rr_enqueue(struct task *task) {
  task->next = NULL;

  if (ready_tail != NULL)
    ready_tail->next = task;
  else
    ready_head = task;

  ready_tail = task;
}

static struct task *rr_pick_next(void) {
  struct task *task = ready_head;

  if (task != NULL) {
    ready_head = task->next;
    if (ready_head == NULL)
      ready_tail = NULL;
    task->next = NULL;
  }

  return task;
}

static bool rr_tick(struct task *task) {
  task->ticks++;
  if (task->ticks < task->quantum)
    return false;

  task->ticks = 0;

  if (task->state == TASK_RUNNING) {
    task->state = TASK_READY;
    rr_enqueue(task);
  }

  return true;
}

static const struct sched_policy rr_policy = {
    .enqueue = rr_enqueue,
    .pick_next = rr_pick_next,
    .tick = rr_tick,
};

static const struct sched_policy *policy = &rr_policy;

void sched_enqueue(struct task *task) {
  policy->enqueue(task);
}

void task_set_current_cr3(uint64_t cr3) {
  if (current_task != NULL)
    current_task->cr3 = cr3;
}

uint64_t task_current_cr3(void) {
  return current_task != NULL ? current_task->cr3 : 0;
}

uint32_t task_current_pid(void) {
  return current_task != NULL ? current_task->pid : 0;
}

uint32_t task_current_uid(void) {
  return current_task != NULL ? current_task->uid : 0;
}

uint32_t task_current_gid(void) {
  return current_task != NULL ? current_task->gid : 0;
}

uint32_t task_pid(const struct task *task) {
  return task != NULL ? task->pid : 0;
}

void task_set_init(struct task *task) {
  init_task = task;
}

bool task_current_is_init(void) {
  return current_task != NULL && current_task == init_task;
}

int task_current_setuid(uint32_t uid) {
  if (current_task == NULL || current_task->uid != 0)
    return -EPERM;

  current_task->uid = uid;
  current_task->gid = uid;
  return 0;
}

struct task_file *task_get_file(int fd) {
  if (current_task == NULL || fd < 0 || fd >= TASK_MAX_FDS)
    return NULL;
  if (fd >= 3 && current_task->files[fd].node == NULL)
    return NULL;

  return &current_task->files[fd];
}

int task_alloc_file(struct vfs_node *node, uint32_t flags) {
  int fd;

  if (current_task == NULL)
    return -EINVAL;

  for (fd = 3; fd < TASK_MAX_FDS; fd++) {
    if (current_task->files[fd].node != NULL)
      continue;

    current_task->files[fd].node = node;
    current_task->files[fd].offset = 0;
    current_task->files[fd].flags = flags;
    return fd;
  }

  return -EMFILE;
}

int task_close_file(int fd) {
  if (current_task == NULL || fd < 0 || fd >= TASK_MAX_FDS)
    return -EBADF;
  if (fd < 3)
    return 0;

  current_task->files[fd].node = NULL;
  current_task->files[fd].offset = 0;
  current_task->files[fd].flags = 0;
  return 0;
}

static void task_reap(struct task *task) {
  struct task **link = &all_tasks;

  while (*link != NULL && *link != task)
    link = &(*link)->all_next;
  if (*link == task)
    *link = task->all_next;

  if (task->stack_phys != 0)
    phys_free_pages(task->stack_phys, TASK_STACK_PAGES);

  kfree(task);
}

int task_wait_for_child(int *status) {
  for (;;) {
    struct task *child = all_tasks;
    bool has_child = false;

    while (child != NULL) {
      struct task *next = child->all_next;

      if (child->parent == current_task) {
        has_child = true;
        if (child->state == TASK_ZOMBIE) {
          int pid = (int)child->pid;

          if (status != NULL)
            *status = child->exit_status;
          task_reap(child);
          return pid;
        }
      }

      child = next;
    }

    if (!has_child)
      return -ECHILD;

    cpu_enable_interrupts();
    cpu_wait_for_interrupt();
    cpu_disable_interrupts();
  }
}

void schedule(void) {
  uint64_t flags = cpu_save_flags();
  struct task *previous = current_task;
  struct task *next = policy->pick_next();

  if (next == NULL) {
    cpu_restore_flags(flags);
    return;
  }

  if (next == previous) {
    next->state = TASK_RUNNING;
    cpu_restore_flags(flags);
    return;
  }

  next->state = TASK_RUNNING;
  current_task = next;
  cpu_set_kernel_stack(next->stack_top);
  paging_switch(next->cr3);
  context_switch(&previous->rsp, next->rsp);
  cpu_restore_flags(flags);
}

void sched_tick(void) {
  struct task *current = current_task;

  if (current == NULL)
    return;

  if (policy->tick(current))
    schedule();
}

static struct task *task_alloc(const char *name, unsigned int quantum) {
  struct task *task = kmalloc(sizeof(struct task));
  uint64_t stack_phys;
  uint64_t *stack;
  uint64_t *stack_pointer;

  if (task == NULL)
    return NULL;

  stack_phys = phys_alloc_pages(TASK_STACK_PAGES);
  if (stack_phys == 0) {
    kfree(task);
    return NULL;
  }

  stack = phys_to_virt(stack_phys);
  stack_pointer =
      stack + (TASK_STACK_PAGES * ATTO_PAGE_SIZE / sizeof(uint64_t));

  *--stack_pointer = 0;
  *--stack_pointer = (uint64_t)(uintptr_t)task_start;
  *--stack_pointer = 0;
  *--stack_pointer = 0;
  *--stack_pointer = 0;
  *--stack_pointer = 0;
  *--stack_pointer = 0;
  *--stack_pointer = 0;

  task->rsp = (uint64_t)(uintptr_t)stack_pointer;
  task->next = NULL;
  task->entry = NULL;
  task->arg = NULL;
  task->state = TASK_READY;
  task->quantum = quantum != 0 ? quantum : TASK_DEFAULT_QUANTUM;
  task->ticks = 0;
  task->stack_top =
      (uint64_t)(uintptr_t)stack + TASK_STACK_PAGES * ATTO_PAGE_SIZE;
  task->stack_phys = stack_phys;
  task->cr3 = paging_kernel_cr3();
  task->user_entry = 0;
  task->user_stack = 0;
  task->is_user = false;
  task->pid = 0;
  task->uid = 0;
  task->gid = 0;
  task->exit_status = 0;
  task->parent = NULL;
  task->all_next = all_tasks;
  memset(&task->user_context, 0, sizeof(task->user_context));
  all_tasks = task;
  copy_name(task->name, name, sizeof(task->name));
  task_clear_files(task);

  return task;
}

ATTO_NORETURN static void user_task_start(void *arg) {
  struct task *task = arg;

  cpu_set_kernel_stack(task->stack_top);
  enter_user_context(&task->user_context);
}

struct task *task_create(const char *name, void (*entry)(void *), void *arg,
                         unsigned int quantum) {
  struct task *task = task_alloc(name, quantum);

  if (task == NULL)
    return NULL;

  task->entry = entry;
  task->arg = arg;
  sched_enqueue(task);
  return task;
}

struct task *task_create_user(const char *name, uint64_t cr3, uint64_t entry,
                              uint64_t stack, unsigned int quantum) {
  struct task *task = task_alloc(name, quantum);

  if (task == NULL)
    return NULL;

  task->entry = user_task_start;
  task->arg = task;
  task->cr3 = cr3;
  task->user_entry = entry;
  task->user_stack = stack;
  task->is_user = true;
  task->pid = next_pid++;
  task->user_context.rip = entry;
  task->user_context.rsp = stack;
  task->user_context.rflags = 0x202;
  task->user_context.rax = 0;
  sched_enqueue(task);
  return task;
}

struct task *task_fork_current(uint64_t cr3,
                               const struct user_context *context) {
  struct task *child;

  if (current_task == NULL || context == NULL)
    return NULL;

  child = task_alloc("child", TASK_DEFAULT_QUANTUM);
  if (child == NULL)
    return NULL;

  child->entry = user_task_start;
  child->arg = child;
  child->cr3 = cr3;
  child->user_entry = context->rip;
  child->user_stack = context->rsp;
  child->is_user = true;
  child->user_context = *context;
  child->user_context.rax = 0;
  child->pid = next_pid++;
  child->uid = current_task->uid;
  child->gid = current_task->gid;
  child->parent = current_task;
  memcpy(child->files, current_task->files, sizeof(child->files));

  sched_enqueue(child);
  return child;
}

void task_start(void) {
  struct task *task = current_task;

  cpu_enable_interrupts();
  task->entry(task->arg);
  task_exit(0);
}

ATTO_NORETURN void task_exit(int status) {
  uint64_t flags = cpu_save_flags();

  if (current_task != NULL) {
    current_task->exit_status = status;
    if (current_task == init_task)
      user_note_init_exit();
    current_task->state = TASK_ZOMBIE;
  }

  schedule();
  cpu_restore_flags(flags);
  cpu_halt_forever();
}
