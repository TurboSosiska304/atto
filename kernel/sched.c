/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/capability.h>
#include <atto/cgroup.h>
#include <atto/compiler.h>
#include <atto/cpu.h>
#include <atto/errno.h>
#include <atto/file.h>
#include <atto/lapic.h>
#include <atto/namespace.h>
#include <atto/paging.h>
#include <atto/panic.h>
#include <atto/phys.h>
#include <atto/printk.h>
#include <atto/procfs.h>
#include <atto/rlimit.h>
#include <atto/sched.h>
#include <atto/signal.h>
#include <atto/slab.h>
#include <atto/smp.h>
#include <atto/spinlock.h>
#include <atto/string.h>
#include <atto/syscall_abi.h>
#include <atto/trace.h>
#include <atto/user.h>
#include <atto/user_arch.h>
#include <atto/vma.h>
#include <atto/wait.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TASK_NAME_SIZE 16
#define TASK_STACK_PAGES 8
#define TASK_DEFAULT_QUANTUM 5
#define TASK_CWD_SIZE 128
#define USER_ADDRESS_LIMIT (1ULL << 47)

#define KSTACK_GUARD_PAGES 1
#define KSTACK_SLOT_PAGES (KSTACK_GUARD_PAGES + TASK_STACK_PAGES)
/*
 * Kernel stack VA window inside PML4 511 / PDPT 509. This PDPT slot is within
 * the shared kernel-half PML4 entry, so PTEs added here are visible in every
 * address space that copies the kernel PML4 entries.
 */
#define KSTACK_VA_BASE 0xFFFFFFFF40000000ULL
#define KSTACK_MAX_SLOTS 256

enum task_state {
  TASK_READY,
  TASK_RUNNING,
  TASK_BLOCKED,
  TASK_STOPPED,
  TASK_ZOMBIE,
};

struct task_files {
  struct file *files[TASK_MAX_FDS];
  uint32_t refs;
  struct spinlock lock;
};

struct task_sigaction {
  uint64_t handler;
  uint64_t flags;
  uint64_t restorer;
  uint64_t mask;
};

struct task_signals {
  struct task_sigaction actions[ATTO_NSIG];
  uint32_t refs;
  struct spinlock lock;
};

struct task_proc {
  uint32_t tgid;
  uint32_t pgid;
  uint32_t sid;
  uint32_t uid;
  uint32_t gid;
  uint64_t cap_effective;
  uint64_t cap_permitted;
  uint64_t cap_inheritable;
  struct atto_rlimit rlimits[ATTO_RLIMIT_COUNT];
  uint64_t cpu_ticks;
  char cwd[TASK_CWD_SIZE];
  int exit_status;
  bool exit_status_set;
  bool group_exited;
  bool stopped;
  bool stop_report_pending;
  bool continue_report_pending;
  int stop_signal;
  uint32_t live_threads;
  uint32_t refs;
  struct spinlock lock;
  uint64_t brk_base;
  uint64_t brk;
  uint64_t mmap_next;
  struct pid_ns *pid_ns;
  struct mnt_ns *mnt_ns;
  struct uts_ns *uts_ns;
  struct ipc_ns *ipc_ns;
  uint32_t vpid;
  struct cgroup *cgroup;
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
  uint64_t stack_virt;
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
  uint64_t sig_blocked;
  uint64_t sig_pending_mask;
  uint64_t sig_saved_blocked;
  int32_t sig_pending_code;
  uint32_t sig_pending_pid;
  uint32_t sig_pending_uid;
  int sig_inflight;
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
  int on_cpu;
  int run_cpu;
  bool detached;
  bool needs_free;
  uint8_t fpu_state[512] __attribute__((aligned(16)));
};

static struct task boot_task;
static struct task *all_tasks;
static struct task *init_task;
static uint32_t next_pid = 1;
static struct spinlock sched_lock = SPINLOCK_INIT("sched");
static struct wait_queue child_wait_queue;
static struct task *futex_waiters;
static uint8_t fpu_default_state[512] __attribute__((aligned(16)));
static bool fpu_default_ready;
static struct spinlock tty_lock = SPINLOCK_INIT("tty");
static uint32_t tty_sid;
static uint32_t tty_fg_pgid;

static struct spinlock reap_lock = SPINLOCK_INIT("reap");

struct run_queue {
  struct spinlock lock;
  struct task *head;
  struct task *tail;
  uint32_t depth;
  uint64_t switches;
  uint64_t wakeups;
  uint64_t migrations;
};

static struct run_queue run_queues[MAX_CPUS];
static uint32_t sched_rr_cpu;

static void wake_task_locked(struct task *task);
static void schedule_locked(uint64_t flags, struct run_queue *rq);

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

static uint64_t kstack_bitmap[KSTACK_MAX_SLOTS / 64];
static struct spinlock kstack_lock = SPINLOCK_INIT("kstack");

static int kstack_slot_alloc(void) {
  uint64_t flags = spin_lock_irqsave(&kstack_lock);

  for (size_t word = 0; word < KSTACK_MAX_SLOTS / 64; word++) {
    if (kstack_bitmap[word] == UINT64_MAX)
      continue;
    for (unsigned int bit = 0; bit < 64; bit++) {
      uint64_t mask = 1ULL << bit;
      int slot = (int)(word * 64 + bit);

      if (slot >= KSTACK_MAX_SLOTS)
        break;
      if ((kstack_bitmap[word] & mask) != 0)
        continue;
      kstack_bitmap[word] |= mask;
      spin_unlock_irqrestore(&kstack_lock, flags);
      return slot;
    }
  }

  spin_unlock_irqrestore(&kstack_lock, flags);
  return -1;
}

static void kstack_slot_free(int slot) {
  uint64_t flags;

  if (slot < 0 || slot >= KSTACK_MAX_SLOTS)
    return;

  flags = spin_lock_irqsave(&kstack_lock);
  kstack_bitmap[slot / 64] &= ~(1ULL << (slot % 64));
  spin_unlock_irqrestore(&kstack_lock, flags);
}

static uint64_t kstack_slot_base(int slot) {
  return KSTACK_VA_BASE + (uint64_t)slot * KSTACK_SLOT_PAGES * ATTO_PAGE_SIZE;
}

static int kstack_slot_from_virt(uint64_t stack_virt) {
  uint64_t offset;

  if (stack_virt < KSTACK_VA_BASE)
    return -1;
  offset = (stack_virt - KSTACK_VA_BASE) / (KSTACK_SLOT_PAGES * ATTO_PAGE_SIZE);
  if (offset >= KSTACK_MAX_SLOTS)
    return -1;
  return (int)offset;
}

static bool kstack_map(struct task *task, uint64_t stack_phys) {
  int slot = kstack_slot_alloc();
  uint64_t base;
  uint64_t cr3 = paging_kernel_cr3();

  if (slot < 0)
    return false;

  base = kstack_slot_base(slot);
  /* Guard page at base is intentionally left unmapped. */
  for (uint64_t i = 0; i < TASK_STACK_PAGES; i++) {
    uint64_t virt = base + (KSTACK_GUARD_PAGES + i) * ATTO_PAGE_SIZE;
    uint64_t phys = stack_phys + i * ATTO_PAGE_SIZE;

    if (!paging_map_page_in(cr3, virt, phys,
                            PAGING_WRITABLE | PAGING_GLOBAL |
                                PAGING_NO_EXECUTE)) {
      for (uint64_t j = 0; j < i; j++)
        (void)paging_unmap_page_in(
            cr3, base + (KSTACK_GUARD_PAGES + j) * ATTO_PAGE_SIZE, NULL);
      kstack_slot_free(slot);
      return false;
    }
  }

  task->stack_phys = stack_phys;
  task->stack_virt = base;
  task->stack_top = base + KSTACK_SLOT_PAGES * ATTO_PAGE_SIZE;
  return true;
}

static void kstack_unmap(struct task *task) {
  uint64_t cr3 = paging_kernel_cr3();
  int slot;

  if (task == NULL || task->stack_virt == 0)
    return;

  slot = kstack_slot_from_virt(task->stack_virt);
  for (uint64_t i = 0; i < TASK_STACK_PAGES; i++) {
    (void)paging_unmap_page_in(
        cr3, task->stack_virt + (KSTACK_GUARD_PAGES + i) * ATTO_PAGE_SIZE,
        NULL);
  }
  kstack_slot_free(slot);
  task->stack_virt = 0;
}

static void task_free_kernel_stack(struct task *task) {
  if (task == NULL || task->stack_phys == 0)
    return;
  if (task->stack_virt != 0)
    kstack_unmap(task);
  phys_free_pages(task->stack_phys, TASK_STACK_PAGES);
  task->stack_phys = 0;
  task->stack_top = 0;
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
    vma_mm_destroy(mm);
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
  mm->vmas = NULL;
  vma_mm_init(mm);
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
  memcpy(signals->actions, source->actions, sizeof(signals->actions));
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
  if (refs == 1) {
    cgroup_put(proc->cgroup);
    pid_ns_put(proc->pid_ns);
    mnt_ns_put(proc->mnt_ns);
    uts_ns_put(proc->uts_ns);
    ipc_ns_put(proc->ipc_ns);
    kfree(proc);
  }
}

static struct task_proc *task_proc_alloc(uint32_t tgid) {
  struct task_proc *proc = kmalloc(sizeof(struct task_proc));

  if (proc == NULL)
    return NULL;

  memset(proc, 0, sizeof(*proc));
  proc->tgid = tgid;
  proc->pgid = tgid;
  proc->sid = tgid;
  proc->uid = 0;
  proc->gid = 0;
  proc->cap_effective = ATTO_CAP_ALL;
  proc->cap_permitted = ATTO_CAP_ALL;
  proc->cap_inheritable = 0;
  copy_name(proc->cwd, "/", sizeof(proc->cwd));
  proc->live_threads = 1;
  proc->refs = 1;
  proc->lock = (struct spinlock)SPINLOCK_INIT("proc");
  proc->brk_base = 0x0000000040000000ULL;
  proc->brk = proc->brk_base;
  proc->mmap_next = 0x0000001000000000ULL;
  proc->pid_ns = pid_ns_get(pid_ns_root());
  proc->mnt_ns = mnt_ns_get(mnt_ns_root());
  proc->uts_ns = uts_ns_get(uts_ns_root());
  proc->ipc_ns = ipc_ns_get(ipc_ns_root());
  proc->vpid = tgid;
  proc->cgroup = cgroup_get(cgroup_root());
  for (int i = 0; i < ATTO_RLIMIT_COUNT; i++) {
    proc->rlimits[i].rlim_cur = RLIM_INFINITY;
    proc->rlimits[i].rlim_max = RLIM_INFINITY;
  }
  proc->rlimits[RLIMIT_NOFILE].rlim_cur = TASK_MAX_FDS;
  proc->rlimits[RLIMIT_NOFILE].rlim_max = TASK_MAX_FDS;
  proc->rlimits[RLIMIT_NPROC].rlim_cur = 64;
  proc->rlimits[RLIMIT_NPROC].rlim_max = 128;
  proc->rlimits[RLIMIT_AS].rlim_cur = RLIM_INFINITY;
  proc->rlimits[RLIMIT_AS].rlim_max = RLIM_INFINITY;
  proc->rlimits[RLIMIT_CPU].rlim_cur = RLIM_INFINITY;
  proc->rlimits[RLIMIT_CPU].rlim_max = RLIM_INFINITY;
  return proc;
}

static struct run_queue *rq_for_cpu(uint32_t cpu_index) {
  if (cpu_index >= MAX_CPUS)
    cpu_index = 0;
  return &run_queues[cpu_index];
}

static struct run_queue *rq_local(void) {
  return rq_for_cpu(cpu_current_index());
}

static void rq_enqueue_locked(struct run_queue *rq, struct task *task) {
  task->next = NULL;
  if (rq->tail != NULL)
    rq->tail->next = task;
  else
    rq->head = task;
  rq->tail = task;
  rq->depth++;
}

static struct task *rq_dequeue_locked(struct run_queue *rq) {
  struct task *task = rq->head;

