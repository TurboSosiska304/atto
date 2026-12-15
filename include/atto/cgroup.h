/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct cgroup;

void cgroup_init(void);
struct cgroup *cgroup_root(void);
struct cgroup *cgroup_get(struct cgroup *cg);
void cgroup_put(struct cgroup *cg);
struct cgroup *cgroup_create(void);
struct cgroup *cgroup_find(uint32_t id);

int cgroup_set_pids_max(struct cgroup *cg, uint64_t max);
int cgroup_set_mem_max(struct cgroup *cg, uint64_t max);
int cgroup_set_cpu_max(struct cgroup *cg, uint64_t max_ticks);

uint64_t cgroup_pids_max(struct cgroup *cg);
uint64_t cgroup_mem_max(struct cgroup *cg);
uint64_t cgroup_cpu_max(struct cgroup *cg);
uint64_t cgroup_mem_used(struct cgroup *cg);
uint64_t cgroup_cpu_used(struct cgroup *cg);
uint32_t cgroup_pids_cur(struct cgroup *cg);
uint32_t cgroup_id(struct cgroup *cg);

int cgroup_can_fork(struct cgroup *cg);
void cgroup_attach_task(struct cgroup *cg);
void cgroup_detach_task(struct cgroup *cg);

int cgroup_charge_mem(struct cgroup *cg, uint64_t bytes);
void cgroup_uncharge_mem(struct cgroup *cg, uint64_t bytes);
void cgroup_charge_cpu(struct cgroup *cg, uint64_t ticks);
bool cgroup_cpu_exceeded(struct cgroup *cg);
