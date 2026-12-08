/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

static void fail(const char *msg) {
  puts(msg);
  exit(1);
}

static inline long raw_syscall2(long n, long a1, long a2) {
  long ret;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long raw_syscall3(long n, long a1, long a2, long a3) {
  long ret;
  register long r10 __asm__("r10") = 0;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10)
                   : "rcx", "r11", "memory");
  return ret;
}

int main(int argc, char **argv) {
  struct stat st = {0};
  struct timespec ts;
  char cwd[64];
  long r;

  (void)argc;
  (void)argv;

  if (sizeof(struct stat) != 144)
    fail("ABI: sizeof(stat)");
  if (sizeof(struct timespec) != 16)
    fail("ABI: sizeof(timespec)");
  if (sizeof(struct timeval) != 16)
    fail("ABI: sizeof(timeval)");

  /* Linux getpid = 39 */
  r = 0;
  __asm__ volatile("syscall" : "=a"(r) : "a"(39L) : "rcx", "r11", "memory");
  if (r <= 0)
    fail("ABI: getpid");

  /* Linux getcwd = 79 */
  r = raw_syscall2(79, (long)cwd, (long)sizeof(cwd));
  if (r < 0)
    fail("ABI: getcwd");

  /* Linux stat = 4 */
  if (raw_syscall2(4, (long)"/", (long)&st) < 0)
    fail("ABI: stat /");
  if ((st.st_mode & S_IFMT) != S_IFDIR)
    fail("ABI: stat mode");

  /* Linux access = 21 */
  if (raw_syscall2(21, (long)"/", 0) < 0)
    fail("ABI: access");

  /* Linux clock_gettime = 228 */
  if (raw_syscall2(228, CLOCK_MONOTONIC, (long)&ts) < 0)
    fail("ABI: clock_gettime");
  if (ts.tv_sec < 0 || ts.tv_nsec < 0)
    fail("ABI: clock_gettime value");

  /* Linux write = 1 */
  r = raw_syscall3(1, 1, (long)"ABI: OK\n", 8);
  if (r != 8)
    fail("ABI: write");

  /* old atto number 1 was write; old 2 was exit - make sure 2 is open not exit
   */
  /* calling open with bad pointer should return -EFAULT, not exit */
  r = raw_syscall3(2, 0, 0, 0);
  if (r == 0)
    fail("ABI: open bad ptr returned 0");
  /* if we are still alive, syscall 2 was not exit - good */

  puts("ABI: OK");
  return 0;
}
