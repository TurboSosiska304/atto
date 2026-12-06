/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/console.h>
#include <atto/printk.h>

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static void print_number(uint64_t value, uint32_t base, bool uppercase) {
  const char *digits = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";
  char buffer[32];
  size_t count = 0;

  if (value == 0) {
    console_putc('0');
    return;
  }

  while (value != 0) {
    buffer[count] = digits[value % base];
    count++;
    value /= base;
  }

  while (count != 0) {
    count--;
    console_putc(buffer[count]);
  }
}

void vprintk(const char *format, va_list args) {
  while (*format != '\0') {
    if (*format != '%') {
      console_putc(*format);
      format++;
      continue;
    }

    format++;
    switch (*format) {
    case 'c':
      console_putc((char)va_arg(args, int));
      break;
    case 's': {
      const char *text = va_arg(args, const char *);
      console_write(text != NULL ? text : "(null)");
      break;
    }
    case 'd': {
      int value = va_arg(args, int);

      if (value < 0) {
        console_putc('-');
        print_number((uint64_t)(-(int64_t)value), 10, false);
      } else {
        print_number((uint64_t)value, 10, false);
      }
      break;
    }
    case 'u':
      print_number((uint64_t)va_arg(args, unsigned int), 10, false);
      break;
    case 'x':
      print_number((uint64_t)va_arg(args, unsigned int), 16, false);
      break;
    case 'X':
      print_number((uint64_t)va_arg(args, unsigned int), 16, true);
      break;
    case 'p': {
      uintptr_t value = (uintptr_t)va_arg(args, void *);

      console_write("0x");
      print_number((uint64_t)value, 16, false);
      break;
    }
    case '%':
      console_putc('%');
      break;
    case '\0':
      return;
    default:
      console_putc('%');
      console_putc(*format);
      break;
    }
    format++;
  }
}

void printk(const char *format, ...) {
  va_list args;

  va_start(args, format);
  vprintk(format, args);
  va_end(args);
}
