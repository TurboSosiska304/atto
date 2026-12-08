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
#define USER_ADDRESS_LIMIT (1ULL << 47)

enum task_state {
  TASK_READY,
  TASK_RUNNING,
  TASK_BLOCKED,
  TASK_ZOMBIE,
};

struct task_mm {
  uint64_t cr3;
  uint32_t refs;
  struct spinlock lock;
};

struct task_files {
  struct file *files[TASK_MAX_FDS];
  uint32_t refs;
  struct spinlock lock;
};

struct task_signals {
  uint64_t handlers[32];
  uint32_t refs;
  struct spinlock lock;
};

struct task_proc {
  uint32_t tgid;
  uint32_t uid;
  uint32_t gid;
  char cwd[TASK_CWD_SIZE];
  int exit_status;
  bool exit_status_set;
  bool group_exited;
  uint32_t live_threads;
  uint32_t refs;
  struct spinlock lock;
  uint64_t brk_base;
  uint64_t brk;
  uint64_t mmap_next;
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
  bool is_thread;
  uint32_t pid;
  uint32_t tid;
  uint32_t uid;
  uint32_t gid;
  uint64_t fs_base;
  int exit_status;
  int pending_signal;
  uint64_t signal_handlers[32];
  char cwd[TASK_CWD_SIZE];
  struct task *parent;
  struct task *all_next;
  struct file *files[TASK_MAX_FDS];
  struct task_mm *mm;
  struct task_files *shared_files;
  struct task_signals *shared_signals;
  struct task_proc *proc;
  uint32_t *futex_uaddr;
  struct task_mm *futex_mm;
  struct task *futex_next;
  uint32_t *clear_child_tid;
  int join_status;
  bool join_done;
  struct task *joiner;
  struct user_context user_context;
  struct task *wait_next;
  struct wait_queue *waiting_on;
  uint64_t wake_tick;
  bool wait_timed_out;
  bool wait_interrupted;
  uint8_t fpu_state[512] __attribute__((aligned(16)));
};

static struct task boot_task;
static struct task *ready_head;
static struct task *ready_tail;
static struct task *all_tasks;
static struct task *init_task;
static uint32_t next_pid = 1;
static struct spinlock sched_lock = SPINLOCK_INIT("sched");
static struct wait_queue child_wait_queue;
static struct task *futex_waiters;
static uint8_t fpu_default_state[512] __attribute__((aligned(16)));
static bool fpu_default_ready;

static void wake_task_locked(struct task *task);

extern void context_switch(uint64_t *old_rsp, uint64_t new_rsp);
void task_start(void);

static void fpu_init_default_state(void) {
  if (fpu_default_ready)
    return;
  __asm__ volatile("fninit" ::: "memory");
  __asm__ volatile("fxsave (%0)" : : "r"(fpu_default_state) : "memory");
  fpu_default_ready = true;
}

static void fpu_init_task_state(struct task *task) {
  if (task == NULL)
    return;
  if (!fpu_default_ready)
    fpu_init_default_state();
  memcpy(task->fpu_state, fpu_default_state, sizeof(task->fpu_state));
}

static inline void fpu_save(struct task *task) {
  if (task != NULL)
    __asm__ volatile("fxsave (%0)" : : "r"(task->fpu_state) : "memory");
}

static inline void fpu_restore(const struct task *task) {
  if (task != NULL)
    __asm__ volatile("fxrstor (%0)" : : "r"(task->fpu_state) : "memory");
}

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

static void task_mm_ref(struct task_mm *mm) {
  if (mm == NULL)
    return;
  __atomic_fetch_add(&mm->refs, 1, __ATOMIC_ACQ_REL);
}

static void task_mm_put(struct task_mm *mm) {
  uint32_t refs;

  if (mm == NULL)
    return;

  refs = __atomic_fetch_sub(&mm->refs, 1, __ATOMIC_ACQ_REL);
  if (refs == 1) {
    if (mm->cr3 != 0 && mm->cr3 != paging_kernel_cr3())
      paging_destroy_address_space(mm->cr3);
    kfree(mm);
  }
}

static struct task_mm *task_mm_alloc(uint64_t cr3) {
  struct task_mm *mm = kmalloc(sizeof(struct task_mm));

  if (mm == NULL)
    return NULL;

  mm->cr3 = cr3;
  mm->refs = 1;
  mm->lock = (struct spinlock)SPINLOCK_INIT("mm");
  return mm;
}

