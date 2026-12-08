/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void busy_yield(void) {
  struct timespec ts;

  ts.tv_sec = 0;
  ts.tv_nsec = 1000000;
  (void)nanosleep(&ts, NULL);
}

static int run_worker(double base, double step, int loops, double expected) {
  volatile double value = base;
  int i;

  for (i = 0; i < loops; i++) {
    value = value + step;
    if ((i % 128) == 0)
      busy_yield();
  }

  if (value < expected - 0.001 || value > expected + 0.001)
    return -1;
  return 0;
}

int main(int argc, char **argv) {
  int pid1;
  int pid2;
  int status;
  int ok = 0;
  volatile double parent = 1.5;
  int i;

  (void)argc;
  (void)argv;

  pid1 = fork();
  if (pid1 == 0) {
    if (run_worker(0.0, 0.25, 4000, 1000.0) == 0)
      exit(0);
    exit(2);
  }
  if (pid1 < 0) {
    puts("ssetest fork1 failed");
    exit(1);
  }

  pid2 = fork();
  if (pid2 == 0) {
    if (run_worker(100.0, -0.125, 4000, -400.0) == 0)
      exit(0);
    exit(3);
  }
  if (pid2 < 0) {
    puts("ssetest fork2 failed");
    exit(1);
  }

  for (i = 0; i < 4000; i++) {
    parent = parent + 0.5;
    if ((i % 128) == 0)
      busy_yield();
  }

  if (parent < 2001.499 || parent > 2001.501) {
    puts("ssetest parent bad");
    ok = -1;
  }

  if (wait(&status) < 0 || status != 0)
    ok = -1;
  if (wait(&status) < 0 || status != 0)
    ok = -1;

  if (ok == 0) {
    puts("ssetest ok");
    return 0;
  }

  puts("ssetest fail");
  return 1;
}
