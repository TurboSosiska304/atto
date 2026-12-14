/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/panic.h>

#include <stdint.h>

/*
 * Global canary used by -fstack-protector-strong. The value is fixed for now;
 * a future boot-time random seed can replace it when an entropy source is
 * wired into the early boot path.
 */
uintptr_t __stack_chk_guard = 0x5a6b7c8d1e2f3a4dULL;

__attribute__((noreturn)) void __stack_chk_fail(void) {
  panic("stack smashing detected");
}

__attribute__((noreturn)) void __stack_chk_fail_local(void) {
  panic("stack smashing detected");
}
