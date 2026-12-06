/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "atto.h"

long write(int fd, const void *buf, size_t count) {
  long ret;
  register long r10 __asm__("r10") = 0;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(1L), "D"((long)fd), "S"((long)buf), "d"((long)count),
                     "r"(r10)
                   : "rcx", "r11", "memory");
  return ret;
}

long read(int fd, void *buf, size_t count) {
  long ret;
  register long r10 __asm__("r10") = 0;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(3L), "D"((long)fd), "S"((long)buf), "d"((long)count),
                     "r"(r10)
                   : "rcx", "r11", "memory");
  return ret;
}

void exit(int status) {
  register long r10 __asm__("r10") = 0;

  __asm__ volatile("syscall"
                   :
                   : "a"(2L), "D"((long)status), "S"(0L), "d"(0L), "r"(r10)
                   : "rcx", "r11", "memory");
  __builtin_unreachable();
}

long execve(const char *path, char *const argv[], char *const envp[]) {
  long ret;
  register long r10 __asm__("r10") = (long)envp;

  __asm__ volatile("syscall"
                   : "=a"(ret)
                   : "a"(4L), "D"((long)path), "S"((long)argv), "d"(0L),
                     "r"(r10)
                   : "rcx", "r11", "memory");
  return ret;
}
