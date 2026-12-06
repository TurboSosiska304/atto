/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/compiler.h>
#include <atto/cpu.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/sched.h>
#include <atto/slab.h>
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
  TASK_DEAD,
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
  uint64_t cr3;
  uint64_t user_entry;
  uint64_t user_stack;
  bool is_user;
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

void sched_init(void) {
  copy_name(boot_task.name, "boot", sizeof(boot_task.name));
  boot_task.rsp = 0;
  boot_task.next = NULL;
  boot_task.entry = NULL;
  boot_task.arg = NULL;
  boot_task.state = TASK_RUNNING;
  boot_task.quantum = TASK_DEFAULT_QUANTUM;
  boot_task.ticks = 0;
  boot_task.cr3 = paging_kernel_cr3();

  current_task = &boot_task;
  ready_head = NULL;
  ready_tail = NULL;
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
  task->stack_top =
      (uint64_t)(uintptr_t)stack + TASK_STACK_PAGES * ATTO_PAGE_SIZE;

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
  task->cr3 = paging_kernel_cr3();
  task->user_entry = 0;
  task->user_stack = 0;
  task->is_user = false;
  copy_name(task->name, name, sizeof(task->name));

  return task;
}

ATTO_NORETURN static void user_task_start(void *arg) {
  struct task *task = arg;

  cpu_set_kernel_stack(task->stack_top);
  enter_user_mode(task->user_entry, task->user_stack);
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
  sched_enqueue(task);
  return task;
}

void task_start(void) {
  struct task *task = current_task;

  cpu_enable_interrupts();
  task->entry(task->arg);
  task_exit();
}

ATTO_NORETURN void task_exit(void) {
  uint64_t flags = cpu_save_flags();

  current_task->state = TASK_DEAD;
  schedule();
  cpu_restore_flags(flags);
  cpu_halt_forever();
}
