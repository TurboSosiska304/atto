/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdint.h>

#include <atto/compiler.h>
#include <atto/user_arch.h>

struct task;
struct vfs_node;

#define TASK_MAX_FDS 16
#define TASK_FD_READ 1
#define TASK_FD_WRITE 2

struct task_file {
  struct vfs_node *node;
  uint64_t offset;
  uint32_t flags;
};

void sched_init(void);
struct task *task_create(const char *name, void (*entry)(void *), void *arg,
                         unsigned int quantum);
struct task *task_create_user(const char *name, uint64_t cr3, uint64_t entry,
                              uint64_t stack, unsigned int quantum);
struct task *task_fork_current(uint64_t cr3,
                               const struct user_context *context);
void task_set_init(struct task *task);
bool task_current_is_init(void);

void sched_enqueue(struct task *task);
void sched_tick(void);
void schedule(void);

void task_set_current_cr3(uint64_t cr3);
uint64_t task_current_cr3(void);
uint32_t task_current_pid(void);
uint32_t task_current_uid(void);
uint32_t task_current_gid(void);
uint32_t task_pid(const struct task *task);
int task_current_setuid(uint32_t uid);

int task_wait_for_child(int *status);
struct task_file *task_get_file(int fd);
int task_alloc_file(struct vfs_node *node, uint32_t flags);
int task_close_file(int fd);

ATTO_NORETURN void task_exit(int status);
