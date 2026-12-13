/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <stdint.h>

#define SYS_write 1
#define SYS_exit 60
#define SYS_fork 57
#define SYS_wait4 61

static long sysc1(long n, long a1) {
  long ret;
  asm volatile("syscall"
               : "=a"(ret)
               : "a"(n), "D"(a1)
               : "rcx", "r11", "memory");
  return ret;
}
static long sysc3(long n, long a1, long a2, long a3) {
  long ret;
  asm volatile("syscall"
               : "=a"(ret)
               : "a"(n), "D"(a1), "S"(a2), "d"(a3)
               : "rcx", "r11", "memory");
  return ret;
}
static long sysc4(long n, long a1, long a2, long a3, long a4) {
  long ret;
  register long r10 asm("r10") = a4;
  asm volatile("syscall"
               : "=a"(ret)
               : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10)
               : "rcx", "r11", "memory");
  return ret;
}

static void out(const char *s) {
  unsigned long n = 0;
  while (s[n] != '\0')
    n++;
  (void)sysc3(SYS_write, 1, (long)s, (long)n);
}

__attribute__((section(".data.rel.ro.relrotest"))) volatile long relro_target =
    42;

__attribute__((noreturn)) void _start(void) {
  long pid = sysc1(SYS_fork, 0);

  if (pid == 0) {
    volatile long *p = &relro_target;
    *p = 0xdeadbeef;
    out("relro: write succeeded BAD\n");
    sysc1(SYS_exit, 1);
    __builtin_unreachable();
  }

  if (pid > 0) {
    int status = 0;
    (void)sysc4(SYS_wait4, pid, (long)&status, 0, 0);
    /* SIGSEGV is 11; killed by signal => (status & 0x7f) == sig */
    if ((status & 0x7f) == 11 || (status & 0x7f) != 0)
      out("relro: write faulted\n");
    else
      out("relro: write not faulted\n");
    sysc1(SYS_exit, 0);
  }

  out("relro: fork failed\n");
  sysc1(SYS_exit, 1);
  __builtin_unreachable();
}
