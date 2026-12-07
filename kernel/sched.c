/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/compiler.h>
#include <atto/cpu.h>
#include <atto/errno.h>
#include <atto/file.h>
#include <atto/lapic.h>
#include <atto/paging.h>
#include <atto/phys.h>
#include <atto/sched.h>
#include <atto/signal.h>
#include <atto/slab.h>
#include <atto/smp.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/user.h>
#include <atto/user_arch.h>
#include <atto/wait.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TASK_NAME_SIZE 16
#define TASK_STACK_PAGES 8
#define TASK_DEFAULT_QUANTUM 5
#define TASK_CWD_SIZE 128

enum task_state {
  TASK_READY,
  TASK_RUNNING,
  TASK_BLOCKED,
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
  bool is_idle;
  uint32_t pid;
  uint32_t uid;
  uint32_t gid;
  int exit_status;
  int pending_signal;
  uint64_t signal_handlers[32];
  char cwd[TASK_CWD_SIZE];
  struct task *parent;
  struct task *all_next;
  struct file *files[TASK_MAX_FDS];
  struct user_context user_context;
  struct task *wait_next;
  struct wait_queue *waiting_on;
  uint64_t wake_tick;
  bool wait_timed_out;
  bool wait_interrupted;
};

static struct task boot_task;
static struct task *ready_head;
static struct task *ready_tail;
static struct task *all_tasks;
static struct task *init_task;
static uint32_t next_pid = 1;
static struct spinlock sched_lock = SPINLOCK_INIT("sched");
static struct wait_queue child_wait_queue;

static void wake_task_locked(struct task *task);

extern void context_switch(uint64_t *old_rsp, uint64_t new_rsp);
void task_start(void);

static struct task *current_task_local(void) {
  struct cpu_local *cpu = cpu_local();

  if (cpu == NULL || cpu->current_task == NULL)
    return &boot_task;
  return cpu->current_task;
}

static void set_current_task_local(struct task *task) {
  struct cpu_local *cpu = cpu_local();

  if (cpu != NULL)
    cpu->current_task = task;
}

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

static bool task_clear_files(struct task *task) {
  int index;

  for (index = 0; index < TASK_MAX_FDS; index++)
    task->files[index] = NULL;

  task->files[0] = file_alloc_console(FILE_READ);
  task->files[1] = file_alloc_console(FILE_WRITE);
  task->files[2] = file_alloc_console(FILE_WRITE);
  if (task->files[0] == NULL || task->files[1] == NULL ||
      task->files[2] == NULL) {
    for (index = 0; index < 3; index++) {
      file_unref(task->files[index]);
      task->files[index] = NULL;
    }
    return false;
  }

  return true;
}

static void enqueue_locked(struct task *task) {
  task->next = NULL;
  if (ready_tail != NULL)
    ready_tail->next = task;
  else
    ready_head = task;
  ready_tail = task;
}

static struct task *dequeue_locked(void) {
  struct task *task = ready_head;

  if (task != NULL) {
    ready_head = task->next;
    if (ready_head == NULL)
      ready_tail = NULL;
    task->next = NULL;
  }

  return task;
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
  boot_task.is_idle = false;
  boot_task.pid = 0;
  boot_task.uid = 0;
  boot_task.gid = 0;
  boot_task.exit_status = 0;
  boot_task.pending_signal = 0;
  memset(boot_task.signal_handlers, 0, sizeof(boot_task.signal_handlers));
  copy_name(boot_task.cwd, "/", sizeof(boot_task.cwd));
  boot_task.parent = NULL;
  boot_task.all_next = NULL;
  boot_task.wait_next = NULL;
  boot_task.waiting_on = NULL;
  boot_task.wake_tick = 0;
  boot_task.wait_timed_out = false;
  boot_task.wait_interrupted = false;
  (void)task_clear_files(&boot_task);

  ready_head = NULL;
  ready_tail = NULL;
  all_tasks = NULL;
  init_task = NULL;
  next_pid = 1;
  wait_queue_init(&child_wait_queue, "child");
  set_current_task_local(&boot_task);
}

void sched_enqueue(struct task *task) {
  uint64_t flags = spin_lock_irqsave(&sched_lock);

  if (task != NULL && task->state != TASK_ZOMBIE) {
    task->state = TASK_READY;
    enqueue_locked(task);
  }
  spin_unlock_irqrestore(&sched_lock, flags);
}

