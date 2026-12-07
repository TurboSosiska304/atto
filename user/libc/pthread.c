/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "pthread.h"

#include "atto.h"

#define PTHREAD_MAX 16
#define PTHREAD_STACK_WORDS 2048

struct pthread_tls_block {
  struct pthread_tls_block *self;
  int err;
  uint32_t tid;
  uint32_t pad;
  void *slot;
};

struct pthread_slot {
  int used;
  uint32_t tid;
  volatile uint32_t join_state;
  void *retval;
  void *(*start)(void *);
  void *arg;
  struct pthread_tls_block tls;
  unsigned long stack[PTHREAD_STACK_WORDS];
};

static struct pthread_slot slots[PTHREAD_MAX];
static struct pthread_tls_block main_tls;
static int runtime_ready;

static void pthread_runtime_init(void) {
  if (runtime_ready)
    return;

  main_tls.self = &main_tls;
  main_tls.err = 0;
  main_tls.tid = (uint32_t)getpid();
  main_tls.slot = 0;
  (void)set_fs_base((unsigned long)&main_tls);
  runtime_ready = 1;
}

static struct pthread_tls_block *current_tls(void) {
  struct pthread_tls_block *tls;

  if (!runtime_ready)
    pthread_runtime_init();

  __asm__ volatile("movq %%fs:0, %0" : "=r"(tls));
  return tls;
}

int *pthread_errno_location(void) {
  return &current_tls()->err;
}

pthread_t pthread_self(void) {
  if (!runtime_ready)
    pthread_runtime_init();
  return (pthread_t)current_tls()->tid;
}

static struct pthread_slot *slot_by_tid(uint32_t tid) {
  int index;

  for (index = 0; index < PTHREAD_MAX; index++) {
    if (slots[index].used && slots[index].tid == tid)
      return &slots[index];
  }
  return 0;
}

static void pthread_entry(void *arg) {
  struct pthread_slot *slot = arg;
  void *retval;

  slot->tls.self = &slot->tls;
  slot->tls.err = 0;
  slot->tls.slot = slot;
  (void)set_fs_base((unsigned long)&slot->tls);

  retval = slot->start(slot->arg);
  pthread_exit(retval);
}

int pthread_create(pthread_t *thread, void *(*start)(void *), void *arg) {
  struct pthread_slot *slot = 0;
  long tid;
  int index;

  if (thread == 0 || start == 0)
    return -1;

  if (!runtime_ready)
    pthread_runtime_init();

  for (index = 0; index < PTHREAD_MAX; index++) {
    if (!slots[index].used) {
      slot = &slots[index];
      break;
    }
  }
  if (slot == 0)
    return -1;

  memset(slot, 0, sizeof(*slot));
  slot->used = 1;
  slot->start = start;
  slot->arg = arg;
  slot->join_state = 1;
  slot->tls.self = &slot->tls;
  slot->tls.slot = slot;

  {
    void *stack_top = (void *)(&slot->stack[PTHREAD_STACK_WORDS] - 8);

    tid =
        clone_thread(pthread_entry, stack_top, slot, (unsigned long)&slot->tls,
                     (uint32_t *)&slot->join_state);
  }
  if (tid < 0) {
    slot->used = 0;
    return -1;
  }

  slot->tid = (uint32_t)tid;
  slot->tls.tid = (uint32_t)tid;
  *thread = (pthread_t)tid;
  return 0;
}

int pthread_join(pthread_t thread, void **retval) {
  struct pthread_slot *slot = slot_by_tid((uint32_t)thread);
  uint32_t state;

  if (slot == 0)
    return -1;

  for (;;) {
    state = slot->join_state;
    if (state == 0)
      break;
    (void)futex_wait(&slot->join_state, state);
  }

  if (retval != 0)
    *retval = slot->retval;
  slot->used = 0;
  return 0;
}

void pthread_exit(void *retval) {
  struct pthread_tls_block *tls = current_tls();
  struct pthread_slot *slot = (struct pthread_slot *)tls->slot;

  if (slot != 0)
    slot->retval = retval;

  /* Kernel clears join_state/ctid and wakes futex on thread exit. */
  thread_exit(0);
}

int pthread_mutex_init(pthread_mutex_t *mutex) {
  if (mutex == 0)
    return -1;
  mutex->value = 0;
  return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex) {
  uint32_t expected;

  if (mutex == 0)
    return -1;

  for (;;) {
    expected = 0;
    if (__atomic_compare_exchange_n(&mutex->value, &expected, 1, 0,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
      return 0;

    (void)futex_wait((volatile uint32_t *)&mutex->value, 1);
  }
}

int pthread_mutex_unlock(pthread_mutex_t *mutex) {
  if (mutex == 0)
    return -1;

  __atomic_store_n(&mutex->value, 0, __ATOMIC_RELEASE);
  (void)futex_wake((volatile uint32_t *)&mutex->value, 1);
  return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *mutex) {
  if (mutex == 0)
    return -1;
  mutex->value = 0;
  return 0;
}

int pthread_cond_init(pthread_cond_t *cond) {
  if (cond == 0)
    return -1;
  cond->seq = 0;
  return 0;
}

int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex) {
  uint32_t seq;

  if (cond == 0 || mutex == 0)
    return -1;

  seq = cond->seq;
  (void)pthread_mutex_unlock(mutex);
  (void)futex_wait((volatile uint32_t *)&cond->seq, seq);
  (void)pthread_mutex_lock(mutex);
  return 0;
}

int pthread_cond_signal(pthread_cond_t *cond) {
  if (cond == 0)
    return -1;

  __atomic_fetch_add(&cond->seq, 1, __ATOMIC_ACQ_REL);
  (void)futex_wake((volatile uint32_t *)&cond->seq, 1);
  return 0;
}

int pthread_cond_broadcast(pthread_cond_t *cond) {
  if (cond == 0)
    return -1;

  __atomic_fetch_add(&cond->seq, 1, __ATOMIC_ACQ_REL);
  (void)futex_wake((volatile uint32_t *)&cond->seq, 0xffffffffU);
  return 0;
}

int pthread_cond_destroy(pthread_cond_t *cond) {
  if (cond == 0)
    return -1;
  cond->seq = 0;
  return 0;
}