  if (task != NULL) {
    rq->head = task->next;
    if (rq->head == NULL)
      rq->tail = NULL;
    task->next = NULL;
    if (rq->depth > 0)
      rq->depth--;
  }

  return task;
}

static uint32_t rq_pick_cpu(void) {
  uint32_t count = cpu_online_count();
  uint32_t best_cpu = cpu_current_index();
  uint32_t best_depth = UINT32_MAX;
  uint32_t start;
  uint32_t i;

  if (count == 0)
    count = 1;

  start = __atomic_fetch_add(&sched_rr_cpu, 1, __ATOMIC_RELAXED);
  for (i = 0; i < count; i++) {
    uint32_t cpu = (start + i) % count;
    struct run_queue *rq = rq_for_cpu(cpu);
    uint32_t depth = __atomic_load_n(&rq->depth, __ATOMIC_RELAXED);

    if (depth < best_depth) {
      best_depth = depth;
      best_cpu = cpu;
      if (depth == 0)
        break;
    }
  }
  return best_cpu;
}

void sched_init(void) {
  namespaces_init();
  cgroup_init();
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
  boot_task.on_cpu = -1;
  boot_task.detached = false;
  boot_task.needs_free = false;
  boot_task.shared_files = task_files_alloc_console();
  boot_task.shared_signals = task_signals_alloc();
  fpu_init_default_state();
  fpu_init_task_state(&boot_task);
  boot_task.proc = task_proc_alloc(0);
  boot_task.mm = task_mm_alloc(boot_task.cr3);

  for (uint32_t i = 0; i < MAX_CPUS; i++) {
    spinlock_init(&run_queues[i].lock, "runq");
    run_queues[i].head = NULL;
    run_queues[i].tail = NULL;
    run_queues[i].depth = 0;
    run_queues[i].switches = 0;
    run_queues[i].wakeups = 0;
    run_queues[i].migrations = 0;
  }
  all_tasks = NULL;
  init_task = NULL;
  next_pid = 1;
  wait_queue_init(&child_wait_queue, "child");
  futex_waiters = NULL;
  set_current_task_local(&boot_task);
  boot_task.on_cpu = (int)cpu_current_index();
  boot_task.run_cpu = (int)cpu_current_index();
}

void sched_enqueue(struct task *task) {
  struct run_queue *rq;
  uint64_t flags;
  uint32_t cpu;

  if (task == NULL || task->state == TASK_ZOMBIE)
    return;
  cpu = rq_pick_cpu();
  task->run_cpu = (int)cpu;
  rq = rq_for_cpu(cpu);
  flags = spin_lock_irqsave(&rq->lock);
  if (task->state != TASK_ZOMBIE) {
    task->state = TASK_READY;
    rq_enqueue_locked(rq, task);
    rq->wakeups++;
  }
  spin_unlock_irqrestore(&rq->lock, flags);
  if (cpu_online_count() > 1 && cpu != cpu_current_index()) {
    struct cpu_local *target = cpu_by_index(cpu);
    if (target != NULL)
      ipi_send(target->lapic_id, IPI_RESCHEDULE_VECTOR);
  }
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

struct task_mm *task_current_mm(void) {
  return current_task_local()->mm;
}

static uint32_t task_vpid(const struct task_proc *proc,
                          const struct pid_ns *ns) {
  if (proc == NULL)
    return 0;
  if (ns == NULL || proc->pid_ns == ns)
    return proc->vpid != 0 ? proc->vpid : proc->tgid;
  /* For now only one-level visibility; ancestor views not mapped. */
  if (ns != NULL && proc->pid_ns != NULL &&
      pid_ns_is_ancestor(ns, proc->pid_ns))
    return proc->vpid != 0 ? proc->vpid : proc->tgid;
  return 0;
}

static bool task_pid_visible(const struct task_proc *proc,
                             const struct pid_ns *ns) {
  if (proc == NULL || ns == NULL)
    return false;
  return proc->pid_ns == ns || pid_ns_is_ancestor(ns, proc->pid_ns);
}

uint32_t task_current_pid(void) {
  struct task *current = current_task_local();

  if (current->proc != NULL)
    return current->proc->vpid != 0 ? current->proc->vpid : current->proc->tgid;
  return current->pid;
}

uint32_t task_current_tid(void) {
  return current_task_local()->tid;
}

uint32_t task_current_ppid(void) {
  struct task *current = current_task_local();
  struct pid_ns *ns = current->proc != NULL ? current->proc->pid_ns : NULL;

  if (current->proc != NULL && current->proc->vpid == 1 && ns != NULL &&
      ns != pid_ns_root())
    return 0;
  if (current->parent != NULL && current->parent->proc != NULL) {
    if (ns != NULL && !task_pid_visible(current->parent->proc, ns))
      return 0;
    return current->parent->proc->vpid != 0 ? current->parent->proc->vpid
                                            : current->parent->proc->tgid;
  }
  return 0;
}

uint32_t task_current_pgid(void) {
  struct task *current = current_task_local();

  if (current->proc != NULL)
    return current->proc->pgid;
  return current->pid;
}

uint32_t task_current_sid(void) {
  struct task *current = current_task_local();

  if (current->proc != NULL)
    return current->proc->sid;
  return current->pid;
}

static struct task *find_task_by_pid_locked(uint32_t pid) {
  struct task *task = all_tasks;
  struct task *current = current_task_local();
  struct pid_ns *ns =
      current->proc != NULL ? current->proc->pid_ns : pid_ns_root();

  while (task != NULL) {
    uint32_t vpid;
    if (task->is_thread || task->proc == NULL) {
      task = task->all_next;
      continue;
    }
    if (!task_pid_visible(task->proc, ns)) {
      task = task->all_next;
      continue;
    }
    vpid = task_vpid(task->proc, ns);
    if (vpid == pid)
      return task;
    task = task->all_next;
  }
  return NULL;
}

static bool pgrp_exists_in_session_locked(uint32_t pgid, uint32_t sid) {
  struct task *task = all_tasks;

  while (task != NULL) {
    if (task->proc != NULL && task->proc->pgid == pgid &&
        task->proc->sid == sid)
      return true;
    task = task->all_next;
  }
  return false;
}

int task_setpgid(uint32_t pid, uint32_t pgid) {
  struct task *current = current_task_local();
  uint64_t flags;
  struct task *target;
  uint32_t self_pid;
  uint32_t self_sid;

  if (current->proc == NULL)
    return -EINVAL;

  self_pid = current->proc->tgid;
  self_sid = current->proc->sid;
  if (pid == 0)
    pid = self_pid;
  if (pgid == 0)
    pgid = pid;

  flags = spin_lock_irqsave(&sched_lock);
  target = find_task_by_pid_locked(pid);
  if (target == NULL || target->proc == NULL) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -ESRCH;
  }

  /* Target must be self or a child of self. */
  if (pid != self_pid) {
    if (target->parent != current) {
      spin_unlock_irqrestore(&sched_lock, flags);
      return -ESRCH;
    }
  }

  /* Cannot change a session leader. */
  if (target->proc->tgid == target->proc->sid) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -EPERM;
  }

  /* Target must be in same session as caller. */
  if (target->proc->sid != self_sid) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -EPERM;
  }

  /* Child must not have exec'd (we approximate: allow; no exec flag tracked,
   * but this keeps common shells working). */

  /* pgid must exist in same session, or equal to target pid. */
  if (pgid != pid && !pgrp_exists_in_session_locked(pgid, self_sid)) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -EPERM;
  }

  target->proc->pgid = pgid;
  spin_unlock_irqrestore(&sched_lock, flags);
  return 0;
}

int task_getpgid(uint32_t pid, uint32_t *pgid) {
  struct task *current = current_task_local();
  uint64_t flags;
  struct task *target;
  uint32_t value;

  if (pgid == NULL)
    return -EINVAL;

  if (pid == 0) {
    *pgid = task_current_pgid();
    return 0;
  }

  flags = spin_lock_irqsave(&sched_lock);
  target = find_task_by_pid_locked(pid);
  if (target == NULL || target->proc == NULL) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -ESRCH;
  }
  value = target->proc->pgid;
  spin_unlock_irqrestore(&sched_lock, flags);
  *pgid = value;
  (void)current;
  return 0;
}

int task_getsid(uint32_t pid, uint32_t *sid) {
  struct task *current = current_task_local();
  uint64_t flags;
  struct task *target;
  uint32_t value;

  if (sid == NULL)
    return -EINVAL;
  if (pid == 0) {
    *sid = task_current_sid();
    return 0;
  }

  flags = spin_lock_irqsave(&sched_lock);
  target = find_task_by_pid_locked(pid);
  if (target == NULL || target->proc == NULL) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -ESRCH;
  }
  value = target->proc->sid;
  spin_unlock_irqrestore(&sched_lock, flags);
  *sid = value;
  (void)current;
  return 0;
}

struct pid_ns *task_current_pid_ns(void) {
  struct task *current = current_task_local();
  return (current->proc != NULL && current->proc->pid_ns != NULL)
             ? current->proc->pid_ns
             : pid_ns_root();
}

struct mnt_ns *task_current_mnt_ns(void) {
  struct task *current = current_task_local();
  return (current->proc != NULL && current->proc->mnt_ns != NULL)
             ? current->proc->mnt_ns
             : mnt_ns_root();
}

struct uts_ns *task_current_uts_ns(void) {
  struct task *current = current_task_local();
  return (current->proc != NULL && current->proc->uts_ns != NULL)
             ? current->proc->uts_ns
             : uts_ns_root();
}

struct ipc_ns *task_current_ipc_ns(void) {
  struct task *current = current_task_local();
  return (current->proc != NULL && current->proc->ipc_ns != NULL)
             ? current->proc->ipc_ns
             : ipc_ns_root();
}

int task_current_cgroup_can_fork(void) {
  struct task *current = current_task_local();
  if (current->proc == NULL)
    return 0;
  return cgroup_can_fork(current->proc->cgroup);
}

struct cgroup *task_current_cgroup(void) {
  struct task *current = current_task_local();
  if (current->proc == NULL)
    return cgroup_root();
  return current->proc->cgroup;
}

int task_current_cgroup_charge_mem(uint64_t bytes) {
  struct task *current = current_task_local();
  if (current->proc == NULL)
    return 0;
  return cgroup_charge_mem(current->proc->cgroup, bytes);
}

void task_current_cgroup_uncharge_mem(uint64_t bytes) {
  struct task *current = current_task_local();
  if (current->proc == NULL)
    return;
  cgroup_uncharge_mem(current->proc->cgroup, bytes);
}

int task_cgroup_new(uint32_t *id_out) {
  struct cgroup *cg = cgroup_create();
  if (cg == NULL)
    return -ENOMEM;
  if (id_out != NULL)
    *id_out = cgroup_id(cg);
  return 0;
}

int task_cgroup_join(uint32_t id) {
  struct task *current = current_task_local();
  struct cgroup *cg;
  if (current->proc == NULL)
    return -EINVAL;
  cg = cgroup_find(id);
  if (cg == NULL)
    return -ENOENT;
  if (cgroup_can_fork(cg) < 0) {
    cgroup_put(cg);
    return -EAGAIN;
  }
  cgroup_detach_task(current->proc->cgroup);
  cgroup_put(current->proc->cgroup);
  current->proc->cgroup = cg;
  cgroup_attach_task(current->proc->cgroup);
  return 0;
}

int task_cgroup_set(uint32_t id, const char *key, uint64_t value) {
  struct cgroup *cg = cgroup_find(id);
  if (cg == NULL)
    return -ENOENT;
  if (strcmp(key, "pids.max") == 0)
    cgroup_set_pids_max(cg, value);
  else if (strcmp(key, "memory.max") == 0)
    cgroup_set_mem_max(cg, value);
  else if (strcmp(key, "cpu.max") == 0)
    cgroup_set_cpu_max(cg, value);
  else {
    cgroup_put(cg);
    return -EINVAL;
  }
  cgroup_put(cg);
  return 0;
}