static void task_files_ref(struct task_files *files) {
  if (files == NULL)
    return;
  __atomic_fetch_add(&files->refs, 1, __ATOMIC_ACQ_REL);
}

static void task_files_put(struct task_files *files) {
  uint32_t refs;
  int index;

  if (files == NULL)
    return;

  refs = __atomic_fetch_sub(&files->refs, 1, __ATOMIC_ACQ_REL);
  if (refs != 1)
    return;

  for (index = 0; index < TASK_MAX_FDS; index++) {
    if (files->files[index] != NULL) {
      file_unref(files->files[index]);
      files->files[index] = NULL;
    }
  }
  kfree(files);
}

static struct task_files *task_files_alloc_console(void) {
  struct task_files *files = kmalloc(sizeof(struct task_files));
  int index;

  if (files == NULL)
    return NULL;

  memset(files, 0, sizeof(*files));
  files->refs = 1;
  files->lock = (struct spinlock)SPINLOCK_INIT("files");

  for (index = 0; index < TASK_MAX_FDS; index++)
    files->files[index] = NULL;

  files->files[0] = file_alloc_console(FILE_READ);
  files->files[1] = file_alloc_console(FILE_WRITE);
  files->files[2] = file_alloc_console(FILE_WRITE);
  if (files->files[0] == NULL || files->files[1] == NULL ||
      files->files[2] == NULL) {
    for (index = 0; index < 3; index++) {
      file_unref(files->files[index]);
      files->files[index] = NULL;
    }
    kfree(files);
    return NULL;
  }

  return files;
}

static struct task_files *task_files_copy(struct task_files *source) {
  struct task_files *files = kmalloc(sizeof(struct task_files));
  int index;

  if (files == NULL)
    return NULL;

  memset(files, 0, sizeof(*files));
  files->refs = 1;
  files->lock = (struct spinlock)SPINLOCK_INIT("files");

  if (source == NULL)
    return files;

  spin_lock(&source->lock);
  for (index = 0; index < TASK_MAX_FDS; index++) {
    files->files[index] = source->files[index];
    file_ref(files->files[index]);
  }
  spin_unlock(&source->lock);
  return files;
}

static void task_signals_ref(struct task_signals *signals) {
  if (signals == NULL)
    return;
  __atomic_fetch_add(&signals->refs, 1, __ATOMIC_ACQ_REL);
}

static void task_signals_put(struct task_signals *signals) {
  uint32_t refs;

  if (signals == NULL)
    return;

  refs = __atomic_fetch_sub(&signals->refs, 1, __ATOMIC_ACQ_REL);
  if (refs == 1)
    kfree(signals);
}

static struct task_signals *task_signals_alloc(void) {
  struct task_signals *signals = kmalloc(sizeof(struct task_signals));

  if (signals == NULL)
    return NULL;

  memset(signals, 0, sizeof(*signals));
  signals->refs = 1;
  signals->lock = (struct spinlock)SPINLOCK_INIT("signals");
  return signals;
}

static struct task_signals *task_signals_copy(struct task_signals *source) {
  struct task_signals *signals = task_signals_alloc();

  if (signals == NULL || source == NULL)
    return signals;

  spin_lock(&source->lock);
  memcpy(signals->handlers, source->handlers, sizeof(signals->handlers));
  spin_unlock(&source->lock);
  return signals;
}

static void task_proc_ref(struct task_proc *proc) {
  if (proc == NULL)
    return;
  __atomic_fetch_add(&proc->refs, 1, __ATOMIC_ACQ_REL);
}

static void task_proc_put(struct task_proc *proc) {
  uint32_t refs;

  if (proc == NULL)
    return;

  refs = __atomic_fetch_sub(&proc->refs, 1, __ATOMIC_ACQ_REL);
  if (refs == 1)
    kfree(proc);
}

static struct task_proc *task_proc_alloc(uint32_t tgid) {
  struct task_proc *proc = kmalloc(sizeof(struct task_proc));

  if (proc == NULL)
    return NULL;