void task_set_current_cr3(uint64_t cr3) {
  struct task *current = current_task_local();

  current->cr3 = cr3;
}

uint64_t task_current_cr3(void) {
  return current_task_local()->cr3;
}

uint32_t task_current_pid(void) {
  return current_task_local()->pid;
}

uint32_t task_current_uid(void) {
  return current_task_local()->uid;
}

uint32_t task_current_gid(void) {
  return current_task_local()->gid;
}

uint32_t task_pid(const struct task *task) {
  return task != NULL ? task->pid : 0;
}

const char *task_current_cwd(void) {
  return current_task_local()->cwd;
}

void task_set_cwd(const char *path) {
  copy_name(current_task_local()->cwd, path, sizeof(current_task_local()->cwd));
}

void task_set_init(struct task *task) {
  init_task = task;
}

bool task_current_is_init(void) {
  return current_task_local() == init_task && init_task != NULL;
}

int task_current_setuid(uint32_t uid) {
  struct task *current = current_task_local();

  if (current->uid != 0)
    return -EPERM;

  current->uid = uid;
  current->gid = uid;
  return 0;
}

struct file *task_get_file(int fd) {
  struct task *current = current_task_local();

  if (fd < 0 || fd >= TASK_MAX_FDS)
    return NULL;

  return current->files[fd];
}

int task_alloc_file(struct file *file) {
  struct task *current = current_task_local();
  int fd;

  if (file == NULL)
    return -EINVAL;

  for (fd = 3; fd < TASK_MAX_FDS; fd++) {
    if (current->files[fd] != NULL)
      continue;

    current->files[fd] = file;
    return fd;
  }

  return -EMFILE;
}

int task_close_file(int fd) {
  struct task *current = current_task_local();

  if (fd < 0 || fd >= TASK_MAX_FDS)
    return -EBADF;
  if (current->files[fd] == NULL)
    return -EBADF;

  file_unref(current->files[fd]);
  current->files[fd] = NULL;
  return 0;
}

int task_dup_file(int oldfd) {
  struct file *file = task_get_file(oldfd);
  int fd;

  if (file == NULL)
    return -EBADF;

  file_ref(file);
  fd = task_alloc_file(file);
  if (fd < 0)
    file_unref(file);
  return fd;
}

int task_dup2_file(int oldfd, int newfd) {
  struct task *current = current_task_local();
  struct file *file = task_get_file(oldfd);

  if (file == NULL || newfd < 0 || newfd >= TASK_MAX_FDS)
    return -EBADF;
  if (oldfd == newfd)
    return newfd;

  if (current->files[newfd] != NULL)
    file_unref(current->files[newfd]);

  file_ref(file);
  current->files[newfd] = file;
  return newfd;
}

int task_send_signal(int pid, int sig) {
  uint64_t flags = spin_lock_irqsave(&sched_lock);
  struct task *task = all_tasks;

  if (sig <= 0 || sig >= 32) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -EINVAL;
  }

  while (task != NULL && task->pid != (uint32_t)pid)
    task = task->all_next;
  if (task == NULL || task->state == TASK_ZOMBIE) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -ESRCH;
  }

  if (sig != SIGKILL && task->signal_handlers[sig] == SIG_IGN) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return 0;
  }
  if (sig != SIGKILL && task->signal_handlers[sig] != SIG_DFL) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -ENOSYS;
  }

  if (task == current_task_local()) {
    spin_unlock_irqrestore(&sched_lock, flags);
    task_exit(sig);
  }

  task->pending_signal = sig;
  if (task->state == TASK_BLOCKED) {
    task->wait_interrupted = true;
    wake_task_locked(task);
  }
  spin_unlock_irqrestore(&sched_lock, flags);
  return 0;
}

int64_t task_set_signal_handler(int sig, uint64_t handler) {
  struct task *current = current_task_local();
  uint64_t previous;

  if (sig <= 0 || sig >= 32 || sig == SIGKILL)
    return -EINVAL;
  if (handler != SIG_DFL && handler != SIG_IGN)
    return -ENOSYS;

  previous = current->signal_handlers[sig];
  current->signal_handlers[sig] = handler;
  return (int64_t)previous;
}

