/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static volatile int g_sigusr1 = 0;
static volatile int g_sigusr1_signo = 0;
static volatile int g_sigusr2 = 0;

static void on_sigusr1(int sig) {
  g_sigusr1_signo = sig;
  g_sigusr1++;
}

static void on_sigusr2(int sig) {
  (void)sig;
  g_sigusr2++;
}

static int fail(const char *msg) {
  write(1, msg, strlen(msg));
  write(1, "\n", 1);
  return 1;
}

int main(int argc, char **argv, char **envp) {
  struct atto_sigaction sa;
  struct atto_sigaction old;
  atto_sigset_t set;
  atto_sigset_t oldset;
  int pid;
  int status;

  (void)argc;
  (void)argv;
  (void)envp;

  memset(&sa, 0, sizeof(sa));
  memset(&old, 0, sizeof(old));
  sa.sa_handler = on_sigusr1;
  if (sigaction(SIGUSR1, &sa, &old) != 0)
    return fail("sigtest: sigaction SIGUSR1 failed");
  if (old.sa_handler != (void *)SIG_DFL)
    return fail("sigtest: old handler not SIG_DFL");

  if (raise(SIGUSR1) != 0)
    return fail("sigtest: raise SIGUSR1 failed");
  if (g_sigusr1 != 1 || g_sigusr1_signo != SIGUSR1)
    return fail("sigtest: SIGUSR1 handler not observed");

  /* SA_RESETHAND: handler should reset after delivery. */
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_sigusr2;
  sa.sa_flags = SA_RESETHAND;
  if (sigaction(SIGUSR2, &sa, NULL) != 0)
    return fail("sigtest: sigaction SIGUSR2 failed");
  if (raise(SIGUSR2) != 0)
    return fail("sigtest: raise SIGUSR2 failed");
  if (g_sigusr2 != 1)
    return fail("sigtest: SIGUSR2 handler not observed");
  if (sigaction(SIGUSR2, NULL, &old) != 0)
    return fail("sigtest: sigaction query failed");
  if (old.sa_handler != (void *)SIG_DFL)
    return fail("sigtest: SA_RESETHAND did not reset");

  /* Mask/unblock delivery. */
  sigemptyset(&set);
  sigaddset(&set, SIGUSR1);
  if (sigprocmask(SIG_BLOCK, &set, &oldset) != 0)
    return fail("sigtest: sigprocmask block failed");
  g_sigusr1 = 0;
  if (raise(SIGUSR1) != 0)
    return fail("sigtest: raise blocked SIGUSR1 failed");
  if (g_sigusr1 != 0)
    return fail("sigtest: blocked signal delivered early");
  if (sigprocmask(SIG_SETMASK, &oldset, NULL) != 0)
    return fail("sigtest: sigprocmask restore failed");
  if (g_sigusr1 != 1)
    return fail("sigtest: blocked signal not delivered");

  /* SIGKILL cannot be caught; child must be killed. */
  pid = fork();
  if (pid < 0)
    return fail("sigtest: fork failed");
  if (pid == 0) {
    for (;;) {
    }
  }
  if (kill(pid, SIGKILL) < 0)
    return fail("sigtest: kill(SIGKILL) failed");
  if (wait(&status) < 0)
    return fail("sigtest: wait failed");

  write(1, "sigtest: handler\n", 17);
  write(1, "sigtest: mask\n", 14);
  write(1, "sigtest ok\n", 11);
  return 0;
}
