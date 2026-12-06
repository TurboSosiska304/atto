/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#include "libc/atto.h"

#define SH_LINE_MAX 128

static void write_str(const char *s) {
  write(1, s, strlen(s));
}

static int is_space(char c) {
  return c == ' ' || c == '\t';
}

static char *skip_spaces(char *s) {
  while (*s != '\0' && is_space(*s))
    s++;
  return s;
}

static void run_line(char *line) {
  char *cmd;
  char *arg;

  cmd = skip_spaces(line);
  if (*cmd == '\0')
    return;

  arg = cmd;
  while (*arg != '\0' && !is_space(*arg))
    arg++;
  if (*arg != '\0') {
    *arg = '\0';
    arg++;
    arg = skip_spaces(arg);
  }

  if (strcmp(cmd, "exit") == 0) {
    exit(0);
  } else if (strcmp(cmd, "help") == 0) {
    write_str("built-ins: echo, help, exit\n");
  } else if (strcmp(cmd, "echo") == 0) {
    write_str(arg);
    write_str("\n");
  } else {
    write_str("sh: command not found\n");
  }
}

int main(void) {
  char line[SH_LINE_MAX];
  size_t len = 0;

  write_str("atto# ");
  for (;;) {
    char c;
    long n = read(0, &c, 1);

    if (n <= 0)
      exit(0);

    if (c == '\r' || c == '\n') {
      write_str("\n");
      line[len] = '\0';
      run_line(line);
      len = 0;
      write_str("atto# ");
      continue;
    }

    if (c == 0x7f || c == '\b') {
      if (len > 0) {
        len--;
        write_str("\b \b");
      }
      continue;
    }

    if ((unsigned char)c >= 0x20 && (unsigned char)c <= 0x7e) {
      if (len + 1 < SH_LINE_MAX) {
        line[len++] = c;
        write(1, &c, 1);
      }
      continue;
    }

    /* Ignore other control characters. */
  }
}