  memset(proc, 0, sizeof(*proc));
  proc->tgid = tgid;
  proc->uid = 0;
  proc->gid = 0;
  copy_name(proc->cwd, "/", sizeof(proc->cwd));
  proc->live_threads = 1;
  proc->refs = 1;
  proc->lock = (struct spinlock)SPINLOCK_INIT("proc");
  proc->brk_base = 0x0000000040000000ULL;
  proc->brk = proc->brk_base;
  proc->mmap_next = 0x0000001000000000ULL;
  return proc;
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
  memset(&boot_task, 0, sizeof(boot_task));
  copy_name(boot_task.name, "boot", sizeof(boot_task.name));
  boot_task.state = TASK_RUNNING;
  boot_task.quantum = TASK_DEFAULT_QUANTUM;
  boot_task.cr3 = paging_kernel_cr3();
  boot_task.pid = 0;
  boot_task.tid = 0;
  copy_name(boot_task.cwd, "/", sizeof(boot_task.cwd));
  boot_task.parent = NULL;
  boot_task.all_next = NULL;
  boot_task.wait_next = NULL;
  boot_task.waiting_on = NULL;
  boot_task.wake_tick = 0;
  boot_task.wait_timed_out = false;
  boot_task.wait_interrupted = false;
  boot_task.shared_files = task_files_alloc_console();
  boot_task.shared_signals = task_signals_alloc();
  fpu_init_default_state();
  fpu_init_task_state(&boot_task);
  boot_task.proc = task_proc_alloc(0);
  boot_task.mm = task_mm_alloc(boot_task.cr3);

  ready_head = NULL;
  ready_tail = NULL;
  all_tasks = NULL;
  init_task = NULL;
  next_pid = 1;
  wait_queue_init(&child_wait_queue, "child");
  futex_waiters = NULL;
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
  if (current->mm != NULL)
    current->mm->cr3 = cr3;
}

uint64_t task_current_cr3(void) {
  struct task *current = current_task_local();

  if (current->mm != NULL && current->mm->cr3 != 0)
    return current->mm->cr3;
  return current->cr3;
}

uint32_t task_current_pid(void) {
  struct task *current = current_task_local();

  if (current->proc != NULL)
    return current->proc->tgid;
  return current->pid;
}

uint32_t task_current_tid(void) {
  return current_task_local()->tid;
}

uint32_t task_current_ppid(void) {
  struct task *current = current_task_local();

  if (current->parent != NULL && current->parent->proc != NULL)
    return current->parent->proc->tgid;
  if (current->parent != NULL)
    return current->parent->pid;
  return 0;
}

int task_current_set_tid_address(uint32_t *tidptr) {
  current_task_local()->clear_child_tid = tidptr;
  return (int)task_current_tid();
}

uint64_t task_current_brk(void) {
  struct task *current = current_task_local();

  if (current->proc == NULL)
    return 0;
  return current->proc->brk;
}

uint64_t task_set_current_brk(uint64_t brk) {
  struct task *current = current_task_local();

  if (current->proc == NULL)
    return 0;
  current->proc->brk = brk;
  return current->proc->brk;
}

uint64_t task_current_mmap_next(void) {
  struct task *current = current_task_local();

  if (current->proc == NULL)
    return 0;
  return current->proc->mmap_next;
}

void task_set_current_mmap_next(uint64_t next) {
  struct task *current = current_task_local();

  if (current->proc != NULL)
    current->proc->mmap_next = next;
}

uint32_t task_current_uid(void) {
  struct task *current = current_task_local();

  if (current->proc != NULL)
    return current->proc->uid;
  return current->uid;
}

uint32_t task_current_gid(void) {
  struct task *current = current_task_local();

  if (current->proc != NULL)
    return current->proc->gid;
  return current->gid;
}

uint32_t task_pid(const struct task *task) {
  if (task == NULL)
    return 0;
  if (task->proc != NULL)
    return task->proc->tgid;
  return task->pid;
}

uint32_t task_tid(const struct task *task) {
  if (task == NULL)
    return 0;
  return task->tid;
}

const char *task_current_cwd(void) {
  struct task *current = current_task_local();

  if (current->proc != NULL)
    return current->proc->cwd;
  return current->cwd;
}

void task_set_cwd(const char *path) {
  struct task *current = current_task_local();

  if (current->proc != NULL) {
    spin_lock(&current->proc->lock);
    copy_name(current->proc->cwd, path, sizeof(current->proc->cwd));
    spin_unlock(&current->proc->lock);
  } else {
    copy_name(current->cwd, path, sizeof(current->cwd));
  }
}

void task_set_init(struct task *task) {
  init_task = task;
}

bool task_current_is_init(void) {
  struct task *current = current_task_local();

  if (init_task == NULL)
    return false;
  if (current == init_task)
    return true;
  return current->proc != NULL && init_task->proc != NULL &&
         current->proc->tgid == init_task->proc->tgid;
}

