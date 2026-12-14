/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/cgroup.h>
#include <atto/errno.h>
#include <atto/slab.h>
#include <atto/spinlock.h>
#include <atto/string.h>

#define CGROUP_MAX 32

struct cgroup {
  uint32_t id;
  uint32_t refs;
  uint64_t pids_max;
  uint64_t mem_max;
  uint64_t cpu_max;
  uint64_t mem_used;
  uint64_t cpu_used;
  uint32_t pids_cur;
  struct spinlock lock;
  bool used;
};

static struct cgroup cgroups[CGROUP_MAX];
static struct spinlock cgroups_lock = SPINLOCK_INIT("cgroups");
static uint32_t next_cgroup_id = 1;

void cgroup_init(void) {
  uint64_t flags = spin_lock_irqsave(&cgroups_lock);
  for (int i = 0; i < CGROUP_MAX; i++) {
    memset(&cgroups[i], 0, sizeof(cgroups[i]));
    spinlock_init(&cgroups[i].lock, "cg");
  }
  cgroups[0].used = true;
  cgroups[0].id = next_cgroup_id++;
  cgroups[0].refs = 1;
  cgroups[0].pids_max = UINT64_MAX;
  cgroups[0].mem_max = UINT64_MAX;
  cgroups[0].cpu_max = UINT64_MAX;
  spin_unlock_irqrestore(&cgroups_lock, flags);
}

struct cgroup *cgroup_root(void) {
  return &cgroups[0];
}

struct cgroup *cgroup_get(struct cgroup *cg) {
  if (cg == NULL)
    return NULL;
  __atomic_fetch_add(&cg->refs, 1, __ATOMIC_ACQ_REL);
  return cg;
}

void cgroup_put(struct cgroup *cg) {
  if (cg == NULL || cg == &cgroups[0])
    return;
  __atomic_fetch_sub(&cg->refs, 1, __ATOMIC_ACQ_REL);
}

struct cgroup *cgroup_create(void) {
  uint64_t flags = spin_lock_irqsave(&cgroups_lock);
  for (int i = 1; i < CGROUP_MAX; i++) {
    if (!cgroups[i].used) {
      memset(&cgroups[i], 0, sizeof(cgroups[i]));
      spinlock_init(&cgroups[i].lock, "cg");
      cgroups[i].used = true;
      cgroups[i].id = next_cgroup_id++;
      cgroups[i].refs = 1;
      cgroups[i].pids_max = UINT64_MAX;
      cgroups[i].mem_max = UINT64_MAX;
      cgroups[i].cpu_max = UINT64_MAX;
      spin_unlock_irqrestore(&cgroups_lock, flags);
      return &cgroups[i];
    }
  }
  spin_unlock_irqrestore(&cgroups_lock, flags);
  return NULL;
}

struct cgroup *cgroup_find(uint32_t id) {
  uint64_t flags = spin_lock_irqsave(&cgroups_lock);
  for (int i = 0; i < CGROUP_MAX; i++) {
    if (cgroups[i].used && cgroups[i].id == id) {
      __atomic_fetch_add(&cgroups[i].refs, 1, __ATOMIC_ACQ_REL);
      spin_unlock_irqrestore(&cgroups_lock, flags);
      return &cgroups[i];
    }
  }
  spin_unlock_irqrestore(&cgroups_lock, flags);
  return NULL;
}

int cgroup_set_pids_max(struct cgroup *cg, uint64_t max) {
  if (cg == NULL)
    return -EINVAL;
  __atomic_store_n(&cg->pids_max, max, __ATOMIC_RELEASE);
  return 0;
}
int cgroup_set_mem_max(struct cgroup *cg, uint64_t max) {
  if (cg == NULL)
    return -EINVAL;
  __atomic_store_n(&cg->mem_max, max, __ATOMIC_RELEASE);
  return 0;
}
int cgroup_set_cpu_max(struct cgroup *cg, uint64_t max_ticks) {
  if (cg == NULL)
    return -EINVAL;
  __atomic_store_n(&cg->cpu_max, max_ticks, __ATOMIC_RELEASE);
  return 0;
}

