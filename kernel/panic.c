/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/console.h>
#include <atto/cpu.h>
#include <atto/panic.h>
#include <atto/printk.h>

#include <stdarg.h>

ATTO_NORETURN void panic(const char *format, ...) {
  va_list args;

  cpu_disable_interrupts();
  console_write("\nPANIC: ");

  va_start(args, format);
  vprintk(format, args);
  va_end(args);

  console_write("\natto: halted\n");
  cpu_halt_forever();
}