int task_current_setuid(uint32_t uid) {
  struct task *current = current_task_local();
  struct task_proc *proc = current->proc;

  if (proc == NULL) {
    if (current->uid != 0)
      return -EPERM;
    current->uid = uid;
    current->gid = uid;
    return 0;
  }

  spin_lock(&proc->lock);
  if (proc->uid != 0) {
    spin_unlock(&proc->lock);
    return -EPERM;
  }
  proc->uid = uid;
  proc->gid = uid;
  spin_unlock(&proc->lock);
  return 0;
}

uint64_t task_current_fs_base(void) {
  return current_task_local()->fs_base;
}

void task_set_fs_base(uint64_t base) {
  struct task *current = current_task_local();

  current->fs_base = base;
  {
    uint32_t low = (uint32_t)base;
    uint32_t high = (uint32_t)(base >> 32);

    __asm__ volatile("wrmsr"
                     :
                     : "c"(0xc0000100U), "a"(low), "d"(high)
                     : "memory");
  }
}

struct file *task_get_file(int fd) {
  struct task *current = current_task_local();
  struct task_files *files = current->shared_files;
  struct file *file;

  if (fd < 0 || fd >= TASK_MAX_FDS)
    return NULL;

  if (files != NULL) {
    spin_lock(&files->lock);
    file = files->files[fd];
    spin_unlock(&files->lock);
    return file;
  }

  return current->files[fd];
}

int task_alloc_file(struct file *file) {
  struct task *current = current_task_local();
  struct task_files *files = current->shared_files;
  int fd;

  if (file == NULL)
    return -EINVAL;

  if (files != NULL) {
    spin_lock(&files->lock);
    for (fd = 3; fd < TASK_MAX_FDS; fd++) {
      if (files->files[fd] != NULL)
        continue;
      files->files[fd] = file;
      spin_unlock(&files->lock);
      return fd;
    }
    spin_unlock(&files->lock);
    return -EMFILE;
  }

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
  struct task_files *files = current->shared_files;
  struct file *file;

  if (fd < 0 || fd >= TASK_MAX_FDS)
    return -EBADF;

  if (files != NULL) {
    spin_lock(&files->lock);
    file = files->files[fd];
    if (file == NULL) {
      spin_unlock(&files->lock);
      return -EBADF;
    }
    files->files[fd] = NULL;
    spin_unlock(&files->lock);
    file_unref(file);
    return 0;
  }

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
  struct task_files *files = current->shared_files;
  struct file *file = task_get_file(oldfd);
  struct file *old;

  if (file == NULL || newfd < 0 || newfd >= TASK_MAX_FDS)
    return -EBADF;
  if (oldfd == newfd)
    return newfd;

  if (files != NULL) {
    spin_lock(&files->lock);
    old = files->files[newfd];
    file_ref(file);
    files->files[newfd] = file;
    spin_unlock(&files->lock);
    file_unref(old);
    return newfd;
  }

  if (current->files[newfd] != NULL)
    file_unref(current->files[newfd]);

  file_ref(file);
  current->files[newfd] = file;
  return newfd;
}

int task_dup_min(int oldfd, int minfd) {
  struct task *current = current_task_local();
  struct task_files *files = current->shared_files;
  struct file *file = task_get_file(oldfd);
  int fd;

  if (file == NULL || minfd < 0 || minfd >= TASK_MAX_FDS)
    return -EBADF;

  if (files != NULL) {
    spin_lock(&files->lock);
    for (fd = minfd; fd < TASK_MAX_FDS; fd++) {
      if (files->files[fd] != NULL)
        continue;
      file_ref(file);
      files->files[fd] = file;
      spin_unlock(&files->lock);
      return fd;
    }
    spin_unlock(&files->lock);
    return -EMFILE;
  }

  for (fd = minfd; fd < TASK_MAX_FDS; fd++) {
    if (current->files[fd] != NULL)
      continue;
    file_ref(file);
    current->files[fd] = file;
    return fd;
  }

  return -EMFILE;
}

static uint64_t task_signal_handler(const struct task *task, int sig) {
  if (task == NULL || sig <= 0 || sig >= 32)
    return SIG_DFL;
  if (task->shared_signals != NULL)
    return task->shared_signals->handlers[sig];
  return task->signal_handlers[sig];
}