int task_cgroup_kill(uint32_t id) {
  struct task *task;
  uint64_t flags;
  struct cgroup *cg = cgroup_find(id);
  if (cg == NULL)
    return -ENOENT;
  flags = spin_lock_irqsave(&sched_lock);
  for (task = all_tasks; task != NULL; task = task->all_next) {
    if (task->is_thread || task->proc == NULL)
      continue;
    if (task->proc->cgroup == cg && task->state != TASK_ZOMBIE) {
      task->proc->group_exited = true;
      task->proc->exit_status = 137;
      task->exit_status = 137;
      task->state = TASK_ZOMBIE;
    }
  }
  spin_unlock_irqrestore(&sched_lock, flags);
  cgroup_put(cg);
  return 0;
}

int task_unshare(uint64_t flags) {
  struct task *current = current_task_local();
  struct task_proc *proc = current->proc;
  uint64_t supported = CLONE_NEWNS | CLONE_NEWUTS | CLONE_NEWIPC | CLONE_NEWPID;

  if (proc == NULL)
    return -EINVAL;
  if ((flags & ~supported) != 0)
    return -EINVAL;
  if (flags == 0)
    return 0;

  if ((flags & CLONE_NEWNS) != 0) {
    struct mnt_ns *ns = mnt_ns_copy(proc->mnt_ns);
    if (ns == NULL)
      return -ENOMEM;
    mnt_ns_put(proc->mnt_ns);
    proc->mnt_ns = ns;
  }
  if ((flags & CLONE_NEWUTS) != 0) {
    struct uts_ns *ns = uts_ns_copy(proc->uts_ns);
    if (ns == NULL)
      return -ENOMEM;
    uts_ns_put(proc->uts_ns);
    proc->uts_ns = ns;
  }
  if ((flags & CLONE_NEWIPC) != 0) {
    struct ipc_ns *ns = ipc_ns_new();
    if (ns == NULL)
      return -ENOMEM;
    ipc_ns_put(proc->ipc_ns);
    proc->ipc_ns = ns;
  }
  if ((flags & CLONE_NEWPID) != 0) {
    struct pid_ns *ns = pid_ns_new(proc->pid_ns);
    if (ns == NULL)
      return -ENOMEM;
    pid_ns_put(proc->pid_ns);
    proc->pid_ns = ns;
    proc->vpid = pid_ns_alloc_pid(proc->pid_ns);
    if (proc->vpid == 1) {
      proc->pgid = 1;
      proc->sid = 1;
    }
  }
  return 0;
}

int task_setns(int fd, int nstype) {
  struct task *current = current_task_local();
  struct task_proc *proc = current->proc;
  struct file *file = task_get_file(fd);
  struct vfs_node *node;
  uint32_t target_pid;
  int kind;
  struct task_info info;

  if (proc == NULL)
    return -EINVAL;
  if (file == NULL)
    return -EBADF;
  if (file->type != FILE_VFS || file->node == NULL)
    return -EINVAL;
  node = file->node;
  kind = procfs_ns_kind(node, &target_pid);
  if (kind < 0)
    return -EINVAL;
  if (!task_info_by_pid(target_pid, &info))
    return -ESRCH;

  /* Find the actual target task by vpid in caller ns (already checked). */
  {
    struct task *task;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    struct pid_ns *ns = proc->pid_ns != NULL ? proc->pid_ns : pid_ns_root();
    struct task *target = NULL;
    for (task = all_tasks; task != NULL; task = task->all_next) {
      if (task->proc == NULL || task->is_thread)
        continue;
      if (!task_pid_visible(task->proc, ns))
        continue;
      if (task_vpid(task->proc, ns) == target_pid) {
        target = task;
        break;
      }
    }
    if (target == NULL || target->proc == NULL) {
      spin_unlock_irqrestore(&sched_lock, flags);
      return -ESRCH;
    }
    if (kind == 0) { /* pid */
      if (nstype != 0 && nstype != CLONE_NEWPID) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return -EINVAL;
      }
      pid_ns_put(proc->pid_ns);
      proc->pid_ns = pid_ns_get(target->proc->pid_ns);
      proc->vpid = pid_ns_alloc_pid(proc->pid_ns);
    } else if (kind == 1) { /* mnt */
      if (nstype != 0 && nstype != CLONE_NEWNS) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return -EINVAL;
      }
      mnt_ns_put(proc->mnt_ns);
      proc->mnt_ns = mnt_ns_get(target->proc->mnt_ns);
    } else if (kind == 2) { /* uts */
      if (nstype != 0 && nstype != CLONE_NEWUTS) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return -EINVAL;
      }
      uts_ns_put(proc->uts_ns);
      proc->uts_ns = uts_ns_get(target->proc->uts_ns);
    } else if (kind == 3) { /* ipc */
      if (nstype != 0 && nstype != CLONE_NEWIPC) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return -EINVAL;
      }
      ipc_ns_put(proc->ipc_ns);
      proc->ipc_ns = ipc_ns_get(target->proc->ipc_ns);
    }
    spin_unlock_irqrestore(&sched_lock, flags);
  }
  (void)file;
  return 0;
}

int task_setsid(void) {
  struct task *current = current_task_local();
  uint64_t flags;
  uint32_t pid;

  if (current->proc == NULL)
    return -EINVAL;

  pid = current->proc->tgid;
  flags = spin_lock_irqsave(&sched_lock);
  /* Fail if already a process group leader. */
  if (current->proc->pgid == pid ||
      pgrp_exists_in_session_locked(pid, current->proc->sid)) {
    /* pgrp exists in session means some other process has pgid==pid in same
     * session (could be us as leader). The real check is: pgid == pid. */
  }
  if (current->proc->pgid == pid) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -EPERM;
  }
  current->proc->sid = pid;
  current->proc->pgid = pid;
  spin_unlock_irqrestore(&sched_lock, flags);

  /* Detach controlling terminal if this session owned it. */
  {
    uint64_t tflags = spin_lock_irqsave(&tty_lock);
    if (tty_sid == pid) {
      tty_sid = 0;
      tty_fg_pgid = 0;
    }
    spin_unlock_irqrestore(&tty_lock, tflags);
  }
  return (int)pid;
}

int task_set_foreground_pgrp(uint32_t pgid) {
  struct task *current = current_task_local();
  uint64_t flags;
  uint32_t sid;

  if (current->proc == NULL)
    return -EINVAL;
  sid = current->proc->sid;

  flags = spin_lock_irqsave(&tty_lock);
  if (tty_sid == 0 || tty_sid != sid) {
    spin_unlock_irqrestore(&tty_lock, flags);
    return -ENOTTY;
  }
  if (pgid == 0) {
    spin_unlock_irqrestore(&tty_lock, flags);
    return -EINVAL;
  }
  spin_unlock_irqrestore(&tty_lock, flags);

  /* Verify pgid exists in this session. */
  {
    uint64_t sflags = spin_lock_irqsave(&sched_lock);
    if (!pgrp_exists_in_session_locked(pgid, sid)) {
      spin_unlock_irqrestore(&sched_lock, sflags);
      return -EPERM;
    }
    spin_unlock_irqrestore(&sched_lock, sflags);
  }

  flags = spin_lock_irqsave(&tty_lock);
  if (tty_sid != sid) {
    spin_unlock_irqrestore(&tty_lock, flags);
    return -ENOTTY;
  }
  tty_fg_pgid = pgid;
  spin_unlock_irqrestore(&tty_lock, flags);
  return 0;
}

uint32_t task_get_foreground_pgrp(void) {
  uint64_t flags;
  uint32_t pgid;

  flags = spin_lock_irqsave(&tty_lock);
  pgid = tty_fg_pgid;
  spin_unlock_irqrestore(&tty_lock, flags);
  return pgid;
}

bool task_current_in_foreground(void) {
  struct task *current = current_task_local();
  uint64_t flags;
  uint32_t fg;
  uint32_t pgid;

  if (current->proc == NULL)
    return true;
  pgid = current->proc->pgid;
  flags = spin_lock_irqsave(&tty_lock);
  fg = tty_fg_pgid;
  spin_unlock_irqrestore(&tty_lock, flags);
  if (fg == 0)
    return true;
  return pgid == fg;
}

bool task_current_is_stopped(void) {
  struct task *current = current_task_local();
  uint64_t flags;
  bool stopped;

  if (current == NULL || current->proc == NULL)
    return false;
  flags = spin_lock_irqsave(&sched_lock);
  stopped = current->proc->stopped || current->state == TASK_STOPPED;
  spin_unlock_irqrestore(&sched_lock, flags);
  return stopped;
}

void task_park_if_stopped(void) {
  for (;;) {
    struct task *current = current_task_local();
    struct run_queue *rq;
    uint64_t flags;
    uint64_t sched_flags;
    bool stopped;

    if (current == NULL || current->proc == NULL)
      return;
    sched_flags = spin_lock_irqsave(&sched_lock);
    stopped = current->proc->stopped;
    spin_unlock_irqrestore(&sched_lock, sched_flags);
    if (!stopped)
      return;

    rq = rq_local();
    flags = spin_lock_irqsave(&rq->lock);
    sched_flags = spin_lock_irqsave(&sched_lock);
    stopped = current->proc->stopped;
    spin_unlock_irqrestore(&sched_lock, sched_flags);
    if (!stopped) {
      spin_unlock_irqrestore(&rq->lock, flags);
      return;
    }
    if (current->state == TASK_RUNNING)
      current->state = TASK_STOPPED;
    schedule_locked(flags, rq);
  }
}

static struct task_sigaction task_signal_action(const struct task *task,
                                                int sig);
static uint64_t task_signal_handler(const struct task *task, int sig);
static void task_queue_signal_locked(struct task *task, int sig, int code,
                                     uint32_t sender_pid, uint32_t sender_uid);

static void task_stop_pgrp_locked(uint32_t pgid, int sig) {
  struct task *task = all_tasks;

  while (task != NULL) {
    if (task->proc != NULL && task->proc->pgid == pgid &&
        task->state != TASK_ZOMBIE) {
      task->proc->stopped = true;
      task->proc->stop_signal = sig;
      task->proc->stop_report_pending = true;
      task->proc->continue_report_pending = false;
      /* Remove from run queue / mark stopped. */
      if (task->state == TASK_READY || task->state == TASK_RUNNING ||
          task->state == TASK_BLOCKED) {
        /* If on run queue, it will be skipped; mark stopped. */
        task->state = TASK_STOPPED;
      }
      task->pending_signal = 0;
      task->sig_pending_mask &= ~sig_bit(SIGCONT);
    }
    task = task->all_next;
  }
}

static void task_continue_pgrp_locked(uint32_t pgid) {
  struct task *task = all_tasks;

  while (task != NULL) {
    if (task->proc != NULL && task->proc->pgid == pgid &&
        task->state != TASK_ZOMBIE) {
      bool was_stopped = task->proc->stopped;

      task->proc->stopped = false;
      task->proc->stop_signal = 0;
      if (was_stopped)
        task->proc->continue_report_pending = true;
      task->proc->stop_report_pending = false;
      if (task->state == TASK_STOPPED) {
        uint32_t cpu =
            task->run_cpu >= 0 ? (uint32_t)task->run_cpu : rq_pick_cpu();
        struct run_queue *trq;
        uint64_t rqf;
        if (cpu >= MAX_CPUS)
          cpu = rq_pick_cpu();
        trq = rq_for_cpu(cpu);
        rqf = spin_lock_irqsave(&trq->lock);
        if (task->state == TASK_STOPPED) {
          task->state = TASK_READY;
          task->run_cpu = (int)cpu;
          rq_enqueue_locked(trq, task);
          trq->wakeups++;
        }
        spin_unlock_irqrestore(&trq->lock, rqf);
      }
      /* SIGCONT also clears pending stop signals. */
      task->sig_pending_mask &= ~(sig_bit(SIGSTOP) | sig_bit(SIGTSTP) |
                                  sig_bit(SIGTTIN) | sig_bit(SIGTTOU));
    }
    task = task->all_next;
  }
}

