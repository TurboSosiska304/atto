/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/compiler.h>
#include <atto/rlimit.h>
#include <atto/user_arch.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct task;
struct file;
struct wait_queue;

#define TASK_MAX_FDS 16

#define FUTEX_WAIT 0
#define FUTEX_WAKE 1

void sched_init(void);
void sched_init_ap(void);
void sched_check_stack_guard(void);
void sched_ap_entry(void *cpu);
struct task *task_create(const char *name, void (*entry)(void *), void *arg,
                         unsigned int quantum);
struct task *task_create_user(const char *name, uint64_t cr3, uint64_t entry,
                              uint64_t stack, unsigned int quantum);
struct task *task_fork_current(uint64_t cr3, const struct user_context *context,
                               uint64_t clone_flags);
struct task *task_clone_current(uint64_t flags, uint64_t user_stack,
                                uint64_t ptid, uint64_t ctid, uint64_t tls,
                                const struct user_context *context);
int task_unshare(uint64_t flags);
int task_setns(int fd, int nstype);
int task_current_cgroup_can_fork(void);
struct cgroup;
struct cgroup *task_current_cgroup(void);
int task_cgroup_join(uint32_t id);
int task_cgroup_set(uint32_t id, const char *key, uint64_t value);
int task_cgroup_new(uint32_t *id_out);
int task_cgroup_kill(uint32_t id);
int task_current_cgroup_charge_mem(uint64_t bytes);
void task_current_cgroup_uncharge_mem(uint64_t bytes);
void task_set_init(struct task *task);
bool task_current_is_init(void);

void sched_enqueue(struct task *task);
void sched_tick(void);
void schedule(void);
uint64_t sched_ticks(void);
int sched_sleep_until(uint64_t deadline_ticks);

void task_set_current_cr3(uint64_t cr3);
uint64_t task_current_cr3(void);
struct task_mm *task_current_mm(void);
uint32_t task_current_pid(void);
uint32_t task_current_tid(void);
uint32_t task_current_uid(void);
uint32_t task_current_gid(void);
uint64_t task_current_cap_effective(void);
uint64_t task_current_cap_permitted(void);
uint64_t task_current_cap_inheritable(void);
bool task_current_has_cap(unsigned int cap);
void task_current_get_caps(uint64_t *effective, uint64_t *permitted,
                           uint64_t *inheritable);
int task_current_set_caps(uint64_t effective, uint64_t permitted,
                          uint64_t inheritable);
void task_exec_apply_caps(uint64_t effective, uint64_t permitted,
                          uint64_t inheritable);
int task_rlimit_get(int resource, struct atto_rlimit *out);
int task_rlimit_set(int resource, const struct atto_rlimit *lim);
uint64_t task_rlimit_cur(int resource);
int task_rlimit_count_proc(void);
int task_current_setgid(uint32_t gid);
uint32_t task_pid(const struct task *task);
uint32_t task_tid(const struct task *task);

/** Snapshot of a task for /proc, decoupled from the private struct task. */
struct task_info {
  uint32_t pid;
  uint32_t ppid;
  uint32_t uid;
  uint32_t gid;
  int state;
  bool is_user;
  uint64_t ticks;
  char name[32];
  uint32_t ns_pid;
  uint32_t ns_mnt;
  uint32_t ns_uts;
  uint32_t ns_ipc;
  uint32_t vpid;
};

/** Copy up to \p max live tasks, newest first. \returns the count. */
size_t task_collect_info(struct task_info *out, size_t max);

struct sched_cpu_stats {
  uint32_t cpu;
  uint32_t depth;
  uint64_t switches;
  uint64_t wakeups;
  uint64_t migrations;
};

size_t sched_cpu_stats(struct sched_cpu_stats *out, size_t max);

struct sched_lock_stat {
  const char *name;
  uint64_t acquisitions;
  uint64_t contentions;
};

size_t sched_lock_stats(struct sched_lock_stat *out, size_t max);
/** Look up one task by pid. \returns false when it does not exist. */
bool task_info_by_pid(uint32_t pid, struct task_info *out);
/** Human-readable state name for \p state ("running", "blocked", ...). */
const char *task_state_name(int state);
const char *task_current_cwd(void);
const char *task_current_name(void);
void task_set_cwd(const char *path);
int task_current_setuid(uint32_t uid);
uint64_t task_current_fs_base(void);
void task_set_fs_base(uint64_t base);

int task_wait_for_child(int *status);
int task_wait4(int pid, int *status, int options);
uint32_t task_current_ppid(void);
uint32_t task_current_pgid(void);
uint32_t task_current_sid(void);
int task_setpgid(uint32_t pid, uint32_t pgid);
int task_getpgid(uint32_t pid, uint32_t *pgid);
int task_setsid(void);
int task_getsid(uint32_t pid, uint32_t *sid);
int task_set_foreground_pgrp(uint32_t pgid);
uint32_t task_get_foreground_pgrp(void);
bool task_current_in_foreground(void);
bool task_current_is_stopped(void);
void task_park_if_stopped(void);
int task_signal_pgrp(uint32_t pgid, int sig, int code, uint32_t sender_pid);
int task_tty_check_read(void);
int task_tty_check_write(bool may_stop);
void task_tty_handle_ctrl_z(void);
int task_current_set_tid_address(uint32_t *tidptr);
uint64_t task_current_brk(void);
uint64_t task_set_current_brk(uint64_t brk);
uint64_t task_current_mmap_next(void);
void task_set_current_mmap_next(uint64_t next);
struct file *task_get_file(int fd);
int task_alloc_file(struct file *file);
int task_close_file(int fd);
int task_dup_file(int oldfd);
int task_dup2_file(int oldfd, int newfd);
int task_dup_min(int oldfd, int minfd);
int task_send_signal(int pid, int sig);
int64_t task_set_signal_handler(int sig, uint64_t handler);
int task_sigaction(int sig, uint64_t handler, uint64_t flags, uint64_t restorer,
                   uint64_t mask, uint64_t *old_handler, uint64_t *old_flags,
                   uint64_t *old_restorer, uint64_t *old_mask);
int task_sigprocmask(int how, uint64_t set, uint64_t *oldset);
uint64_t task_sigpending_mask(void);
int task_signal_send(int pid, int sig, int code, uint32_t sender_pid);
int task_tgkill(int tgid, int tid, int sig);
int task_rt_sigreturn(void *frame);
void task_deliver_signals_syscall(void *frame);
int64_t task_futex_wait(uint32_t *uaddr, uint32_t expected);
int64_t task_futex_wake(uint32_t *uaddr, uint32_t count);

ATTO_NORETURN void task_exit(int status);
ATTO_NORETURN void task_exit_group(int status);
ATTO_NORETURN void task_exit_thread(int status);