static void task_reap(struct task *task) {
  struct task **link = &all_tasks;

  while (*link != NULL && *link != task)
    link = &(*link)->all_next;
  if (*link == task)
    *link = task->all_next;

  paging_destroy_address_space(task->cr3);
  if (task->stack_phys != 0)
    phys_free_pages(task->stack_phys, TASK_STACK_PAGES);

  kfree(task);
}

int task_wait_for_child(int *status) {
  for (;;) {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    struct task *child = all_tasks;
    bool has_child = false;

    while (child != NULL) {
      struct task *next = child->all_next;

      if (child->parent == current_task_local()) {
        has_child = true;
        if (child->state == TASK_ZOMBIE) {
          int pid = (int)child->pid;

          if (status != NULL)
            *status = child->exit_status;
          task_reap(child);
          spin_unlock_irqrestore(&sched_lock, flags);
          return pid;
        }
      }

      child = next;
    }
    spin_unlock_irqrestore(&sched_lock, flags);

    if (!has_child)
      return -ECHILD;

    (void)wait_queue_wait(&child_wait_queue, true, 0);
  }
}

void wait_queue_init(struct wait_queue *queue, const char *name) {
  spinlock_init(&queue->lock, name);
  queue->head = NULL;
  queue->tail = NULL;
}

bool wait_queue_empty(struct wait_queue *queue) {
  uint64_t flags;
  bool empty;

  if (queue == NULL)
    return true;
  flags = spin_lock_irqsave(&queue->lock);
  empty = queue->head == NULL;
  spin_unlock_irqrestore(&queue->lock, flags);
  return empty;
}

static void wait_queue_enqueue_locked(struct wait_queue *queue,
                                      struct task *task) {
  task->wait_next = NULL;
  task->waiting_on = queue;
  if (queue->tail != NULL)
    queue->tail->wait_next = task;
  else
    queue->head = task;
  queue->tail = task;
}

static void wait_queue_detach_locked(struct wait_queue *queue,
                                     struct task *task) {
  struct task **link;

  if (queue == NULL || task == NULL)
    return;
  link = &queue->head;
  while (*link != NULL && *link != task)
    link = &(*link)->wait_next;
  if (*link == task)
    *link = task->wait_next;
  if (queue->tail == task) {
    struct task *cursor = queue->head;
    struct task *last = NULL;

    while (cursor != NULL) {
      last = cursor;
      cursor = cursor->wait_next;
    }
    queue->tail = last;
  }
  task->wait_next = NULL;
  task->waiting_on = NULL;
}

static void wake_one_queue(struct wait_queue *queue) {
  for (;;) {
    uint64_t flags = spin_lock_irqsave(&queue->lock);
    struct task *task = queue->head;

    if (task != NULL) {
      queue->head = task->wait_next;
      if (queue->head == NULL)
        queue->tail = NULL;
      task->wait_next = NULL;
      task->waiting_on = NULL;
    }
    spin_unlock_irqrestore(&queue->lock, flags);

    if (task == NULL)
      return;

    {
      uint64_t sflags = spin_lock_irqsave(&sched_lock);
      if (task->state == TASK_BLOCKED) {
        task->state = TASK_READY;
        enqueue_locked(task);
        spin_unlock_irqrestore(&sched_lock, sflags);
        return;
      }
      spin_unlock_irqrestore(&sched_lock, sflags);
    }
    /* Task was already woken by timeout/signal; try next. */
  }
}

void wait_queue_wake_one(struct wait_queue *queue) {
  if (queue != NULL)
    wake_one_queue(queue);
}

void wait_queue_wake_all(struct wait_queue *queue) {
  uint64_t flags;
  struct task *list;

  if (queue == NULL)
    return;

  flags = spin_lock_irqsave(&queue->lock);
  list = queue->head;
  queue->head = NULL;
  queue->tail = NULL;
  while (list != NULL) {
    struct task *next = list->wait_next;

    list->wait_next = NULL;
    list->waiting_on = NULL;
    {
      uint64_t sflags = spin_lock_irqsave(&sched_lock);
      if (list->state == TASK_BLOCKED) {
        list->state = TASK_READY;
        enqueue_locked(list);
      }
      spin_unlock_irqrestore(&sched_lock, sflags);
    }
    list = next;
  }
  spin_unlock_irqrestore(&queue->lock, flags);
}

