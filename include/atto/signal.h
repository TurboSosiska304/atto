/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#pragma once

#include <stdint.h>

#define SIGHUP 1
#define SIGINT 2
#define SIGQUIT 3
#define SIGILL 4
#define SIGTRAP 5
#define SIGABRT 6
#define SIGBUS 7
#define SIGFPE 8
#define SIGKILL 9
#define SIGUSR1 10
#define SIGSEGV 11
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGTERM 15
#define SIGSTKFLT 16
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define SIGTTIN 21
#define SIGTTOU 22
#define SIGURG 23
#define SIGXCPU 24
#define SIGXFSZ 25
#define SIGVTALRM 26
#define SIGPROF 27
#define SIGWINCH 28
#define SIGIO 29
#define SIGPWR 30
#define SIGSYS 31

#define NSIG 64

/*
 * atto keeps a 32-entry handler table, so signal numbers 32..63 (Linux
 * real-time signals) are rejected with -EINVAL until that table grows
 * together with its allocator sizing.
 */
#define ATTO_NSIG 32

#define SIG_DFL 0ULL
#define SIG_IGN 1ULL

#define SA_NOCLDSTOP 0x00000001U
#define SA_NOCLDWAIT 0x00000002U
#define SA_SIGINFO 0x00000004U
#define SA_ONSTACK 0x08000000U
#define SA_RESTART 0x10000000U
#define SA_NODEFER 0x40000000U
#define SA_RESETHAND 0x80000000U
#define SA_RESTORER 0x04000000U

#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

#define SI_USER 0
#define SI_KERNEL 0x80
#define SI_QUEUE -1

/* Kernel-mapped rt_sigreturn trampoline for handlers without SA_RESTORER. */
#define USER_SIGRETURN_TRAMPOLINE 0x00000000007ef000ULL

static inline uint64_t sig_bit(int sig) {
  if (sig <= 0 || sig >= NSIG)
    return 0;
  return 1ULL << (sig - 1);
}

static inline int sig_valid(int sig) {
  return sig > 0 && sig < NSIG;
}

static inline int sig_default_stop(int sig) {
  return sig == SIGSTOP || sig == SIGTSTP || sig == SIGTTIN || sig == SIGTTOU;
}

static inline int sig_default_terminate(int sig) {
  switch (sig) {
  case SIGCHLD:
  case SIGURG:
  case SIGWINCH:
  case SIGCONT:
  case SIGSTOP:
  case SIGTSTP:
  case SIGTTIN:
  case SIGTTOU:
    return 0;
  default:
    return 1; /* terminate */
  }
}

static inline int sig_uncatchable(int sig) {
  return sig == SIGKILL || sig == SIGSTOP;
}
