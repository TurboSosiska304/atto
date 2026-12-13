/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

void dyn_hello(void);

__attribute__((noreturn)) void _start(void) {
  long ret;

  dyn_hello();
  asm volatile("syscall"
               : "=a"(ret)
               : "a"(60), "D"(0)
               : "rcx", "r11", "memory");
  __builtin_unreachable();
}