int task_send_signal(int pid, int sig) {
  uint64_t flags = spin_lock_irqsave(&sched_lock);
  struct task *task = all_tasks;
  struct task *match = NULL;

  if (sig <= 0 || sig >= 32) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -EINVAL;
  }

  while (task != NULL) {
    uint32_t tgid = task->proc != NULL ? task->proc->tgid : task->pid;

    if ((tgid == (uint32_t)pid || task->tid == (uint32_t)pid) &&
        task->state != TASK_ZOMBIE) {
      match = task;
      if (!task->is_thread)
        break;
    }
    task = task->all_next;
  }
  if (match == NULL) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -ESRCH;
  }

  if (sig != SIGKILL && task_signal_handler(match, sig) == SIG_IGN) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return 0;
  }
  if (sig != SIGKILL && task_signal_handler(match, sig) != SIG_DFL) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -ENOSYS;
  }

  if (match == current_task_local()) {
    spin_unlock_irqrestore(&sched_lock, flags);
    task_exit(sig);
  }

  match->pending_signal = sig;
  if (match->state == TASK_BLOCKED) {
    match->wait_interrupted = true;
    wake_task_locked(match);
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

  if (current->shared_signals != NULL) {
    spin_lock(&current->shared_signals->lock);
    previous = current->shared_signals->handlers[sig];
    current->shared_signals->handlers[sig] = handler;
    spin_unlock(&current->shared_signals->lock);
  } else {
    previous = current->signal_handlers[sig];
    current->signal_handlers[sig] = handler;
  }
  return (int64_t)previous;
}

static void task_detach_locked(struct task *task) {
  struct task **link = &all_tasks;

  while (*link != NULL && *link != task)
    link = &(*link)->all_next;
  if (*link == task)
    *link = task->all_next;
}

static void task_release_resources(struct task *task) {
  if (task == NULL)
    return;

  task_files_put(task->shared_files);
  task->shared_files = NULL;
  task_signals_put(task->shared_signals);
  task->shared_signals = NULL;
  task_mm_put(task->mm);
  task->mm = NULL;
  task_proc_put(task->proc);
  task->proc = NULL;
}

static void task_reap(struct task *task) {
  if (task == NULL)
    return;

  task_detach_locked(task);
  task_release_resources(task);

  if (task->stack_phys != 0)
    phys_free_pages(task->stack_phys, TASK_STACK_PAGES);

  kfree(task);
}

int task_wait4(int pid, int *status, int options) {
  for (;;) {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    struct task *child = all_tasks;
    bool has_child = false;

    while (child != NULL) {
      struct task *next = child->all_next;

      if (child->parent == current_task_local() && !child->is_thread) {
        int child_pid =
            (int)(child->proc != NULL ? child->proc->tgid : child->pid);

        if (pid == -1 || pid == 0 || pid == child_pid) {
          has_child = true;
          if (child->state == TASK_ZOMBIE) {
            if (status != NULL)
              *status = child->exit_status;
            task_reap(child);
            spin_unlock_irqrestore(&sched_lock, flags);
            return child_pid;
          }
        }
      }

      child = next;
    }
    spin_unlock_irqrestore(&sched_lock, flags);

    if (!has_child)
      return -ECHILD;
    if ((options & 1) != 0) /* WNOHANG */
      return 0;

    (void)wait_queue_wait(&child_wait_queue, true, 0);
  }
}

int task_wait_for_child(int *status) {
  return task_wait4(-1, status, 0);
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
  if (next->mm != NULL && next->mm->cr3 != 0)
    paging_switch(next->mm->cr3);
  else if (next->cr3 != 0)
    paging_switch(next->cr3);
  {
    uint32_t low = (uint32_t)next->fs_base;
    uint32_t high = (uint32_t)(next->fs_base >> 32);

    __asm__ volatile("wrmsr"
                     :
                     : "c"(0xc0000100U), "a"(low), "d"(high)
                     : "memory");
  }
  fpu_save(previous);
  fpu_restore(next);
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

  if (current->proc != NULL && current->proc->group_exited &&
      current->is_thread) {
    task_exit_thread(current->proc->exit_status);
  }

  current->ticks++;
  if (current->ticks < current->quantum)
    return;

  current->ticks = 0;
  schedule();
}

static struct task *task_alloc_common(const char *name, unsigned int quantum) {
  struct task *task = kmalloc(sizeof(struct task));
  uint64_t stack_phys;
  uint64_t *stack;
  uint64_t *stack_pointer;

  if (task == NULL)
    return NULL;

  memset(task, 0, sizeof(*task));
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
  task->state = TASK_READY;
  task->quantum = quantum != 0 ? quantum : TASK_DEFAULT_QUANTUM;
  task->stack_top =
      (uint64_t)(uintptr_t)stack + TASK_STACK_PAGES * ATTO_PAGE_SIZE;
  task->stack_phys = stack_phys;
  task->cr3 = paging_kernel_cr3();
  copy_name(task->name, name, sizeof(task->name));
  task->wait_next = NULL;
  task->waiting_on = NULL;
  task->wake_tick = 0;
  task->wait_timed_out = false;
  task->wait_interrupted = false;
  fpu_init_task_state(task);
  return task;
}