int task_signal_pgrp(uint32_t pgid, int sig, int code, uint32_t sender_pid) {
  uint64_t flags = spin_lock_irqsave(&sched_lock);
  struct task *task = all_tasks;
  struct task *current = current_task_local();
  uint32_t sender_uid =
      current->proc != NULL ? current->proc->uid : current->uid;
  bool found = false;

  (void)sender_uid;
  if (sig != 0 && !sig_valid(sig)) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -EINVAL;
  }

  while (task != NULL) {
    if (task->proc != NULL && task->proc->pgid == pgid &&
        task->state != TASK_ZOMBIE) {
      found = true;
      if (sig == 0) {
        task = task->all_next;
        continue;
      }
      if (sig == SIGCONT) {
        struct task *t2 = all_tasks;

        task_continue_pgrp_locked(pgid);
        /* Queue SIGCONT for handlers. */
        while (t2 != NULL) {
          if (t2->proc != NULL && t2->proc->pgid == pgid &&
              t2->state != TASK_ZOMBIE) {
            uint64_t h = task_signal_handler(t2, SIGCONT);

            if (h != SIG_DFL && h != SIG_IGN)
              task_queue_signal_locked(t2, SIGCONT, code, sender_pid,
                                       sender_uid);
          }
          t2 = t2->all_next;
        }
        spin_unlock_irqrestore(&sched_lock, flags);
        wait_queue_wake_all(&child_wait_queue);
        return 0;
      }
      if (sig == SIGSTOP || sig == SIGTSTP || sig == SIGTTIN ||
          sig == SIGTTOU) {
        /* For stop signals with default action, stop the group. */
        uint64_t handler = task_signal_handler(task, sig);
        if (sig == SIGSTOP || handler == SIG_DFL) {
          task_stop_pgrp_locked(pgid, sig);
          spin_unlock_irqrestore(&sched_lock, flags);
          wait_queue_wake_all(&child_wait_queue);
          return 0;
        }
        if (handler == SIG_IGN) {
          task = task->all_next;
          continue;
        }
      }
      task_queue_signal_locked(task, sig, code, sender_pid, sender_uid);
    }
    task = task->all_next;
  }

  spin_unlock_irqrestore(&sched_lock, flags);
  if (!found)
    return -ESRCH;
  if (sig == SIGCONT || sig == SIGSTOP || sig == SIGTSTP || sig == SIGTTIN ||
      sig == SIGTTOU)
    wait_queue_wake_all(&child_wait_queue);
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

uint64_t task_current_cap_effective(void) {
  struct task *current = current_task_local();

  if (current->proc != NULL)
    return current->proc->cap_effective;
  return 0;
}

uint64_t task_current_cap_permitted(void) {
  struct task *current = current_task_local();

  if (current->proc != NULL)
    return current->proc->cap_permitted;
  return 0;
}

uint64_t task_current_cap_inheritable(void) {
  struct task *current = current_task_local();

  if (current->proc != NULL)
    return current->proc->cap_inheritable;
  return 0;
}

void task_current_get_caps(uint64_t *effective, uint64_t *permitted,
                           uint64_t *inheritable) {
  struct task *current = current_task_local();
  uint64_t e = 0;
  uint64_t p = 0;
  uint64_t i = 0;

  if (current->proc != NULL) {
    spin_lock(&current->proc->lock);
    e = current->proc->cap_effective;
    p = current->proc->cap_permitted;
    i = current->proc->cap_inheritable;
    spin_unlock(&current->proc->lock);
  }

  if (effective != NULL)
    *effective = e;
  if (permitted != NULL)
    *permitted = p;
  if (inheritable != NULL)
    *inheritable = i;
}

bool task_current_has_cap(unsigned int cap) {
  struct task *current = current_task_local();
  uint64_t effective;
  bool has;

  if (current->proc == NULL)
    return false;

  spin_lock(&current->proc->lock);
  effective = current->proc->cap_effective;
  spin_unlock(&current->proc->lock);
  has = atto_cap_has(effective, cap);
  return has;
}

int task_current_set_caps(uint64_t effective, uint64_t permitted,
                          uint64_t inheritable) {
  struct task *current = current_task_local();
  struct task_proc *proc = current->proc;

  if (proc == NULL)
    return -EPERM;

  spin_lock(&proc->lock);
  /*
   * A process may only raise bits that are already in its permitted set.
   * Effective is bounded by permitted; inheritable is bounded by the union of
   * inheritable and permitted (simple conservative rule).
   */
  if ((effective & ~proc->cap_permitted) != 0 ||
      (permitted & ~(proc->cap_permitted | proc->cap_inheritable)) != 0 ||
      (inheritable & ~(proc->cap_permitted | proc->cap_inheritable)) != 0) {
    spin_unlock(&proc->lock);
    return -EPERM;
  }

  proc->cap_effective = effective & permitted;
  proc->cap_permitted = permitted;
  proc->cap_inheritable = inheritable;
  spin_unlock(&proc->lock);
  return 0;
}

void task_exec_apply_caps(uint64_t effective, uint64_t permitted,
                          uint64_t inheritable) {
  struct task *current = current_task_local();
  struct task_proc *proc = current->proc;
  uint64_t bounding = atto_cap_bounding_set();

  if (proc == NULL)
    return;

  spin_lock(&proc->lock);
  proc->cap_permitted = permitted & bounding;
  proc->cap_inheritable = inheritable & bounding;
  proc->cap_effective = effective & proc->cap_permitted;
  spin_unlock(&proc->lock);
}

static void fill_task_info(const struct task *task, const struct pid_ns *ns,
                           struct task_info *out) {
  size_t index;

  memset(out, 0, sizeof(*out));
  out->pid = task->proc != NULL ? task_vpid(task->proc, ns) : task->pid;
  if (task->parent != NULL && task->parent->proc != NULL &&
      task_pid_visible(task->parent->proc, ns))
    out->ppid = task_vpid(task->parent->proc, ns);
  else
    out->ppid = 0;
  if (task->proc != NULL && task->proc->vpid == 1 && task->proc->pid_ns == ns &&
      ns != pid_ns_root())
    out->ppid = 0;
  out->uid = task->proc != NULL ? task->proc->uid : task->uid;
  out->gid = task->proc != NULL ? task->proc->gid : task->gid;
  out->state = (int)task->state;
  out->is_user = task->is_user;
  out->ticks = task->ticks;
  out->ns_pid = (task->proc != NULL && task->proc->pid_ns != NULL)
                    ? task->proc->pid_ns->id
                    : 0;
  out->ns_mnt = (task->proc != NULL && task->proc->mnt_ns != NULL)
                    ? task->proc->mnt_ns->id
                    : 0;
  out->ns_uts = (task->proc != NULL && task->proc->uts_ns != NULL)
                    ? task->proc->uts_ns->id
                    : 0;
  out->ns_ipc = (task->proc != NULL && task->proc->ipc_ns != NULL)
                    ? task->proc->ipc_ns->id
                    : 0;
  out->vpid = task->proc != NULL ? task->proc->vpid : task->pid;
  for (index = 0; index + 1 < sizeof(out->name) && index < sizeof(task->name) &&
                  task->name[index] != '\0';
       index++) {
    out->name[index] = task->name[index];
  }
  out->name[index] = '\0';
}

size_t sched_lock_stats(struct sched_lock_stat *out, size_t max) {
  size_t n = 0;
  uint32_t count = cpu_online_count();
  uint32_t i;

  if (out == NULL || max == 0)
    return 0;
  if (n < max) {
    out[n].name = sched_lock.name;
    out[n].acquisitions =
        __atomic_load_n(&sched_lock.acquisitions, __ATOMIC_RELAXED);
    out[n].contentions =
        __atomic_load_n(&sched_lock.contentions, __ATOMIC_RELAXED);
    n++;
  }
  if (n < max) {
    out[n].name = reap_lock.name;
    out[n].acquisitions =
        __atomic_load_n(&reap_lock.acquisitions, __ATOMIC_RELAXED);
    out[n].contentions =
        __atomic_load_n(&reap_lock.contentions, __ATOMIC_RELAXED);
    n++;
  }
  if (count > MAX_CPUS)
    count = MAX_CPUS;
  for (i = 0; i < count && n < max; i++) {
    struct run_queue *rq = rq_for_cpu(i);
    out[n].name = rq->lock.name;
    out[n].acquisitions =
        __atomic_load_n(&rq->lock.acquisitions, __ATOMIC_RELAXED);
    out[n].contentions =
        __atomic_load_n(&rq->lock.contentions, __ATOMIC_RELAXED);
    n++;
  }
  return n;
}

size_t sched_cpu_stats(struct sched_cpu_stats *out, size_t max) {
  uint32_t count = cpu_online_count();
  uint32_t i;
  size_t n = 0;

  if (out == NULL || max == 0)
    return 0;
  if (count > MAX_CPUS)
    count = MAX_CPUS;
  for (i = 0; i < count && n < max; i++) {
    struct run_queue *rq = rq_for_cpu(i);
    uint64_t flags = spin_lock_irqsave(&rq->lock);
    out[n].cpu = i;
    out[n].depth = rq->depth;
    out[n].switches = rq->switches;
    out[n].wakeups = rq->wakeups;
    out[n].migrations = rq->migrations;
    spin_unlock_irqrestore(&rq->lock, flags);
    n++;
  }
  return n;
}

size_t task_collect_info(struct task_info *out, size_t max) {
  struct task *task;
  uint64_t flags;
  size_t count = 0;
  struct task *current = current_task_local();
  struct pid_ns *ns =
      current->proc != NULL ? current->proc->pid_ns : pid_ns_root();

  if (out == NULL || max == 0)
    return 0;

  flags = spin_lock_irqsave(&sched_lock);
  for (task = all_tasks; task != NULL && count < max; task = task->all_next) {
    if (task->pid == 0 || task->is_idle)
      continue;
    if (task->proc == NULL || !task_pid_visible(task->proc, ns))
      continue;
    fill_task_info(task, ns, &out[count]);
    count++;
  }
  spin_unlock_irqrestore(&sched_lock, flags);
  return count;
}

bool task_info_by_pid(uint32_t pid, struct task_info *out) {
  struct task *task;
  uint64_t flags;
  bool found = false;
  struct task *current = current_task_local();
  struct pid_ns *ns =
      current->proc != NULL ? current->proc->pid_ns : pid_ns_root();

  if (out == NULL)
    return false;

  flags = spin_lock_irqsave(&sched_lock);
  for (task = all_tasks; task != NULL; task = task->all_next) {
    uint32_t vpid;
    if (task->proc == NULL || !task_pid_visible(task->proc, ns))
      continue;
    vpid = task_vpid(task->proc, ns);
    if (vpid != pid)
      continue;
    fill_task_info(task, ns, out);
    found = true;
    break;
  }
  spin_unlock_irqrestore(&sched_lock, flags);
  return found;
}