int wait_queue_wait(struct wait_queue *queue, bool interruptible,
                    uint64_t deadline_ticks) {
  struct task *current = current_task_local();
  uint64_t flags;

  if (queue == NULL || current == NULL)
    return -EINVAL;

  if (interruptible && current->pending_signal != 0)
    return -EINTR;

  flags = spin_lock_irqsave(&queue->lock);
  {
    uint64_t sflags = spin_lock_irqsave(&sched_lock);

    current->wait_timed_out = false;
    current->wait_interrupted = false;
    current->wake_tick = deadline_ticks;
    wait_queue_enqueue_locked(queue, current);
    current->state = TASK_BLOCKED;
    spin_unlock_irqrestore(&sched_lock, sflags);
  }
  spin_unlock_irqrestore(&queue->lock, flags);

  schedule();

  flags = spin_lock_irqsave(&queue->lock);
  if (current->waiting_on == queue)
    wait_queue_detach_locked(queue, current);
  spin_unlock_irqrestore(&queue->lock, flags);

  if (current->wait_timed_out)
    return -ETIMEDOUT;
  if (interruptible && current->wait_interrupted)
    return -EINTR;
  if (interruptible && current->pending_signal != 0)
    return -EINTR;
  return 0;
}

static void sched_switch(struct task *previous, struct task *next,
                         uint64_t flags) {
  next->state = TASK_RUNNING;
  set_current_task_local(next);
  if (next->stack_top != 0)
    cpu_set_kernel_stack(next->stack_top);
  if (next->cr3 != 0)
    paging_switch(next->cr3);
  context_switch(&previous->rsp, next->rsp);
  spin_unlock(&sched_lock);
  cpu_restore_flags(flags);
}

void schedule(void) {
  uint64_t flags = spin_lock_irqsave(&sched_lock);
  struct task *previous = current_task_local();
  struct task *next = dequeue_locked();

  if (next == NULL) {
    struct cpu_local *cpu = cpu_local();

    if (previous->state == TASK_RUNNING && !previous->is_idle) {
      spin_unlock_irqrestore(&sched_lock, flags);
      return;
    }
    if (cpu != NULL && cpu->idle_task != NULL && previous != cpu->idle_task)
      next = cpu->idle_task;
    else {
      spin_unlock_irqrestore(&sched_lock, flags);
      return;
    }
  }

  if (next == previous) {
    next->state = TASK_RUNNING;
    spin_unlock_irqrestore(&sched_lock, flags);
    return;
  }

  if (previous->state == TASK_RUNNING && !previous->is_idle) {
    previous->state = TASK_READY;
    enqueue_locked(previous);
  }

  sched_switch(previous, next, flags);
}

uint64_t sched_ticks(void) {
  return lapic_timer_ticks();
}

int sched_sleep_until(uint64_t deadline_ticks) {
  struct wait_queue queue;
  int result;

  wait_queue_init(&queue, "sleep");
  result = wait_queue_wait(&queue, true, deadline_ticks);
  if (result == -ETIMEDOUT)
    return 0;
  return result;
}

static void wake_task_locked(struct task *task) {
  if (task == NULL || task->state != TASK_BLOCKED)
    return;
  task->state = TASK_READY;
  enqueue_locked(task);
}

static void wake_timeouts_locked(uint64_t now) {
  struct task *task = all_tasks;

  while (task != NULL) {
    if (task->state == TASK_BLOCKED && task->wake_tick != 0 &&
        (int64_t)(now - task->wake_tick) >= 0) {
      task->wait_timed_out = true;
      wake_task_locked(task);
    }
    task = task->all_next;
  }
}

