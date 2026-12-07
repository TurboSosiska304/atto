/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/pthread.h"

#include "libc/atto.h"

#define THREADS 4
#define ITERS 2000

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static int counter;
static int ready;
static int tls_bad;

struct thread_arg {
  int id;
};

static void *worker(void *arg) {
  struct thread_arg *a = (struct thread_arg *)arg;
  int index;

  if (pthread_self() == 0)
    tls_bad = 1;

  /* Store/check a thread-local errno value through FS-based TLS. */
  *pthread_errno_location() = a->id + 100;
  for (index = 0; index < 100; index++) {
    if (*pthread_errno_location() != a->id + 100) {
      tls_bad = 1;
      break;
    }
  }

  pthread_mutex_lock(&lock);
  ready++;
  pthread_cond_broadcast(&cond);
  pthread_mutex_unlock(&lock);

  for (index = 0; index < ITERS; index++) {
    pthread_mutex_lock(&lock);
    counter++;
    pthread_mutex_unlock(&lock);
  }

  return (void *)(long)(a->id + 7);
}

int main(int argc, char **argv, char **envp) {
  pthread_t threads[THREADS];
  struct thread_arg args[THREADS];
  int index;

  (void)argc;
  (void)argv;
  (void)envp;

  counter = 0;
  ready = 0;
  tls_bad = 0;

  for (index = 0; index < THREADS; index++) {
    args[index].id = index;
    if (pthread_create(&threads[index], worker, &args[index]) != 0) {
      write(1, "pthread: create failed\n", 23);
      return 1;
    }
  }

  pthread_mutex_lock(&lock);
  while (ready < THREADS)
    pthread_cond_wait(&cond, &lock);
  pthread_mutex_unlock(&lock);

  for (index = 0; index < THREADS; index++) {
    void *retval = 0;

    if (pthread_join(threads[index], &retval) != 0) {
      write(1, "pthread: join failed\n", 21);
      return 1;
    }
    if ((long)retval != index + 7) {
      write(1, "pthread: bad retval\n", 20);
      return 1;
    }
  }

  if (tls_bad) {
    write(1, "pthread: tls failed\n", 20);
    return 1;
  }

  if (counter != THREADS * ITERS) {
    write(1, "pthread: counter failed\n", 24);
    return 1;
  }

  write(1, "pthread ok\n", 11);
  return 0;
}
