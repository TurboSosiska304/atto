/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static volatile int cont_count;
static volatile int stop_count;

static void write_str(const char *s) {
  write(1, s, strlen(s));
}

static void write_int(int value) {
  char buf[16];
  size_t i = sizeof(buf);
  unsigned int v;

  if (value < 0) {
    write(1, "-", 1);
    v = (unsigned int)(-value);
  } else {
    v = (unsigned int)value;
  }
  if (v == 0) {
    write(1, "0", 1);
    return;
  }
  while (v > 0 && i > 0) {
    buf[--i] = (char)('0' + (v % 10));
    v /= 10;
  }
  write(1, buf + i, sizeof(buf) - i);
}

static void on_cont(int sig) {
  (void)sig;
  cont_count++;
  write_str("JOBTEST_CONT\n");
}

static void on_tstp(int sig) {
  (void)sig;
  stop_count++;
  write_str("JOBTEST_STOPPING\n");
  signal(SIGTSTP, SIG_DFL);
  raise(SIGTSTP);
}

int main(void) {
  int pid = getpid();
  int pgid = getpgrp();
  int sid = getsid(0);
  int ticks = 0;

  signal(SIGCONT, (unsigned long)on_cont);
  signal(SIGTSTP, (unsigned long)on_tstp);

  write_str("JOBTEST_READY pid=");
  write_int(pid);
  write_str(" pgid=");
  write_int(pgid);
  write_str(" sid=");
  write_int(sid);
  write_str("\n");

  for (;;) {
    struct timespec ts;

    ts.tv_sec = 0;
    ts.tv_nsec = 100000000L;
    nanosleep(&ts, NULL);
    ticks++;
    if ((ticks % 10) == 0) {
      write_str("JOBTEST_TICK\n");
    }
    if (cont_count > 0 && ticks > 200) {
      /* keep running until killed */
    }
  }
}
