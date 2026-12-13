/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <stdint.h>

static long sys_write(int fd, const void *buf, unsigned long len) {
  long ret;

  asm volatile("syscall"
               : "=a"(ret)
               : "a"(1), "D"(fd), "S"(buf), "d"(len)
               : "rcx", "r11", "memory");
  return ret;
}

void dyn_hello(void) {
  static const char msg[] = "dyn: hello ok\n";

  (void)sys_write(1, msg, sizeof(msg) - 1);
}