const char *task_state_name(int state) {
  switch (state) {
  case TASK_READY:
    return "ready";
  case TASK_RUNNING:
    return "running";
  case TASK_BLOCKED:
    return "blocked";
  case TASK_STOPPED:
    return "stopped";
  case TASK_ZOMBIE:
    return "zombie";
  default:
    return "unknown";
  }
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

const char *task_current_name(void) {
  return current_task_local()->name;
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

static bool rlimit_valid(int resource) {
  return resource >= 0 && resource < ATTO_RLIMIT_COUNT;
}

int task_rlimit_get(int resource, struct atto_rlimit *out) {
  struct task *current = current_task_local();
  struct task_proc *proc = current->proc;

  if (out == NULL || !rlimit_valid(resource))
    return -EINVAL;
  if (proc == NULL) {
    out->rlim_cur = RLIM_INFINITY;
    out->rlim_max = RLIM_INFINITY;
    return 0;
  }

  spin_lock(&proc->lock);
  *out = proc->rlimits[resource];
  spin_unlock(&proc->lock);
  return 0;
}

uint64_t task_rlimit_cur(int resource) {
  struct atto_rlimit lim;

  if (task_rlimit_get(resource, &lim) < 0)
    return RLIM_INFINITY;
  return lim.rlim_cur;
}

int task_rlimit_count_proc(void) {
  struct task *task;
  uint64_t flags;
  int count = 0;

  flags = spin_lock_irqsave(&sched_lock);
  for (task = all_tasks; task != NULL; task = task->all_next) {
    if (task->is_thread || task->is_idle)
      continue;
    if (task->state == TASK_ZOMBIE)
      continue;
    if (task->proc != NULL)
      count++;
  }
  spin_unlock_irqrestore(&sched_lock, flags);
  return count;
}

int task_rlimit_set(int resource, const struct atto_rlimit *lim) {
  struct task *current = current_task_local();
  struct task_proc *proc = current->proc;
  struct atto_rlimit old;

  if (lim == NULL || !rlimit_valid(resource))
    return -EINVAL;
  if (proc == NULL)
    return -EPERM;
  if (lim->rlim_cur > lim->rlim_max)
    return -EINVAL;

  spin_lock(&proc->lock);
  old = proc->rlimits[resource];
  if (lim->rlim_max > old.rlim_max &&
      !atto_cap_has(proc->cap_effective, ATTO_CAP_SYS_RESOURCE)) {
    spin_unlock(&proc->lock);
    return -EPERM;
  }
  proc->rlimits[resource] = *lim;
  spin_unlock(&proc->lock);
  return 0;
}

int task_current_setuid(uint32_t uid) {
  struct task *current = current_task_local();
  struct task_proc *proc = current->proc;
  uint64_t effective;

  if (proc == NULL) {
    if (current->uid != 0)
      return -EPERM;
    current->uid = uid;
    current->gid = uid;
    return 0;
  }

  spin_lock(&proc->lock);
  effective = proc->cap_effective;
  if (!atto_cap_has(effective, ATTO_CAP_SETUID)) {
    spin_unlock(&proc->lock);
    return -EPERM;
  }

  proc->uid = uid;
  if (uid != 0) {
    /*
     * Privilege drop: clear capability sets so a non-root process does not
     * retain root-equivalent authority. This is the documented compatibility
     * path for the existing root-to-user shell transition.
     */
    proc->cap_effective = 0;
    proc->cap_permitted = 0;
    proc->cap_inheritable = 0;
  } else {
    /* Returning to root restores effective from permitted. */
    proc->cap_effective = proc->cap_permitted;
  }
  spin_unlock(&proc->lock);
  (void)effective;
  return 0;
}

int task_current_setgid(uint32_t gid) {
  struct task *current = current_task_local();
  struct task_proc *proc = current->proc;

  if (proc == NULL) {
    if (current->uid != 0 && current->gid != gid)
      return -EPERM;
    current->gid = gid;
    return 0;
  }

  spin_lock(&proc->lock);
  if (!atto_cap_has(proc->cap_effective, ATTO_CAP_SETGID)) {
    /* Allow no-op. */
    if (proc->gid == gid) {
      spin_unlock(&proc->lock);
      return 0;
    }
    spin_unlock(&proc->lock);
    return -EPERM;
  }

  proc->gid = gid;
  if (gid != 0 && proc->uid != 0) {
    /*
     * A non-root identity change clears effective caps. Full drops are the
     * expected path; privileged gid transitions are explicit.
     */
    proc->cap_effective = 0;
    proc->cap_permitted = 0;
    proc->cap_inheritable = 0;
  }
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
  int limit = TASK_MAX_FDS;
  uint64_t nofile = task_rlimit_cur(RLIMIT_NOFILE);

  if (file == NULL)
    return -EINVAL;
  if (nofile < (uint64_t)limit)
    limit = (int)nofile;

  if (files != NULL) {
    spin_lock(&files->lock);
    for (fd = 3; fd < limit; fd++) {
      if (files->files[fd] != NULL)
        continue;
      files->files[fd] = file;
      spin_unlock(&files->lock);
      return fd;
    }
    spin_unlock(&files->lock);
    return -EMFILE;
  }

  for (fd = 3; fd < limit; fd++) {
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
  uint64_t nofile = task_rlimit_cur(RLIMIT_NOFILE);

  if (file == NULL || newfd < 0 || newfd >= TASK_MAX_FDS)
    return -EBADF;
  if ((uint64_t)newfd >= nofile)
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
  int limit = TASK_MAX_FDS;
  uint64_t nofile = task_rlimit_cur(RLIMIT_NOFILE);

  if (file == NULL || minfd < 0 || minfd >= TASK_MAX_FDS)
    return -EBADF;
  if (nofile < (uint64_t)limit)
    limit = (int)nofile;

  if (files != NULL) {
    spin_lock(&files->lock);
    for (fd = minfd; fd < limit; fd++) {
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

  for (fd = minfd; fd < limit; fd++) {
    if (current->files[fd] != NULL)
      continue;
    file_ref(file);
    current->files[fd] = file;
    return fd;
  }

  return -EMFILE;
}

static struct task_sigaction task_signal_action(const struct task *task,
                                                int sig) {
  struct task_sigaction act;

  memset(&act, 0, sizeof(act));
  if (task == NULL || sig <= 0 || sig >= 32)
    return act;
  if (task->shared_signals != NULL) {
    spin_lock(&task->shared_signals->lock);
    act = task->shared_signals->actions[sig];
    spin_unlock(&task->shared_signals->lock);
  } else {
    act.handler = task->signal_handlers[sig];
  }
  return act;
}

static uint64_t task_signal_handler(const struct task *task, int sig) {
  return task_signal_action(task, sig).handler;
}

static bool signal_can_ignore(int sig, uint64_t handler) {
  if (sig == SIGKILL || sig == SIGSTOP)
    return false;
  if (handler == SIG_IGN)
    return sig != SIGCONT && !sig_default_stop(sig) ? true : (sig != SIGCONT);
  if (handler == SIG_DFL) {
    if (sig_default_terminate(sig) == 1)
      return false;
    /* Default ignore; stops/cont handled specially. */
    return !sig_default_stop(sig) && sig != SIGCONT;
  }
  return false;
}

static void task_queue_signal_locked(struct task *task, int sig, int code,
                                     uint32_t sender_pid, uint32_t sender_uid) {
  uint64_t bit;

  if (task == NULL || !sig_valid(sig))
    return;
  bit = sig_bit(sig);
  task->sig_pending_mask |= bit;
  task->sig_pending_code = code;
  task->sig_pending_pid = sender_pid;
  task->sig_pending_uid = sender_uid;
  if (sig != 0)
    task->pending_signal = sig;
  if (task->state == TASK_BLOCKED) {
    task->wait_interrupted = true;
    wake_task_locked(task);
  } else if (task->state == TASK_STOPPED && sig == SIGKILL) {
    /* SIGKILL must break out of a stop. */
    if (task->proc != NULL) {
      task->proc->stopped = false;
      task->proc->stop_signal = 0;
    }
    {
      uint32_t cpu =
          task->run_cpu >= 0 ? (uint32_t)task->run_cpu : rq_pick_cpu();
      struct run_queue *trq;
      uint64_t rqf;
      if (cpu >= MAX_CPUS)
        cpu = rq_pick_cpu();
      trq = rq_for_cpu(cpu);
      rqf = spin_lock_irqsave(&trq->lock);
      task->state = TASK_READY;
      task->run_cpu = (int)cpu;
      rq_enqueue_locked(trq, task);
      trq->wakeups++;
      spin_unlock_irqrestore(&trq->lock, rqf);
    }
  }
}

static struct task *pick_signal_target_locked(uint32_t tgid, int sig) {
  struct task *task = all_tasks;
  struct task *fallback = NULL;

  while (task != NULL) {
    uint32_t task_tgid = task->proc != NULL ? task->proc->tgid : task->pid;

    if (task_tgid == tgid && task->state != TASK_ZOMBIE) {
      if (fallback == NULL)
        fallback = task;
      if ((task->sig_blocked & sig_bit(sig)) == 0)
        return task;
    }
    task = task->all_next;
  }
  return fallback;
}

static bool task_signal_perm_ok(const struct task *sender,
                                const struct task *target) {
  uint32_t sender_uid = 0;
  uint32_t target_uid = 0;
  uint64_t sender_caps = 0;

  if (sender == NULL || target == NULL)
    return false;
  if (sender->proc != NULL) {
    sender_uid = sender->proc->uid;
    sender_caps = sender->proc->cap_effective;
  } else {
    sender_uid = sender->uid;
  }
  if (target->proc != NULL)
    target_uid = target->proc->uid;
  else
    target_uid = target->uid;

  if (sender_uid == target_uid)
    return true;
  if (atto_cap_has(sender_caps, ATTO_CAP_KILL))
    return true;
  return false;
}

int task_signal_send(int pid, int sig, int code, uint32_t sender_pid) {
  uint64_t flags = spin_lock_irqsave(&sched_lock);
  struct task *target;
  struct task *current = current_task_local();
  uint32_t sender_uid =
      current->proc != NULL ? current->proc->uid : current->uid;

  if (pid == 0) {
    uint32_t pgid = current->proc != NULL ? current->proc->pgid : current->pid;
    spin_unlock_irqrestore(&sched_lock, flags);
    return task_signal_pgrp(pgid, sig, code, sender_pid);
  }
  if (pid < -1) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return task_signal_pgrp((uint32_t)(-pid), sig, code, sender_pid);
  }

  if (sig == 0) {
    struct task *task = all_tasks;
    while (task != NULL) {
      uint32_t tgid = task->proc != NULL ? task->proc->tgid : task->pid;
      if (tgid == (uint32_t)pid || task->tid == (uint32_t)pid) {
        if (!task_signal_perm_ok(current, task)) {
          spin_unlock_irqrestore(&sched_lock, flags);
          return -EPERM;
        }
        spin_unlock_irqrestore(&sched_lock, flags);
        return 0;
      }
      task = task->all_next;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return -ESRCH;
  }

  if (!sig_valid(sig)) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -EINVAL;
  }

  target = pick_signal_target_locked((uint32_t)pid, sig);
  if (target == NULL) {
    /* Try matching by tid. */
    struct task *task = all_tasks;
    while (task != NULL) {
      if (task->tid == (uint32_t)pid && task->state != TASK_ZOMBIE) {
        target = task;
        break;
      }
      task = task->all_next;
    }
  }
  if (target == NULL) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -ESRCH;
  }

  if (!task_signal_perm_ok(current, target)) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -EPERM;
  }

  /* SIGCONT continues the whole process group, even if ignored/caught. */
  if (sig == SIGCONT) {
    uint32_t pgid = target->proc != NULL ? target->proc->pgid : target->pid;
    task_continue_pgrp_locked(pgid);
    /* Queue SIGCONT only if there is a user handler. */
    if (task_signal_handler(target, sig) != SIG_DFL &&
        task_signal_handler(target, sig) != SIG_IGN) {
      task_queue_signal_locked(target, sig, code, sender_pid, sender_uid);
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    wait_queue_wake_all(&child_wait_queue);
    return 0;
  }

  /* Uncatchable stop. */
  if (sig == SIGSTOP) {
    uint32_t pgid = target->proc != NULL ? target->proc->pgid : target->pid;
    task_stop_pgrp_locked(pgid, sig);
    spin_unlock_irqrestore(&sched_lock, flags);
    wait_queue_wake_all(&child_wait_queue);
    return 0;
  }

  if (sig_uncatchable(sig)) {
    task_queue_signal_locked(target, sig, code, sender_pid, sender_uid);
    spin_unlock_irqrestore(&sched_lock, flags);
    return 0;
  }

  /* Default stop signals. */
  if (sig_default_stop(sig)) {
    uint64_t handler = task_signal_handler(target, sig);
    if (handler == SIG_DFL) {
      uint32_t pgid = target->proc != NULL ? target->proc->pgid : target->pid;
      task_stop_pgrp_locked(pgid, sig);
      spin_unlock_irqrestore(&sched_lock, flags);
      wait_queue_wake_all(&child_wait_queue);
      return 0;
    }
    if (handler == SIG_IGN) {
      spin_unlock_irqrestore(&sched_lock, flags);
      return 0;
    }
    /* Caught: deliver to handler. */
    task_queue_signal_locked(target, sig, code, sender_pid, sender_uid);
    spin_unlock_irqrestore(&sched_lock, flags);
    return 0;
  }

  if (signal_can_ignore(sig, task_signal_handler(target, sig))) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return 0;
  }

  task_queue_signal_locked(target, sig, code, sender_pid, sender_uid);
  spin_unlock_irqrestore(&sched_lock, flags);
  return 0;
}

int task_send_signal(int pid, int sig) {
  struct task *current = current_task_local();
  uint32_t sender = current->proc != NULL ? current->proc->tgid : current->pid;

  return task_signal_send(pid, sig, SI_USER, sender);
}

int task_tgkill(int tgid, int tid, int sig) {
  uint64_t flags = spin_lock_irqsave(&sched_lock);
  struct task *task = all_tasks;
  struct task *current = current_task_local();
  uint32_t sender_pid =
      current->proc != NULL ? current->proc->tgid : current->pid;
  uint32_t sender_uid =
      current->proc != NULL ? current->proc->uid : current->uid;

  if (sig == 0) {
    while (task != NULL) {
      uint32_t task_tgid = task->proc != NULL ? task->proc->tgid : task->pid;
      if (task_tgid == (uint32_t)tgid && task->tid == (uint32_t)tid) {
        if (!task_signal_perm_ok(current, task)) {
          spin_unlock_irqrestore(&sched_lock, flags);
          return -EPERM;
        }
        spin_unlock_irqrestore(&sched_lock, flags);
        return 0;
      }
      task = task->all_next;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return -ESRCH;
  }
  if (!sig_valid(sig)) {
    spin_unlock_irqrestore(&sched_lock, flags);
    return -EINVAL;
  }

  while (task != NULL) {
    uint32_t task_tgid = task->proc != NULL ? task->proc->tgid : task->pid;

    if (task_tgid == (uint32_t)tgid && task->tid == (uint32_t)tid &&
        task->state != TASK_ZOMBIE) {
      if (!task_signal_perm_ok(current, task)) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return -EPERM;
      }
      if (!sig_uncatchable(sig) &&
          signal_can_ignore(sig, task_signal_handler(task, sig))) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return 0;
      }
      task_queue_signal_locked(task, sig, SI_USER, sender_pid, sender_uid);
      spin_unlock_irqrestore(&sched_lock, flags);
      return 0;
    }
    task = task->all_next;
  }

  spin_unlock_irqrestore(&sched_lock, flags);
  return -ESRCH;
}

int task_sigaction(int sig, uint64_t handler, uint64_t flags, uint64_t restorer,
                   uint64_t mask, uint64_t *old_handler, uint64_t *old_flags,
                   uint64_t *old_restorer, uint64_t *old_mask) {
  struct task *current = current_task_local();
  struct task_sigaction *action;

  if (sig <= 0 || sig >= ATTO_NSIG || sig == SIGKILL || sig == SIGSTOP)
    return -EINVAL;
  if (current->shared_signals == NULL)
    return -EINVAL;

  spin_lock(&current->shared_signals->lock);
  action = &current->shared_signals->actions[sig];
  if (old_handler != NULL)
    *old_handler = action->handler;
  if (old_flags != NULL)
    *old_flags = action->flags;
  if (old_restorer != NULL)
    *old_restorer = action->restorer;
  if (old_mask != NULL)
    *old_mask = action->mask;
  if (handler != (uint64_t)-1) {
    action->handler = handler;
    action->flags = flags;
    action->restorer = restorer;
    action->mask = mask;
  }
  spin_unlock(&current->shared_signals->lock);
  return 0;
}

int task_sigprocmask(int how, uint64_t set, uint64_t *oldset) {
  struct task *current = current_task_local();
  uint64_t blocked = current->sig_blocked;

  if (oldset != NULL)
    *oldset = blocked;

  set &= ~(sig_bit(SIGKILL) | sig_bit(SIGSTOP));
  switch (how) {
  case SIG_BLOCK:
    current->sig_blocked = blocked | set;
    return 0;
  case SIG_UNBLOCK:
    current->sig_blocked = blocked & ~set;
    return 0;
  case SIG_SETMASK:
    current->sig_blocked = set;
    return 0;
  default:
    return -EINVAL;
  }
}

uint64_t task_sigpending_mask(void) {
  return current_task_local()->sig_pending_mask;
}

int64_t task_set_signal_handler(int sig, uint64_t handler) {
  uint64_t old_handler = SIG_DFL;

  if (task_sigaction(sig, handler, 0, 0, 0, &old_handler, NULL, NULL, NULL) < 0)
    return -EINVAL;
  return (int64_t)old_handler;
}

struct syscall_frame_layout {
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

static bool copy_to_user(void *dst, const void *src, size_t len) {
  uintptr_t addr = (uintptr_t)dst;

  if (dst == NULL || addr >= USER_ADDRESS_LIMIT ||
      len > USER_ADDRESS_LIMIT - addr)
    return false;
  cpu_stac();
  memcpy(dst, src, len);
  cpu_clac();
  return true;
}

static bool copy_from_user(void *dst, const void *src, size_t len) {
  uintptr_t addr = (uintptr_t)src;

  if (src == NULL || addr >= USER_ADDRESS_LIMIT ||
      len > USER_ADDRESS_LIMIT - addr)
    return false;
  cpu_stac();
  memcpy(dst, src, len);
  cpu_clac();
  return true;
}

static void save_fpu_current(uint8_t state[512]) {
  __asm__ volatile("fxsave64 (%0)" : : "r"(state) : "memory");
}

static void restore_fpu_current(const uint8_t state[512]) {
  __asm__ volatile("fxrstor64 (%0)" : : "r"(state) : "memory");
}

static int select_deliverable_signal(struct task *task,
                                     struct task_sigaction *out) {
  uint64_t pending;
  int sig;

  pending = task->sig_pending_mask & ~task->sig_blocked;
  for (sig = 1; sig < ATTO_NSIG; sig++) {
    uint64_t bit = sig_bit(sig);
    struct task_sigaction act;

    if ((pending & bit) == 0)
      continue;
    if (sig == SIGKILL) {
      task->sig_pending_mask &= ~bit;
      return -SIGKILL;
    }
    act = task_signal_action(task, sig);
    if (act.handler == SIG_DFL) {
      if (sig_default_terminate(sig) == 1) {
        task->sig_pending_mask &= ~bit;
        return -sig;
      }
      /* Default ignore/stop: consume. */
      task->sig_pending_mask &= ~bit;
      continue;
    }
    if (act.handler == SIG_IGN) {
      task->sig_pending_mask &= ~bit;
      continue;
    }
    *out = act;
    return sig;
  }
  if (task->sig_pending_mask == 0)
    task->pending_signal = 0;
  return 0;
}

static bool build_signal_frame(struct syscall_frame_layout *frame,
                               struct task *task, int sig,
                               const struct task_sigaction *act) {
  struct linux_rt_sigframe kframe __attribute__((aligned(16)));
  uint64_t rsp;
  uint64_t frame_addr;
  uint8_t fx[512] __attribute__((aligned(16)));

  /* Indexes the 32-entry action table below; reject anything out of range. */
  if (sig <= 0 || sig >= ATTO_NSIG)
    return false;

  memset(&kframe, 0, sizeof(kframe));
  memset(fx, 0, sizeof(fx));
  save_fpu_current(fx);

  rsp = frame->user_rsp;
  frame_addr = (rsp - sizeof(struct linux_rt_sigframe)) & ~0xFULL;
  /* ABI: handler entry expects (%rsp) == return address. */
  if (frame_addr < 4096)
    return false;

  kframe.pretcode = (char *)act->restorer;
  kframe.info.si_signo = sig;
  kframe.info.si_code = task->sig_pending_code;
  kframe.info._sifields._kill.pid = (int)task->sig_pending_pid;
  kframe.info._sifields._kill.uid = task->sig_pending_uid;

  kframe.uc.uc_flags = 0;
  kframe.uc.uc_link = NULL;
  kframe.uc.uc_stack.ss_sp = NULL;
  kframe.uc.uc_stack.ss_flags = 1; /* SS_DISABLE */
  kframe.uc.uc_stack.ss_size = 0;
  kframe.uc.uc_sigmask[0] = task->sig_blocked;

  kframe.uc.uc_mcontext.r8 = frame->arg5;
  kframe.uc.uc_mcontext.r9 = frame->arg6;
  kframe.uc.uc_mcontext.r10 = frame->arg4;
  kframe.uc.uc_mcontext.r11 = frame->user_rflags;
  kframe.uc.uc_mcontext.r12 = frame->r12;
  kframe.uc.uc_mcontext.r13 = frame->r13;
  kframe.uc.uc_mcontext.r14 = frame->r14;
  kframe.uc.uc_mcontext.r15 = frame->r15;
  kframe.uc.uc_mcontext.rdi = frame->arg1;
  kframe.uc.uc_mcontext.rsi = frame->arg2;
  kframe.uc.uc_mcontext.rbp = frame->rbp;
  kframe.uc.uc_mcontext.rbx = frame->rbx;
  kframe.uc.uc_mcontext.rdx = frame->arg3;
  kframe.uc.uc_mcontext.rax = frame->number;
  kframe.uc.uc_mcontext.rcx = frame->user_rip;
  kframe.uc.uc_mcontext.rsp = frame->user_rsp;
  kframe.uc.uc_mcontext.rip = frame->user_rip;
  kframe.uc.uc_mcontext.eflags = frame->user_rflags;
  kframe.uc.uc_mcontext.cs = 0x1b;
  kframe.uc.uc_mcontext.gs = 0;
  kframe.uc.uc_mcontext.fs = 0;
  kframe.uc.uc_mcontext.err = 0;
  kframe.uc.uc_mcontext.trapno = 0;
  kframe.uc.uc_mcontext.oldmask = task->sig_blocked;
  kframe.uc.uc_mcontext.cr2 = 0;
  kframe.uc.uc_mcontext.fpstate =
      frame_addr + __builtin_offsetof(struct linux_rt_sigframe, fpstate);

  memcpy(&kframe.fpstate, fx, sizeof(fx));

  if (!copy_to_user((void *)frame_addr, &kframe, sizeof(kframe)))
    return false;

  /* Update current task saved fpu state too. */
  memcpy(task->fpu_state, fx, sizeof(task->fpu_state));

  task->sig_saved_blocked = task->sig_blocked;
  task->sig_blocked |= act->mask | sig_bit(sig);
  if ((act->flags & SA_NODEFER) != 0)
    task->sig_blocked &= ~sig_bit(sig);
  task->sig_blocked &= ~(sig_bit(SIGKILL) | sig_bit(SIGSTOP));

  if ((act->flags & SA_RESETHAND) != 0) {
    if (task->shared_signals != NULL) {
      spin_lock(&task->shared_signals->lock);
      task->shared_signals->actions[sig].handler = SIG_DFL;
      task->shared_signals->actions[sig].flags &= ~SA_SIGINFO;
      task->shared_signals->actions[sig].mask = 0;
      spin_unlock(&task->shared_signals->lock);
    }
  }

  task->sig_pending_mask &= ~sig_bit(sig);
  if (task->sig_pending_mask == 0)
    task->pending_signal = 0;
  task->sig_inflight = sig;

  frame->user_rip = act->handler;
  frame->user_rsp = frame_addr;
  frame->arg1 = (uint64_t)sig;
  frame->arg2 = frame_addr + __builtin_offsetof(struct linux_rt_sigframe, info);
  frame->arg3 = frame_addr + __builtin_offsetof(struct linux_rt_sigframe, uc);
  frame->number = 0;
  frame->user_rflags &= ~(1ULL << 12); /* clear DF, tidy flags */
  frame->user_rflags |= 0x202;
  return true;
}

void task_deliver_signals_syscall(void *frame_ptr) {
  struct syscall_frame_layout *frame = frame_ptr;
  struct task *current = current_task_local();
  struct task_sigaction act;
  int sig;

  if (frame == NULL || current == NULL || !current->is_user)
    return;
  if (current->sig_inflight != 0)
    return;

  for (;;) {
    memset(&act, 0, sizeof(act));
    sig = select_deliverable_signal(current, &act);
    if (sig == 0)
      return;
    if (sig < 0) {
      current->pending_signal = 0;
      task_exit(-sig);
    }

    if (act.restorer == 0) {
      /*
       * No restorer: cannot safely return from handler. Fall back to
       * default action to avoid jumping back to undefined user code.
       */
      if (sig_default_terminate(sig) == 1)
        task_exit(sig);
      current->sig_pending_mask &= ~sig_bit(sig);
      continue;
    }

    if (!build_signal_frame(frame, current, sig, &act)) {
      /* Bad user stack/frame: terminate with SIGSEGV-like failure. */
      task_exit(SIGSEGV);
    }
    return;
  }
}

int task_rt_sigreturn(void *frame_ptr) {
  struct syscall_frame_layout *frame = frame_ptr;
  struct task *current = current_task_local();
  struct linux_rt_sigframe kframe __attribute__((aligned(16)));
  uint64_t frame_addr;

  if (frame == NULL || current == NULL || !current->is_user)
    return -EINVAL;

  /*
   * Handler returned via `ret`, popping pretcode. RSP now points just after
   * pretcode, so the frame base is RSP - 8.
   */
  if (frame->user_rsp < 8)
    return -EFAULT;
  frame_addr = frame->user_rsp - 8;
  if (frame_addr < 4096)
    return -EFAULT;
  if (!copy_from_user(&kframe, (const void *)frame_addr, sizeof(kframe)))
    return -EFAULT;

  frame->user_rip = kframe.uc.uc_mcontext.rip;
  frame->user_rsp = kframe.uc.uc_mcontext.rsp;
  frame->user_rflags = (kframe.uc.uc_mcontext.eflags | 0x202) & ~0x3f0000ULL;
  frame->number = kframe.uc.uc_mcontext.rax;
  frame->arg1 = kframe.uc.uc_mcontext.rdi;
  frame->arg2 = kframe.uc.uc_mcontext.rsi;
  frame->arg3 = kframe.uc.uc_mcontext.rdx;
  frame->arg4 = kframe.uc.uc_mcontext.r10;
  frame->arg5 = kframe.uc.uc_mcontext.r8;
  frame->arg6 = kframe.uc.uc_mcontext.r9;
  frame->rbx = kframe.uc.uc_mcontext.rbx;
  frame->rbp = kframe.uc.uc_mcontext.rbp;
  frame->r12 = kframe.uc.uc_mcontext.r12;
  frame->r13 = kframe.uc.uc_mcontext.r13;
  frame->r14 = kframe.uc.uc_mcontext.r14;
  frame->r15 = kframe.uc.uc_mcontext.r15;

  current->sig_blocked =
      kframe.uc.uc_sigmask[0] & ~(sig_bit(SIGKILL) | sig_bit(SIGSTOP));
  current->sig_inflight = 0;

  restore_fpu_current((const uint8_t *)&kframe.fpstate);
  memcpy(current->fpu_state, &kframe.fpstate, sizeof(current->fpu_state));
  return 0;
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

static void sched_free_task_memory(struct task *task) {
  if (task == NULL || task->is_idle || task == &boot_task)
    return;
  task_free_kernel_stack(task);
  kfree(task);
}

static void sched_try_free_reaped(struct task *task) {
  uint64_t flags;

  if (task == NULL || task->is_idle || task == &boot_task)
    return;

  flags = spin_lock_irqsave(&reap_lock);
  if (task->detached && !task->needs_free &&
      __atomic_load_n(&task->on_cpu, __ATOMIC_ACQUIRE) < 0) {
    task->needs_free = true;
    spin_unlock_irqrestore(&reap_lock, flags);
    sched_free_task_memory(task);
    return;
  }
  spin_unlock_irqrestore(&reap_lock, flags);
}

static void task_reap(struct task *task) {
  bool free_now = false;

  if (task == NULL)
    return;

  task_detach_locked(task);
  if (!task->is_thread && task->proc != NULL)
    cgroup_detach_task(task->proc->cgroup);
  task_release_resources(task);

  {
    uint64_t flags = spin_lock_irqsave(&reap_lock);
    task->detached = true;
    if (__atomic_load_n(&task->on_cpu, __ATOMIC_ACQUIRE) < 0 &&
        !task->needs_free) {
      task->needs_free = true;
      free_now = true;
    }
    spin_unlock_irqrestore(&reap_lock, flags);
  }

  if (free_now)
    sched_free_task_memory(task);
}

int task_wait4(int pid, int *status, int options) {
  for (;;) {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    struct task *child = all_tasks;
    struct task *current = current_task_local();
    uint32_t current_pgid = current->proc != NULL ? current->proc->pgid : 0;
    bool has_child = false;

    while (child != NULL) {
      struct task *next = child->all_next;

      if (child->parent == current && !child->is_thread &&
          child->proc != NULL) {
        int child_pid = (int)(child->proc->vpid != 0 ? child->proc->vpid
                                                     : child->proc->tgid);
        uint32_t child_pgid = child->proc->pgid;
        bool match = false;

        if (pid == -1)
          match = true;
        else if (pid == 0)
          match = child_pgid == current_pgid;
        else if (pid < -1)
          match = child_pgid == (uint32_t)(-pid);
        else
          match = child_pid == pid;

        if (match) {
          has_child = true;
          if (child->state == TASK_ZOMBIE) {
            if (status != NULL)
              *status = child->exit_status;
            task_reap(child);
            spin_unlock_irqrestore(&sched_lock, flags);
            return child_pid;
          }
          if ((options & 2 /* WUNTRACED */) != 0 &&
              child->proc->stop_report_pending) {
            int sig = child->proc->stop_signal;
            child->proc->stop_report_pending = false;
            if (status != NULL)
              *status = ((sig & 0xff) << 8) | 0x7f;
            spin_unlock_irqrestore(&sched_lock, flags);
            return child_pid;
          }
          if ((options & 8 /* WCONTINUED */) != 0 &&
              child->proc->continue_report_pending) {
            child->proc->continue_report_pending = false;
            if (status != NULL)
              *status = 0xffff;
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

    {
      int wr = wait_queue_wait(&child_wait_queue, true, 0);
      if (wr == -EINTR)
        return -EINTR;
    }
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

    wake_task_locked(task);
    if (task->state != TASK_BLOCKED)
      return;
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
  spin_unlock_irqrestore(&queue->lock, flags);
  while (list != NULL) {
    struct task *next = list->wait_next;

    list->wait_next = NULL;
    list->waiting_on = NULL;
    wake_task_locked(list);
    list = next;
  }
}

int wait_queue_wait(struct wait_queue *queue, bool interruptible,
                    uint64_t deadline_ticks) {
  struct task *current = current_task_local();
  uint64_t flags;
  uint64_t sflags;
  struct run_queue *rq;

  if (queue == NULL || current == NULL)
    return -EINVAL;

  if (interruptible && current->pending_signal != 0)
    return -EINTR;

  flags = spin_lock_irqsave(&queue->lock);
  rq = rq_local();
  sflags = spin_lock_irqsave(&rq->lock);

  current->wait_timed_out = false;
  current->wait_interrupted = false;
  current->wake_tick = deadline_ticks;
  wait_queue_enqueue_locked(queue, current);
  current->state = TASK_BLOCKED;
  spin_unlock_irqrestore(&queue->lock, flags);
  /* Hold the local runqueue lock until we switch away so a wake cannot
   * enqueue us while we are still running on this CPU. */
  schedule_locked(sflags, rq);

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
                         uint64_t flags, struct run_queue *rq) {
  struct cpu_local *cpu = cpu_local();
  int cpu_index = cpu != NULL ? (int)cpu->cpu_index : 0;

  next->state = TASK_RUNNING;
  __atomic_store_n(&next->on_cpu, cpu_index, __ATOMIC_RELEASE);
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
  if (cpu != NULL)
    cpu->switch_prev = previous;
  context_switch(&previous->rsp, next->rsp);
  {
    struct cpu_local *cur_cpu = cpu_local();
    struct task *dead = cur_cpu != NULL ? cur_cpu->switch_prev : NULL;

    spin_unlock(&rq->lock);
    cpu_restore_flags(flags);
    if (dead != NULL && dead != current_task_local()) {
      __atomic_store_n(&dead->on_cpu, -1, __ATOMIC_RELEASE);
      sched_try_free_reaped(dead);
    }
  }
}

static void schedule_locked(uint64_t flags, struct run_queue *rq) {
  struct task *previous = current_task_local();
  struct task *next = NULL;
  uint32_t me = cpu_current_index();

  for (;;) {
    next = rq_dequeue_locked(rq);
    if (next == NULL)
      break;
    if (next->state == TASK_STOPPED || next->state == TASK_ZOMBIE)
      continue;
    break;
  }

  if (next == NULL) {
    /*
     * No local runnable task. Load is balanced at wake/enqueue time.
     * Cross-CPU stealing would need lock ordering; keep this simple.
     */
  }

  if (next == NULL) {
    struct cpu_local *cpu = cpu_local();

    if (previous->state == TASK_RUNNING && !previous->is_idle) {
      spin_unlock_irqrestore(&rq->lock, flags);
      return;
    }
    if (cpu != NULL && cpu->idle_task != NULL && previous != cpu->idle_task)
      next = cpu->idle_task;
    else {
      spin_unlock_irqrestore(&rq->lock, flags);
      return;
    }
  }

  if (next == previous) {
    next->state = TASK_RUNNING;
    spin_unlock_irqrestore(&rq->lock, flags);
    return;
  }

  if (previous->state == TASK_RUNNING && !previous->is_idle) {
    previous->state = TASK_READY;
    previous->run_cpu = (int)me;
    rq_enqueue_locked(rq, previous);
  }

  rq->switches++;
  sched_switch(previous, next, flags, rq);
}

void schedule(void) {
  struct run_queue *rq = rq_local();
  uint64_t flags;
  trace_point(TRACE_SCHED, 2,
              cpu_local() != NULL ? (uint64_t)cpu_local()->cpu_index : 0, 0);
  flags = spin_lock_irqsave(&rq->lock);
  schedule_locked(flags, rq);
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
  struct run_queue *rq;
  uint64_t flags;
  uint32_t cpu;

  if (task == NULL)
    return;

  cpu = task->run_cpu >= 0 ? (uint32_t)task->run_cpu : rq_pick_cpu();
  if (cpu >= MAX_CPUS)
    cpu = rq_pick_cpu();
  rq = rq_for_cpu(cpu);
  flags = spin_lock_irqsave(&rq->lock);
  if (task->state != TASK_BLOCKED) {
    spin_unlock_irqrestore(&rq->lock, flags);
    return;
  }
  task->state = TASK_READY;
  task->run_cpu = (int)cpu;
  rq_enqueue_locked(rq, task);
  rq->wakeups++;
  spin_unlock_irqrestore(&rq->lock, flags);
  if (cpu_online_count() > 1 && cpu != cpu_current_index()) {
    struct cpu_local *target = cpu_by_index(cpu);
    if (target != NULL)
      ipi_send(target->lapic_id, IPI_RESCHEDULE_VECTOR);
  }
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

static void task_deliver_pending_default(void) {
  struct task *current = current_task_local();
  uint64_t pending;
  int sig;

  if (current == NULL)
    return;

  pending = current->sig_pending_mask & ~current->sig_blocked;
  for (sig = 1; sig < ATTO_NSIG; sig++) {
    uint64_t bit = sig_bit(sig);
    struct task_sigaction act;

    if ((pending & bit) == 0)
      continue;
    if (sig == SIGKILL) {
      current->sig_pending_mask &= ~bit;
      current->pending_signal = 0;
      task_exit(sig);
    }
    act = task_signal_action(current, sig);
    if (act.handler == SIG_DFL) {
      if (sig_default_terminate(sig) == 1) {
        current->sig_pending_mask &= ~bit;
        current->pending_signal = 0;
        task_exit(sig);
      }
      /* ignore/stop default: clear */
      current->sig_pending_mask &= ~bit;
      if (current->sig_pending_mask == 0)
        current->pending_signal = 0;
    }
    /* User handler: delivered at syscall/exception return. */
  }
}

void sched_tick(void) {
  struct task *current = current_task_local();

  if (current == NULL)
    return;

  if (current->proc != NULL) {
    uint64_t limit = current->proc->rlimits[RLIMIT_CPU].rlim_cur;

    if (limit != RLIM_INFINITY) {
      current->proc->cpu_ticks++;
      if (current->proc->cpu_ticks >= limit * (uint64_t)LAPIC_TIMER_HZ) {
        current->pending_signal = SIGKILL;
        current->sig_pending_mask |= sig_bit(SIGKILL);
      }
    }
    cgroup_charge_cpu(current->proc->cgroup, 1);
    if (cgroup_cpu_exceeded(current->proc->cgroup)) {
      current->pending_signal = SIGKILL;
      current->sig_pending_mask |= sig_bit(SIGKILL);
      current->proc->group_exited = true;
      current->proc->exit_status = 137;
    }
  }

  if (current->pending_signal != 0 || current->sig_pending_mask != 0)
    task_deliver_pending_default();

  {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    wake_timeouts_locked(lapic_timer_ticks());
    spin_unlock_irqrestore(&sched_lock, flags);
  }

  if (current->proc != NULL && current->proc->group_exited) {
    if (current->is_thread)
      task_exit_thread(current->proc->exit_status);
    else
      task_exit_group(current->proc->exit_status);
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
  uintptr_t frame_offset;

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

  frame_offset = (uintptr_t)stack + TASK_STACK_PAGES * ATTO_PAGE_SIZE -
                 (uintptr_t)stack_pointer;

  task->state = TASK_READY;
  task->quantum = quantum != 0 ? quantum : TASK_DEFAULT_QUANTUM;
  task->on_cpu = -1;
  task->run_cpu = -1;
  task->detached = false;
  task->needs_free = false;
  task->cr3 = paging_kernel_cr3();
  copy_name(task->name, name, sizeof(task->name));
  task->wait_next = NULL;
  task->waiting_on = NULL;
  task->wake_tick = 0;
  task->wait_timed_out = false;
  task->wait_interrupted = false;
  fpu_init_task_state(task);

  if (!kstack_map(task, stack_phys)) {
    phys_free_pages(stack_phys, TASK_STACK_PAGES);
    kfree(task);
    return NULL;
  }
  task->rsp = task->stack_top - frame_offset;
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
    task_free_kernel_stack(task);
    kfree(task);
    return NULL;
  }
  task->shared_signals = task_signals_alloc();
  task->proc = task_proc_alloc(0);
  task->mm = task_mm_alloc(task->cr3);
  if (task->shared_signals == NULL || task->proc == NULL || task->mm == NULL) {
    task_release_resources(task);
    task_free_kernel_stack(task);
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
  task->proc->pgid = task->pid;
  task->proc->sid = task->pid;
  task->proc->vpid = pid_ns_alloc_pid(task->proc->pid_ns);
  cgroup_attach_task(task->proc->cgroup);
  /* First user process gets the controlling console. */
  {
    uint64_t tflags = spin_lock_irqsave(&tty_lock);
    if (tty_sid == 0) {
      tty_sid = task->pid;
      tty_fg_pgid = task->pid;
    }
    spin_unlock_irqrestore(&tty_lock, tflags);
  }
  task->user_context.rip = entry;
  task->user_context.rsp = stack;
  task->user_context.rflags = 0x202;
  task->user_context.rax = 0;
  sched_enqueue(task);
  return task;
}

struct task *task_fork_current(uint64_t cr3, const struct user_context *context,
                               uint64_t clone_flags) {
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
    task_free_kernel_stack(child);
    kfree(child);
    return NULL;
  }
  if (current->mm != NULL && vma_clone_mm(child->mm, current->mm) < 0) {
    task_release_resources(child);
    task_free_kernel_stack(child);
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
  if (current->proc != NULL) {
    child->proc->pgid = current->proc->pgid;
    child->proc->sid = current->proc->sid;
    child->proc->cap_effective = current->proc->cap_effective;
    child->proc->cap_permitted = current->proc->cap_permitted;
    child->proc->cap_inheritable = current->proc->cap_inheritable;
    child->proc->brk_base = current->proc->brk_base;
    child->proc->brk = current->proc->brk;
    child->proc->mmap_next = current->proc->mmap_next;
    memcpy(child->proc->rlimits, current->proc->rlimits,
           sizeof(child->proc->rlimits));
    /* inherit namespaces by default */
    pid_ns_put(child->proc->pid_ns);
    child->proc->pid_ns = pid_ns_get(current->proc->pid_ns);
    mnt_ns_put(child->proc->mnt_ns);
    child->proc->mnt_ns = mnt_ns_get(current->proc->mnt_ns);
    uts_ns_put(child->proc->uts_ns);
    child->proc->uts_ns = uts_ns_get(current->proc->uts_ns);
    ipc_ns_put(child->proc->ipc_ns);
    child->proc->ipc_ns = ipc_ns_get(current->proc->ipc_ns);
    cgroup_put(child->proc->cgroup);
    child->proc->cgroup = cgroup_get(current->proc->cgroup);
  } else {
    child->proc->pgid = child->pid;
    child->proc->sid = child->pid;
    child->proc->cap_effective = 0;
    child->proc->cap_permitted = 0;
    child->proc->cap_inheritable = 0;
  }
  if ((clone_flags & CLONE_NEWNS) != 0 && child->proc->mnt_ns != NULL) {
    struct mnt_ns *ns = mnt_ns_copy(child->proc->mnt_ns);
    if (ns == NULL) {
      task_release_resources(child);
      task_free_kernel_stack(child);
      kfree(child);
      return NULL;
    }
    mnt_ns_put(child->proc->mnt_ns);
    child->proc->mnt_ns = ns;
  }
  if ((clone_flags & CLONE_NEWUTS) != 0 && child->proc->uts_ns != NULL) {
    struct uts_ns *ns = uts_ns_copy(child->proc->uts_ns);
    if (ns == NULL) {
      task_release_resources(child);
      task_free_kernel_stack(child);
      kfree(child);
      return NULL;
    }
    uts_ns_put(child->proc->uts_ns);
    child->proc->uts_ns = ns;
  }
  if ((clone_flags & CLONE_NEWIPC) != 0) {
    struct ipc_ns *ns = ipc_ns_new();
    if (ns == NULL) {
      task_release_resources(child);
      task_free_kernel_stack(child);
      kfree(child);
      return NULL;
    }
    ipc_ns_put(child->proc->ipc_ns);
    child->proc->ipc_ns = ns;
  }
  if ((clone_flags & CLONE_NEWPID) != 0) {
    struct pid_ns *ns = pid_ns_new(child->proc->pid_ns);
    if (ns == NULL) {
      task_release_resources(child);
      task_free_kernel_stack(child);
      kfree(child);
      return NULL;
    }
    pid_ns_put(child->proc->pid_ns);
    child->proc->pid_ns = ns;
  }
  child->proc->vpid = pid_ns_alloc_pid(child->proc->pid_ns);
  if (child->proc->vpid == 1 && child->proc->pid_ns != pid_ns_root()) {
    /* PID namespace init: no parent in this namespace. */
    child->proc->pgid = 1;
    child->proc->sid = 1;
  }
  copy_name(child->proc->cwd,
            current->proc != NULL ? current->proc->cwd : current->cwd,
            sizeof(child->proc->cwd));
  child->parent = current;
  child->fs_base = current->fs_base;
  child->sig_blocked = current->sig_blocked;
  child->sig_pending_mask = 0;
  child->sig_saved_blocked = 0;
  child->sig_inflight = 0;
  child->sig_pending_code = 0;
  child->sig_pending_pid = 0;
  child->sig_pending_uid = 0;
  fpu_save(current);
  memcpy(child->fpu_state, current->fpu_state, sizeof(child->fpu_state));
  cgroup_attach_task(child->proc->cgroup);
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
  thread->sig_blocked = current->sig_blocked;
  thread->sig_pending_mask = 0;
  thread->sig_saved_blocked = 0;
  thread->sig_inflight = 0;
  thread->sig_pending_code = 0;
  thread->sig_pending_pid = 0;
  thread->sig_pending_uid = 0;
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

  if ((flags & 0x01000000ULL) != 0 && ctid != 0) { /* CLONE_CHILD_SETTID */
    if (ctid >= USER_ADDRESS_LIMIT ||
        sizeof(uint32_t) > USER_ADDRESS_LIMIT - ctid) {
      /* invalid user pointer: ignore like Linux would fault, but keep safe */
    } else {
      cpu_stac();
      *(uint32_t *)(uintptr_t)ctid = thread->tid;
      cpu_clac();
    }
  }
  if ((flags & 0x00100000ULL) != 0 && ptid != 0) { /* CLONE_PARENT_SETTID */
    if (ptid >= USER_ADDRESS_LIMIT ||
        sizeof(uint32_t) > USER_ADDRESS_LIMIT - ptid) {
      /* invalid user pointer: ignore */
    } else {
      cpu_stac();
      *(uint32_t *)(uintptr_t)ptid = thread->tid;
      cpu_clac();
    }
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
  struct cpu_local *cpu = cpu_local();
  struct task *dead = cpu != NULL ? cpu->switch_prev : NULL;
  struct run_queue *rq = rq_local();

  spin_unlock(&rq->lock);
  cpu_enable_interrupts();
  if (dead != NULL && dead != task) {
    __atomic_store_n(&dead->on_cpu, -1, __ATOMIC_RELEASE);
    sched_try_free_reaped(dead);
  }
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

void sched_check_stack_guard(void) {
  struct task *task = current_task_local();
  uint64_t guard_va;
  uint64_t first_stack_va;
  uint64_t phys;

  if (task == NULL || task->stack_virt == 0) {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    for (struct task *it = all_tasks; it != NULL; it = it->all_next) {
      if (it->stack_virt != 0) {
        task = it;
        break;
      }
    }
    spin_unlock_irqrestore(&sched_lock, flags);
  }

  if (task == NULL || task->stack_virt == 0) {
    printk("atto: kstack guard self-check skipped (no mapped stack)\n");
    return;
  }

  guard_va = task->stack_virt;
  first_stack_va = task->stack_virt + KSTACK_GUARD_PAGES * ATTO_PAGE_SIZE;
  if (paging_virt_to_phys(guard_va) != 0)
    panic("kstack guard page is mapped guard=%p", (void *)guard_va);
  phys = paging_virt_to_phys(first_stack_va);
  if (phys == 0)
    panic("kstack first page is not mapped va=%p", (void *)first_stack_va);
  if (phys != task->stack_phys)
    panic("kstack mapping mismatch phys=%p expected=%p", (void *)phys,
          (void *)task->stack_phys);
  if (paging_virt_to_phys(task->stack_top - ATTO_PAGE_SIZE) == 0)
    panic("kstack top page is not mapped");

  printk("atto: kstack guard ok guard=%p stack=%p top=%p\n", (void *)guard_va,
         (void *)first_stack_va, (void *)task->stack_top);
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
      uint32_t cpu;
      struct run_queue *trq;
      uint64_t rqf;

      *link = task->futex_next;
      task->futex_next = NULL;
      task->futex_uaddr = NULL;
      task->futex_mm = NULL;
      cpu = task->run_cpu >= 0 ? (uint32_t)task->run_cpu : rq_pick_cpu();
      if (cpu >= MAX_CPUS)
        cpu = rq_pick_cpu();
      trq = rq_for_cpu(cpu);
      rqf = spin_lock_irqsave(&trq->lock);
      task->state = TASK_READY;
      task->run_cpu = (int)cpu;
      rq_enqueue_locked(trq, task);
      trq->wakeups++;
      spin_unlock_irqrestore(&trq->lock, rqf);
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
  uint64_t rq_flags;
  struct run_queue *rq;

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
  rq = rq_local();
  rq_flags = spin_lock_irqsave(&rq->lock);
  current->state = TASK_BLOCKED;
  spin_unlock(&sched_lock);
  /* Hold the local runqueue lock until we switch away. */
  schedule_locked(rq_flags, rq);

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

  if (current->clear_child_tid != NULL) {
    uintptr_t tidp = (uintptr_t)current->clear_child_tid;
    uint32_t woke = 0;

    if (tidp < USER_ADDRESS_LIMIT &&
        sizeof(uint32_t) <= USER_ADDRESS_LIMIT - tidp) {
      cpu_stac();
      *current->clear_child_tid = 0;
      cpu_clac();

      flags = spin_lock_irqsave(&sched_lock);
      wake_futex_locked(current->mm, current->clear_child_tid, 1, &woke);
      spin_unlock_irqrestore(&sched_lock, flags);
      (void)woke;
    }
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