static void task_register(struct task *task) {
  uint64_t flags = spin_lock_irqsave(&sched_lock);

  task->all_next = all_tasks;
  all_tasks = task;
  spin_unlock_irqrestore(&sched_lock, flags);
}

static struct task *task_alloc(const char *name, unsigned int quantum) {
  struct task *task = task_alloc_common(name, quantum);

  if (task == NULL)
    return NULL;

  task->shared_files = task_files_alloc_console();
  if (task->shared_files == NULL) {
    phys_free_pages(task->stack_phys, TASK_STACK_PAGES);
    kfree(task);
    return NULL;
  }
  task->shared_signals = task_signals_alloc();
  task->proc = task_proc_alloc(0);
  task->mm = task_mm_alloc(task->cr3);
  if (task->shared_signals == NULL || task->proc == NULL || task->mm == NULL) {
    task_release_resources(task);
    phys_free_pages(task->stack_phys, TASK_STACK_PAGES);
    kfree(task);
    return NULL;
  }

  task_register(task);
  return task;
}

ATTO_NORETURN static void user_task_start(void *arg) {
  struct task *task = arg;

  cpu_set_kernel_stack(task->stack_top);
  enter_user_context(&task->user_context, task->fs_base);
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
  if (task->mm != NULL)
    task->mm->cr3 = cr3;
  {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    task->pid = next_pid++;
    spin_unlock_irqrestore(&sched_lock, flags);
  }
  task->tid = task->pid;
  task->proc->tgid = task->pid;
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

  child = task_alloc_common("child", TASK_DEFAULT_QUANTUM);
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
  child->mm = task_mm_alloc(cr3);
  child->shared_files = task_files_copy(current->shared_files);
  child->shared_signals = task_signals_copy(current->shared_signals);
  child->proc = task_proc_alloc(0);
  if (child->mm == NULL || child->shared_files == NULL ||
      child->shared_signals == NULL || child->proc == NULL) {
    task_release_resources(child);
    phys_free_pages(child->stack_phys, TASK_STACK_PAGES);
    kfree(child);
    return NULL;
  }

  {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    child->pid = next_pid++;
    spin_unlock_irqrestore(&sched_lock, flags);
  }
  child->tid = child->pid;
  child->proc->tgid = child->pid;
  child->proc->uid = current->proc != NULL ? current->proc->uid : current->uid;
  child->proc->gid = current->proc != NULL ? current->proc->gid : current->gid;
  copy_name(child->proc->cwd,
            current->proc != NULL ? current->proc->cwd : current->cwd,
            sizeof(child->proc->cwd));
  child->parent = current;
  child->fs_base = current->fs_base;
  fpu_save(current);
  memcpy(child->fpu_state, current->fpu_state, sizeof(child->fpu_state));
  task_register(child);

  sched_enqueue(child);
  return child;
}

