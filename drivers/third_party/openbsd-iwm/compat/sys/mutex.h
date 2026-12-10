#pragma once
#include "../iwm_atto_compat.h"
#include <atto/spinlock.h>

struct mutex {
  struct spinlock lock;
};

#define MUTEX_ASSERT_LOCKED(m) do { (void)(m); } while (0)
#define MUTEX_ASSERT_UNLOCKED(m) do { (void)(m); } while (0)

#define mtx_init(m, ipl) do { spinlock_init(&(m)->lock, "iwm"); (void)(ipl); } while (0)
#define mtx_enter(m) spin_lock(&(m)->lock)
#define mtx_leave(m) spin_unlock(&(m)->lock)

static inline void iwm_mutex_init_compat(struct mutex *m, int ipl) {
  spinlock_init(&m->lock, "iwm");
  (void)ipl;
}

#define rwlock mutex
#define rw_init(rw, name) do { spinlock_init(&(rw)->lock, (name)); } while (0)
#define rw_enter_write(rw) spin_lock(&(rw)->lock)
#define rw_exit_write(rw) spin_unlock(&(rw)->lock)
#define rw_exit(rw) spin_unlock(&(rw)->lock)
#define rw_enter_read(rw) spin_lock(&(rw)->lock)
#define rw_exit_read(rw) spin_unlock(&(rw)->lock)
#define rw_assert_wrlock(rw) do { (void)(rw); } while (0)
#define rw_assert_anylock(rw) do { (void)(rw); } while (0)