void sched_tick(void) {
  struct task *current = current_task_local();

  if (current == NULL)
    return;

  if (current->pending_signal != 0) {
    int sig = current->pending_signal;

    current->pending_signal = 0;
    task_exit(sig);
  }

  {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    wake_timeouts_locked(lapic_timer_ticks());
    spin_unlock_irqrestore(&sched_lock, flags);
  }

  current->ticks++;
  if (current->ticks < current->quantum)
    return;

  current->ticks = 0;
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
  task->is_idle = false;
  task->pid = 0;
  task->uid = 0;
  task->gid = 0;
  task->exit_status = 0;
  task->pending_signal = 0;
  memset(task->signal_handlers, 0, sizeof(task->signal_handlers));
  copy_name(task->cwd, "/", sizeof(task->cwd));
  task->parent = NULL;
  memset(&task->user_context, 0, sizeof(task->user_context));
  copy_name(task->name, name, sizeof(task->name));
  task->wait_next = NULL;
  task->waiting_on = NULL;
  task->wake_tick = 0;
  task->wait_timed_out = false;
  task->wait_interrupted = false;

  if (!task_clear_files(task)) {
    phys_free_pages(stack_phys, TASK_STACK_PAGES);
    kfree(task);
    return NULL;
  }

  {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    task->all_next = all_tasks;
    all_tasks = task;
    spin_unlock_irqrestore(&sched_lock, flags);
  }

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
  {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    task->pid = next_pid++;
    spin_unlock_irqrestore(&sched_lock, flags);
  }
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
  struct task *current = current_task_local();

  if (context == NULL)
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
  {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    child->pid = next_pid++;
    spin_unlock_irqrestore(&sched_lock, flags);
  }
  child->uid = current->uid;
  child->gid = current->gid;
  memcpy(child->signal_handlers, current->signal_handlers,
         sizeof(child->signal_handlers));
  child->pending_signal = 0;
  copy_name(child->cwd, current->cwd, sizeof(child->cwd));
  child->parent = current;
  {
    int fd;

    for (fd = 0; fd < TASK_MAX_FDS; fd++) {
      child->files[fd] = current->files[fd];
      file_ref(child->files[fd]);
    }
  }

  sched_enqueue(child);
  return child;
}

void task_start(void) {
  struct task *task = current_task_local();

  spin_unlock(&sched_lock);
  cpu_enable_interrupts();
  task->entry(task->arg);
  task_exit(0);
}

ATTO_NORETURN static void idle_loop(void *arg) {
  (void)arg;
  for (;;) {
    cpu_enable_interrupts();
    cpu_wait_for_interrupt();
  }
}

static struct task *create_idle_task(const char *name) {
  struct task *task = task_alloc(name, TASK_DEFAULT_QUANTUM);

  if (task == NULL)
    return NULL;

  task->entry = idle_loop;
  task->arg = NULL;
  task->is_idle = true;
  task->pid = 0;
  task->state = TASK_READY;
  /* idle tasks are not enqueued; scheduler uses them as fallback */
  return task;
}

void sched_init_ap(void) {
  struct cpu_local *cpu = cpu_local();
  char name[16];

  if (cpu == NULL || cpu->idle_task != NULL)
    return;

  name[0] = 'i';
  name[1] = 'd';
  name[2] = 'l';
  name[3] = 'e';
  name[4] = (char)('0' + (cpu->cpu_index % 10));
  name[5] = '\0';
  cpu->idle_task = create_idle_task(name);
}

void sched_ap_entry(void *cpu_ptr) {
  struct cpu_local *cpu = cpu_ptr;
  struct task *idle;

  sched_init_ap();
  idle = cpu->idle_task;
  if (idle == NULL)
    cpu_halt_forever();

  idle->state = TASK_RUNNING;
  cpu->current_task = idle;
  cpu_set_kernel_stack(idle->stack_top);
  paging_switch(idle->cr3);

  cpu_enable_interrupts();
  for (;;) {
    schedule();
    cpu_enable_interrupts();
    cpu_wait_for_interrupt();
  }
}

ATTO_NORETURN void task_exit(int status) {
  struct task *current = current_task_local();
  int fd;

  current->exit_status = status;
  if (current == init_task)
    user_note_init_exit();
  for (fd = 0; fd < TASK_MAX_FDS; fd++) {
    if (current->files[fd] != NULL) {
      file_unref(current->files[fd]);
      current->files[fd] = NULL;
    }
  }

  {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    current->state = TASK_ZOMBIE;
    spin_unlock_irqrestore(&sched_lock, flags);
  }
  wait_queue_wake_all(&child_wait_queue);

  schedule();

  for (;;)
    cpu_wait_for_interrupt();
}
