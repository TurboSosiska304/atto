/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include <atto/console.h>
#include <atto/printk.h>

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum length_modifier {
  LENGTH_CHAR = -2,
  LENGTH_SHORT = -1,
  LENGTH_DEFAULT = 0,
  LENGTH_LONG = 1,
  LENGTH_LONG_LONG = 2,
  LENGTH_SIZE = 3,
  LENGTH_INTMAX = 4,
  LENGTH_PTRDIFF = 5,
};

static void print_number(uint64_t value, uint32_t base, bool uppercase) {
  const char *digits = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";
  char buffer[64];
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

static uint64_t read_unsigned(va_list *args, int length) {
  switch (length) {
  case LENGTH_LONG_LONG:
    return va_arg(*args, unsigned long long);
  case LENGTH_LONG:
    return va_arg(*args, unsigned long);
  case LENGTH_SIZE:
    return va_arg(*args, size_t);
  case LENGTH_INTMAX:
    return va_arg(*args, uintmax_t);
  case LENGTH_PTRDIFF:
    return va_arg(*args, size_t);
  case LENGTH_SHORT:
    return (uint16_t)va_arg(*args, int);
  case LENGTH_CHAR:
    return (uint8_t)va_arg(*args, int);
  default:
    return va_arg(*args, unsigned int);
  }
}

static int64_t read_signed(va_list *args, int length) {
  switch (length) {
  case LENGTH_LONG_LONG:
    return va_arg(*args, long long);
  case LENGTH_LONG:
    return va_arg(*args, long);
  case LENGTH_SIZE:
    return va_arg(*args, ptrdiff_t);
  case LENGTH_INTMAX:
    return va_arg(*args, intmax_t);
  case LENGTH_PTRDIFF:
    return va_arg(*args, ptrdiff_t);
  case LENGTH_SHORT:
    return (int16_t)va_arg(*args, int);
  case LENGTH_CHAR:
    return (int8_t)va_arg(*args, int);
  default:
    return va_arg(*args, int);
  }
}

static int parse_length(const char **format) {
  const char *cursor = *format;

  if (*cursor == 'l') {
    cursor++;
    if (*cursor == 'l') {
      cursor++;
      *format = cursor;
      return LENGTH_LONG_LONG;
    }
    *format = cursor;
    return LENGTH_LONG;
  }

  if (*cursor == 'z') {
    *format = cursor + 1;
    return LENGTH_SIZE;
  }

  if (*cursor == 'j') {
    *format = cursor + 1;
    return LENGTH_INTMAX;
  }

  if (*cursor == 't') {
    *format = cursor + 1;
    return LENGTH_PTRDIFF;
  }

  if (*cursor == 'h') {
    cursor++;
    if (*cursor == 'h') {
      cursor++;
      *format = cursor;
      return LENGTH_CHAR;
    }
    *format = cursor;
    return LENGTH_SHORT;
  }

  return LENGTH_DEFAULT;
}

static void skip_field_options(const char **format, va_list *args) {
  const char *cursor = *format;

  while (*cursor == '#' || *cursor == '0' || *cursor == '-' || *cursor == '+' ||
         *cursor == ' ')
    cursor++;

  if (*cursor == '*') {
    (void)va_arg(*args, int);
    cursor++;
  } else {
    while (*cursor >= '0' && *cursor <= '9')
      cursor++;
  }

  if (*cursor == '.') {
    cursor++;
    if (*cursor == '*') {
      (void)va_arg(*args, int);
      cursor++;
    } else {
      while (*cursor >= '0' && *cursor <= '9')
        cursor++;
    }
  }

  *format = cursor;
}

void vprintk(const char *format, va_list args) {
  va_list ap;

  va_copy(ap, args);

  while (*format != '\0') {
    int length;

    if (*format != '%') {
      console_putc(*format);
      format++;
      continue;
    }

    format++;
    skip_field_options(&format, &ap);
    length = parse_length(&format);

    switch (*format) {
    case 'c':
      console_putc((char)va_arg(ap, int));
      break;
    case 's': {
      const char *text = va_arg(ap, const char *);
      console_write(text != NULL ? text : "(null)");
      break;
    }
    case 'd':
    case 'i': {
      int64_t value = read_signed(&ap, length);

      if (value < 0) {
        console_putc('-');
        print_number((uint64_t)(-(value + 1)) + 1, 10, false);
      } else {
        print_number((uint64_t)value, 10, false);
      }
      break;
    }
    case 'u':
      print_number(read_unsigned(&ap, length), 10, false);
      break;
    case 'x':
      print_number(read_unsigned(&ap, length), 16, false);
      break;
    case 'X':
      print_number(read_unsigned(&ap, length), 16, true);
      break;
    case 'p': {
      uintptr_t value = (uintptr_t)va_arg(ap, void *);

      console_write("0x");
      print_number((uint64_t)value, 16, false);
      break;
    }
    case '%':
      console_putc('%');
      break;
    case '\0':
      va_end(ap);
      return;
    default:
      console_putc('%');
      console_putc(*format);
      va_end(ap);
      return;
    }
    format++;
  }

  va_end(ap);
}

void printk(const char *format, ...) {
  va_list args;

  va_start(args, format);
  vprintk(format, args);
  va_end(args);
}