uint64_t cgroup_pids_max(struct cgroup *cg) {
  return cg ? __atomic_load_n(&cg->pids_max, __ATOMIC_ACQUIRE) : UINT64_MAX;
}
uint64_t cgroup_mem_max(struct cgroup *cg) {
  return cg ? __atomic_load_n(&cg->mem_max, __ATOMIC_ACQUIRE) : UINT64_MAX;
}
uint64_t cgroup_cpu_max(struct cgroup *cg) {
  return cg ? __atomic_load_n(&cg->cpu_max, __ATOMIC_ACQUIRE) : UINT64_MAX;
}
uint64_t cgroup_mem_used(struct cgroup *cg) {
  return cg ? __atomic_load_n(&cg->mem_used, __ATOMIC_ACQUIRE) : 0;
}
uint64_t cgroup_cpu_used(struct cgroup *cg) {
  return cg ? __atomic_load_n(&cg->cpu_used, __ATOMIC_ACQUIRE) : 0;
}
uint32_t cgroup_pids_cur(struct cgroup *cg) {
  return cg ? __atomic_load_n(&cg->pids_cur, __ATOMIC_ACQUIRE) : 0;
}
uint32_t cgroup_id(struct cgroup *cg) {
  return cg ? cg->id : 0;
}

int cgroup_can_fork(struct cgroup *cg) {
  uint64_t max;
  uint32_t cur;
  if (cg == NULL)
    return 0;
  max = cgroup_pids_max(cg);
  cur = __atomic_load_n(&cg->pids_cur, __ATOMIC_ACQUIRE);
  if (max != UINT64_MAX && (uint64_t)cur >= max)
    return -EAGAIN;
  return 0;
}

void cgroup_attach_task(struct cgroup *cg) {
  if (cg == NULL)
    return;
  __atomic_fetch_add(&cg->pids_cur, 1, __ATOMIC_ACQ_REL);
}

void cgroup_detach_task(struct cgroup *cg) {
  if (cg == NULL)
    return;
  __atomic_fetch_sub(&cg->pids_cur, 1, __ATOMIC_ACQ_REL);
}

int cgroup_charge_mem(struct cgroup *cg, uint64_t bytes) {
  uint64_t max;
  uint64_t used;
  if (cg == NULL)
    return 0;
  max = cgroup_mem_max(cg);
  used = __atomic_load_n(&cg->mem_used, __ATOMIC_ACQUIRE);
  if (max != UINT64_MAX && used + bytes > max)
    return -ENOMEM;
  __atomic_fetch_add(&cg->mem_used, bytes, __ATOMIC_ACQ_REL);
  return 0;
}

void cgroup_uncharge_mem(struct cgroup *cg, uint64_t bytes) {
  uint64_t used;
  uint64_t val;
  if (cg == NULL)
    return;
  for (;;) {
    used = __atomic_load_n(&cg->mem_used, __ATOMIC_ACQUIRE);
    val = used > bytes ? used - bytes : 0;
    if (__atomic_compare_exchange_n(&cg->mem_used, &used, val, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
      return;
  }
}

void cgroup_charge_cpu(struct cgroup *cg, uint64_t ticks) {
  if (cg == NULL)
    return;
  __atomic_fetch_add(&cg->cpu_used, ticks, __ATOMIC_ACQ_REL);
}

bool cgroup_cpu_exceeded(struct cgroup *cg) {
  uint64_t max;
  if (cg == NULL)
    return false;
  max = cgroup_cpu_max(cg);
  if (max == UINT64_MAX)
    return false;
  return __atomic_load_n(&cg->cpu_used, __ATOMIC_ACQUIRE) >= max;
}