struct task *task_clone_current(uint64_t flags, uint64_t user_stack,
                                uint64_t ptid, uint64_t ctid, uint64_t tls,
                                const struct user_context *context) {
  struct task *thread;
  struct task *current = current_task_local();
  uint64_t clone_flags = flags & 0xffULL;

  if (current->mm == NULL || current->proc == NULL || !current->is_user)
    return NULL;

  /*
   * Support the Linux thread clone shape used by pthreads/musl. Unknown
   * flag combinations fall back to -EINVAL in the syscall layer.
   */
  if ((flags & 0x00010000ULL) == 0) /* CLONE_THREAD */
    return NULL;

  (void)clone_flags;

  thread = task_alloc_common("thread", TASK_DEFAULT_QUANTUM);
  if (thread == NULL)
    return NULL;

  thread->entry = user_task_start;
  thread->arg = thread;
  thread->is_user = true;
  thread->is_thread = true;
  thread->cr3 = current->mm->cr3;
  thread->user_entry = context->rip;
  thread->user_stack = user_stack != 0 ? user_stack : context->rsp;
  thread->user_context = *context;
  thread->user_context.rax = 0;
  if (user_stack != 0)
    thread->user_context.rsp = user_stack;
  thread->fs_base =
      (flags & 0x00080000ULL) != 0 ? tls : current->fs_base; /* CLONE_SETTLS */
  thread->clear_child_tid = (flags & 0x00200000ULL) != 0
                                ? (uint32_t *)(uintptr_t)ctid
                                : NULL; /* CLONE_CHILD_CLEARTID */
  fpu_save(current);
  memcpy(thread->fpu_state, current->fpu_state, sizeof(thread->fpu_state));

  thread->mm = current->mm;
  task_mm_ref(thread->mm);
  thread->shared_files = current->shared_files;
  task_files_ref(thread->shared_files);
  thread->shared_signals = current->shared_signals;
  task_signals_ref(thread->shared_signals);
  thread->proc = current->proc;
  task_proc_ref(thread->proc);

  {
    uint64_t irq = spin_lock_irqsave(&sched_lock);
    thread->pid = next_pid++;
    spin_unlock_irqrestore(&sched_lock, irq);
  }
  thread->tid = thread->pid;

  if ((flags & 0x01000000ULL) != 0 && ctid != 0 &&
      ctid < USER_ADDRESS_LIMIT) { /* CLONE_CHILD_SETTID */
    cpu_stac();
    *(uint32_t *)(uintptr_t)ctid = thread->tid;
    cpu_clac();
  }
  if ((flags & 0x00100000ULL) != 0 && ptid != 0 &&
      ptid < USER_ADDRESS_LIMIT) { /* CLONE_PARENT_SETTID */
    cpu_stac();
    *(uint32_t *)(uintptr_t)ptid = thread->tid;
    cpu_clac();
  }

  spin_lock(&thread->proc->lock);
  thread->proc->live_threads++;
  spin_unlock(&thread->proc->lock);

  task_register(thread);
  sched_enqueue(thread);
  return thread;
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
  struct task *task = task_alloc_common(name, TASK_DEFAULT_QUANTUM);

  if (task == NULL)
    return NULL;

  task->entry = idle_loop;
  task->arg = NULL;
  task->is_idle = true;
  task->pid = 0;
  task->tid = 0;
  task->state = TASK_READY;
  task->mm = task_mm_alloc(task->cr3);
  task->proc = task_proc_alloc(0);
  task->shared_files = task_files_alloc_console();
  task->shared_signals = task_signals_alloc();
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
  if (idle->mm != NULL)
    paging_switch(idle->mm->cr3);

  cpu_enable_interrupts();
  for (;;) {
    schedule();
    cpu_enable_interrupts();
    cpu_wait_for_interrupt();
  }
}

static void wake_futex_locked(struct task_mm *mm, uint32_t *uaddr,
                              uint32_t count, uint32_t *woken) {
  struct task **link = &futex_waiters;
  uint32_t woke = 0;

  while (*link != NULL && woke < count) {
    struct task *task = *link;

    if (task->futex_uaddr == uaddr && task->futex_mm == mm) {
      *link = task->futex_next;
      task->futex_next = NULL;
      task->futex_uaddr = NULL;
      task->futex_mm = NULL;
      task->state = TASK_READY;
      enqueue_locked(task);
      woke++;
      continue;
    }
    link = &task->futex_next;
  }

  if (woken != NULL)
    *woken = woke;
}

int64_t task_futex_wait(uint32_t *uaddr, uint32_t expected) {
  struct task *current = current_task_local();
  uint32_t value;
  uint64_t flags;

  if (uaddr == NULL || ((uintptr_t)uaddr & 3U) != 0)
    return -EINVAL;
  if ((uintptr_t)uaddr >= USER_ADDRESS_LIMIT)
    return -EFAULT;
  if (current->mm == NULL)
    return -EINVAL;

  cpu_stac();
  value = *uaddr;
  cpu_clac();
  if (value != expected)
    return -EAGAIN;

  flags = spin_lock_irqsave(&sched_lock);
  cpu_stac();
  value = *uaddr;
  cpu_clac();
  if (value != expected) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -EAGAIN;
  }

  current->futex_uaddr = uaddr;
  current->futex_mm = current->mm;
  current->futex_next = futex_waiters;
  futex_waiters = current;
  current->state = TASK_BLOCKED;
  spin_unlock_irqrestore(&sched_lock, flags);

  schedule();

  flags = spin_lock_irqsave(&sched_lock);
  if (current->futex_uaddr != NULL) {
    struct task **link = &futex_waiters;

    while (*link != NULL) {
      if (*link == current) {
        *link = current->futex_next;
        break;
      }
      link = &(*link)->futex_next;
    }
    current->futex_uaddr = NULL;
    current->futex_mm = NULL;
    current->futex_next = NULL;
  }
  spin_unlock_irqrestore(&sched_lock, flags);
  return 0;
}

