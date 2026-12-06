/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <atto/compiler.h>

struct task;

void sched_init(void);
struct task *task_create(const char *name, void (*entry)(void *), void *arg,
                         unsigned int quantum);
struct task *task_create_user(const char *name, uint64_t cr3, uint64_t entry,
                              uint64_t stack, unsigned int quantum);
void sched_enqueue(struct task *task);
void task_set_current_cr3(uint64_t cr3);
void sched_tick(void);
void schedule(void);
ATTO_NORETURN void task_exit(void);
