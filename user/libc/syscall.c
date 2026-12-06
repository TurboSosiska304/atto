/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "atto.h"

static inline long syscall0(long n) {
  long ret;

  __asm__ volatile("syscall" : "=a"(ret) : "a"(n) : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall1(long n, long a1) {
  long ret;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall2(long n, long a1, long a2) {
  long ret;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall3(long n, long a1, long a2, long a3) {
  long ret;
  register long r10 __asm__("r10") = 0;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10)
                   : "rcx", "r11", "memory");
  return ret;
}

static inline long syscall4(long n, long a1, long a2, long a3, long a4) {
  long ret;
  register long r10 __asm__("r10") = a4;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10)
                   : "rcx", "r11", "memory");
  return ret;
}

long write(int fd, const void *buf, size_t count) {
  return syscall3(1, (long)fd, (long)buf, (long)count);
}

long read(int fd, void *buf, size_t count) {
  return syscall3(3, (long)fd, (long)buf, (long)count);
}

void exit(int status) {
  (void)syscall1(2, (long)status);
  __builtin_unreachable();
}

long execve(const char *path, char *const argv[], char *const envp[]) {
  return syscall4(4, (long)path, (long)argv, 0, (long)envp);
}

int open(const char *path, int flags) {
  return (int)syscall2(5, (long)path, (long)flags);
}

int close(int fd) {
  return (int)syscall1(6, (long)fd);
}

int fork(void) {
  return (int)syscall0(7);
}

int wait(int *status) {
  return (int)syscall1(8, (long)status);
}

int getpid(void) {
  return (int)syscall0(9);
}

int getuid(void) {
  return (int)syscall0(10);
}

int setuid(unsigned int uid) {
  return (int)syscall1(11, (long)uid);
}