int64_t task_futex_wake(uint32_t *uaddr, uint32_t count) {
  struct task *current = current_task_local();
  uint64_t flags;
  uint32_t woke = 0;

  if (uaddr == NULL || ((uintptr_t)uaddr & 3U) != 0)
    return -EINVAL;
  if ((uintptr_t)uaddr >= USER_ADDRESS_LIMIT)
    return -EFAULT;
  if (current->mm == NULL)
    return -EINVAL;

  flags = spin_lock_irqsave(&sched_lock);
  wake_futex_locked(current->mm, uaddr, count, &woke);
  spin_unlock_irqrestore(&sched_lock, flags);
  return (int64_t)woke;
}

static void task_close_all_files(struct task *task) {
  struct task_files *files = task->shared_files;
  int fd;

  if (files == NULL)
    return;

  spin_lock(&files->lock);
  for (fd = 0; fd < TASK_MAX_FDS; fd++) {
    if (files->files[fd] != NULL) {
      file_unref(files->files[fd]);
      files->files[fd] = NULL;
    }
  }
  spin_unlock(&files->lock);
}

ATTO_NORETURN void task_exit_thread(int status) {
  struct task *current = current_task_local();
  uint64_t flags;
  uint32_t remaining;

  if (!current->is_thread) {
    task_exit(status);
  }

  if (current->clear_child_tid != NULL &&
      (uintptr_t)current->clear_child_tid < USER_ADDRESS_LIMIT) {
    uint32_t zero = 0;
    uint32_t woke = 0;

    cpu_stac();
    *current->clear_child_tid = 0;
    cpu_clac();

    flags = spin_lock_irqsave(&sched_lock);
    wake_futex_locked(current->mm, current->clear_child_tid, 1, &woke);
    spin_unlock_irqrestore(&sched_lock, flags);
    (void)zero;
    (void)woke;
  }

  flags = spin_lock_irqsave(&sched_lock);
  if (current->proc != NULL) {
    spin_lock(&current->proc->lock);
    if (current->proc->live_threads > 0)
      current->proc->live_threads--;
    remaining = current->proc->live_threads;
    if (remaining == 0 && !current->proc->exit_status_set) {
      current->proc->exit_status = status;
      current->proc->exit_status_set = true;
    }
    spin_unlock(&current->proc->lock);
  } else {
    remaining = 0;
  }

  current->exit_status = status;
  current->state = TASK_ZOMBIE;
  spin_unlock_irqrestore(&sched_lock, flags);

  if (remaining == 0) {
    /* Last thread in group: process resources cleaned up by owner path. */
    task_close_all_files(current);
  }
  wait_queue_wake_all(&child_wait_queue);

  schedule();

  for (;;)
    cpu_wait_for_interrupt();
}

ATTO_NORETURN void task_exit_group(int status) {
  task_exit(status);
}

ATTO_NORETURN void task_exit(int status) {
  struct task *current = current_task_local();
  uint64_t flags;
  bool last = true;

  if (current->proc != NULL) {
    spin_lock(&current->proc->lock);
    if (!current->proc->exit_status_set) {
      current->proc->exit_status = status;
      current->proc->exit_status_set = true;
    } else {
      status = current->proc->exit_status;
    }
    current->proc->group_exited = true;
    if (current->proc->live_threads > 0)
      current->proc->live_threads--;
    last = current->proc->live_threads == 0;
    spin_unlock(&current->proc->lock);
  }

  current->exit_status = status;
  if (current == init_task && last)
    user_note_init_exit();

  if (last)
    task_close_all_files(current);

  flags = spin_lock_irqsave(&sched_lock);
  if (last) {
    struct task *t = all_tasks;

    current->state = TASK_ZOMBIE;
    /* If a leader exited earlier, make it waitable now. */
    while (t != NULL) {
      if (t != current && t->proc == current->proc && !t->is_thread &&
          t->state == TASK_BLOCKED) {
        t->state = TASK_ZOMBIE;
        t->exit_status = current->exit_status;
      }
      t = t->all_next;
    }
  } else {
    if (current->is_thread)
      current->state = TASK_ZOMBIE;
    else
      current->state = TASK_BLOCKED; /* leader exited, threads still live */
  }
  spin_unlock_irqrestore(&sched_lock, flags);
  wait_queue_wake_all(&child_wait_queue);

  schedule();

  for (;;)
    cpu_wait_for_interrupt();
}
